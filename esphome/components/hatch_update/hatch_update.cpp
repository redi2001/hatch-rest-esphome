#include "hatch_update.h"
#include <atomic>
#include <memory>
#include <mbedtls/sha256.h>
#include "ecdsa_p256.h"
#include "esphome/components/hatch_fallback/hatch_fallback.h"
#include "esphome/components/network/util.h"
#include "esphome/components/ota/ota_backend_factory.h"
#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"
#include "esphome/core/version.h"
#ifdef USE_ESP32
#include <cstdio>
#include <esp_http_client.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <lwip/netdb.h>

namespace esphome::hatch_update {

static const char *const TAG = "hatch_update";
// What this firmware calls itself: what an offered version is compared with.
#ifdef ESPHOME_PROJECT_VERSION
static const char *const RUNNING = ESPHOME_PROJECT_VERSION;
#else
static const char *const RUNNING = ESPHOME_VERSION;
#endif
// The first look of a start waits until the start itself is over (the Wi-Fi, Home Assistant's connection).
static constexpr uint32_t FIRST_LOOK_MS = 15000;
// A secure connection is set up on the task's stack; ESPHome's own look for updates does the same on 8192 bytes.
static constexpr uint32_t TASK_STACK = 10240;
// A look of the Hatch's own that got no answer is made again after a while, a few times, before the next one due.
static constexpr uint32_t RETRY_MS = 10u * 60u * 1000u;
static constexpr uint8_t RETRIES = 3;
// The commit hand-over: nothing asked, asked of the main loop, done, not done.
enum : uint8_t { COMMIT_NONE, COMMIT_ASKED, COMMIT_DONE, COMMIT_FAILED };

// One look or one install, from the request to the answer. Made and taken apart by the main loop; in between the
// task works on it. `outcome` is the task's alone until `done`; the atomics are what the two share while it runs.
struct Job {
  // Set before the task starts, read-only after.
  http_request::HttpRequestComponent *request{nullptr};
  const uint8_t *const *keys{nullptr};
  size_t key_count{0};
  std::string url, channel, wanted;
  uint32_t timeout_ms{0};
  bool install{false}, allow_older{false}, proven{true};
  bool asked{false};               // a person (or the night's update) asked for this look; not the Hatch's own turn
  TaskHandle_t task{nullptr};
  // The task's.
  Outcome outcome;
  ota::OTABackendPtr backend;      // the spare slot, once it is open; the main loop's during the commit
  // Shared.
  std::atomic<bool> done{false};
  std::atomic<bool> cancel{false};       // the main loop: stop, the slot is someone else's now
  std::atomic<int> percent{-1};          // of the image, once it is coming in
  std::atomic<uint8_t> commit{COMMIT_NONE};
};

// ---- the network, the clock, the hash and the flash, as updater.h asks for them: all used by the task only ----
namespace {
// The reads as transfer.h counts them. ESP-IDF's read blocks for up to the request's timeout and then says "nothing
// yet" (-ESP_ERR_HTTP_EAGAIN): that is no failure, the download's own quiet time decides. It says 0 when the
// connection was closed, which is the end only when the reply is complete; before that it is a closed connection
// (-1, HTTP_ERROR_CONNECTION_CLOSED).
struct TaskReply : Reply {
  TaskReply(Job *job, std::shared_ptr<http_request::HttpContainer> container) : job_(job), container_(std::move(container)) {}
  ~TaskReply() override { this->container_->end(); }
  int read(uint8_t *buffer, size_t max) override {
    if (this->job_->cancel.load()) return -1;
    const int got = this->container_->read(buffer, max);
    if (got == -ESP_ERR_HTTP_EAGAIN) return 0;
    if (got == 0 && !this->container_->is_read_complete()) return http_request::HTTP_ERROR_CONNECTION_CLOSED;
    return got;
  }
  bool complete() override { return this->container_->is_read_complete(); }
  int status() override { return this->container_->status_code; }
  size_t announced() override { return this->container_->content_length; }
  std::string content_range() override { return this->container_->get_response_header("content-range"); }
  Job *job_;
  std::shared_ptr<http_request::HttpContainer> container_;
};
struct TaskWeb : Web {
  explicit TaskWeb(Job *job) : job_(job) {}
  std::unique_ptr<Reply> get(const std::string &url) override { return this->ask_(url, 0); }
  std::unique_ptr<Reply> get_from(const std::string &url, size_t from) override { return this->ask_(url, from); }
  const char *no_answer() override { return this->no_answer_; }
  std::unique_ptr<Reply> ask_(const std::string &url, size_t from) {
    if (this->job_->cancel.load()) {
      this->no_answer_ = "no answer: stopped";
      return nullptr;
    }
    std::shared_ptr<http_request::HttpContainer> container;
    if (from == 0) {
      container = this->job_->request->get(url);
    } else {
      char range[32];
      snprintf(range, sizeof(range), "bytes=%u-", static_cast<unsigned>(from));
      const std::vector<http_request::Header> headers{{"Range", range}};
      const std::vector<std::string> collect{"content-range"};
      container = this->job_->request->get(url, headers, collect);
    }
    if (container == nullptr) {
      this->no_answer_ = why_no_answer_(url);
      return nullptr;
    }
    return std::make_unique<TaskReply>(this->job_, std::move(container));
  }
  // ESPHome's request says only that there was no answer (its own log line before this names ESP-IDF's error).
  // Which part of the way failed: the network, the name, or the connection and its encryption.
  static const char *why_no_answer_(const std::string &url) {
    if (!network::is_connected()) return "no answer: no network";
    const size_t begin = url.find("://");
    if (begin == std::string::npos) return "no answer";
    const size_t host_at = begin + 3;
    const size_t end = url.find_first_of(":/", host_at);
    const std::string host = url.substr(host_at, end == std::string::npos ? std::string::npos : end - host_at);
    struct addrinfo hints {};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo *found = nullptr;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &found) != 0 || found == nullptr) return "no answer: name not found (DNS)";
    freeaddrinfo(found);
    return "no answer: connect or TLS failed";
  }
  Job *job_;
  const char *no_answer_{"no answer"};
};
// The task waits for the network inside each read. Between reads it steps aside for a tick now and then, so that
// an image that comes in as fast as the Hatch can write it leaves the main loop (which has the same priority) its
// turns.
struct TaskPace : Pace {
  explicit TaskPace(Job *job) : job_(job) {}
  uint32_t now_ms() override { return millis(); }
  void breathe() override { if (++this->reads_ % 4 == 0) vTaskDelay(1); }
  void wait() override { vTaskDelay(pdMS_TO_TICKS(10)); }
  bool cancelled() override { return this->job_->cancel.load(); }
  Job *job_;
  uint32_t reads_{0};
};
struct Sha256 : Hasher {
  Sha256() { mbedtls_sha256_init(&this->context_); }
  ~Sha256() override { mbedtls_sha256_free(&this->context_); }
  bool start() override { return mbedtls_sha256_starts(&this->context_, 0) == 0; }
  bool add(const uint8_t *data, size_t length) override { return mbedtls_sha256_update(&this->context_, data, length) == 0; }
  bool finish(uint8_t *digest32) override { return mbedtls_sha256_finish(&this->context_, digest32) == 0; }
  mbedtls_sha256_context context_;
};
// The spare firmware slot, written by the task. Making it the one to start is not the task's to do: commit() asks
// the main loop (HatchUpdate::commit_) and waits for its answer.
struct TaskSlot : Slot {
  explicit TaskSlot(Job *job) : job_(job) {}
  bool begin(size_t size) override {
    if (this->job_->cancel.load()) return false;
    this->job_->backend = ota::make_ota_backend();
    const auto error = this->job_->backend->begin(size);
    if (error != ota::OTA_RESPONSE_OK) ESP_LOGE(TAG, "The spare slot could not be opened (%d)", error);
    return error == ota::OTA_RESPONSE_OK;
  }
  bool write(const uint8_t *data, size_t length) override {
    if (this->job_->cancel.load()) return false;
    const auto error = this->job_->backend->write(const_cast<uint8_t *>(data), length);
    if (error != ota::OTA_RESPONSE_OK) ESP_LOGE(TAG, "Writing the image failed (%d)", error);
    return error == ota::OTA_RESPONSE_OK;
  }
  bool commit() override {
    this->job_->commit.store(COMMIT_ASKED);
    while (this->job_->commit.load() == COMMIT_ASKED) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
    return this->job_->commit.load() == COMMIT_DONE;
  }
  void abort() override { if (this->job_->backend != nullptr) this->job_->backend->abort(); }
  void progress(size_t done, size_t of) override { this->job_->percent.store(static_cast<int>(done * 100ull / of)); }
  Job *job_;
};
}  // namespace

void HatchUpdate::task_(void *arg) {
  Job *job = static_cast<Job *>(arg);
  {
    TaskWeb web(job);
    TaskPace pace(job);
    MbedtlsVerifier verifier;
    const Trust trust{job->keys, job->key_count, &verifier, ESPHOME_VARIANT};
    if (!job->install) {
      job->outcome.offer = look(web, pace, job->timeout_ms, job->url, job->channel, trust);
    } else {
      Sha256 hasher;
      TaskSlot slot(job);
      job->outcome = install(web, pace, hasher, slot, job->timeout_ms, job->url, job->channel, trust, job->wanted, RUNNING,
                             job->proven, job->allow_older);
    }
  }
  // Nothing of the job is touched after this: the main loop takes it apart.
  job->done.store(true);
  vTaskDelete(nullptr);
}

bool HatchUpdate::proven_() const { return this->fallback_ == nullptr || this->fallback_->proven(); }
Install HatchUpdate::may_(const std::string &version, bool allow_older) const {
  return may_install(version, RUNNING, this->proven_(), allow_older);
}
bool HatchUpdate::offered_older() const { return is_older(this->update_info_.latest_version, RUNNING); }

void HatchUpdate::set_source_url(const std::string &url, const std::string &channel) {
  if (this->address_.set(url, channel, this->job_ != nullptr)) this->look_wanted_ = true;
}

void HatchUpdate::setup() {
  this->update_info_.current_version = RUNNING;
  this->set_interval(this->interval_ms_, [this]() { this->look_wanted_ = true; });
#ifdef USE_OTA_STATE_LISTENER
  ota::get_global_ota_callback()->add_global_state_listener(this);
#endif
  if (!this->checked()) ESP_LOGW(TAG, "%s", UNCHECKED_TEXT);
}

void HatchUpdate::dump_config() {
  ESP_LOGCONFIG(TAG, "Firmware updates: %s", this->checked() ? "only what this firmware's publisher signed" : UNCHECKED_TEXT);
  if (this->checked()) ESP_LOGCONFIG(TAG, "  Keys: %u", static_cast<unsigned>(this->key_count_));
  ESP_LOGCONFIG(TAG, "  Looks every %u min", static_cast<unsigned>(this->interval_ms_ / 60000u));
}

#ifdef USE_OTA_STATE_LISTENER
void HatchUpdate::on_ota_global_state(ota::OTAState state, float, uint8_t, ota::OTAComponent *) {
  if (state == ota::OTA_STARTED && this->job_ != nullptr) this->job_->cancel.store(true);
}
#endif

// A look or an install begins: its task is started. False when one is running already, or none could be started.
bool HatchUpdate::start_(bool install, bool allow_older) {
  if (this->job_ != nullptr || this->request_ == nullptr) return false;
  auto job = std::make_unique<Job>();
  job->request = this->request_;
  job->keys = this->keys_;
  job->key_count = this->key_count_;
  job->url = this->address_.url();
  job->channel = this->address_.channel();
  job->wanted = this->update_info_.latest_version;
  job->timeout_ms = this->request_->get_timeout();
  job->install = install;
  job->allow_older = allow_older;
  job->proven = this->proven_();
  // The main loop's own priority: the task is not ahead of the sound, the buttons or the page.
  if (xTaskCreate(HatchUpdate::task_, "hatch_update", TASK_STACK, job.get(), 1, &job->task) != pdPASS) {
    ESP_LOGE(TAG, "No memory to look for an update");
    return false;
  }
  this->job_ = job.release();
  this->shown_percent_ = -1;
  return true;
}

void HatchUpdate::loop() {
  if (this->job_ != nullptr) {
    this->serve_();
    return;
  }
  // A look that is due (the start, the interval, another address): as soon as there is a network to look on.
  if (this->look_wanted_ && millis() >= FIRST_LOOK_MS && network::is_connected() && !this->address_.url().empty()) {
    this->look_wanted_ = false;
    if (!this->start_(false, false)) this->status_set_error();
  }
}

// The Hatch's own look got no answer (the internet was not there yet, the server was busy): once more in a while.
void HatchUpdate::look_again_later_(bool answered) {
  if (answered) {
    this->retries_ = 0;
    this->cancel_timeout("look_again");
    return;
  }
  if (this->retries_ >= RETRIES) {
    this->retries_ = 0;
    return;
  }
  this->retries_++;
  this->set_timeout("look_again", RETRY_MS, [this]() { this->look_wanted_ = true; });
}

// What the running job needs of the main loop: its progress shown, its commit made, its answer taken.
void HatchUpdate::serve_() {
  Job *job = this->job_;
  if (job->commit.load() == COMMIT_ASKED) {
    job->commit.store(this->commit_(job) ? COMMIT_DONE : COMMIT_FAILED);
    xTaskNotifyGive(job->task);
  }
  if (const int percent = job->percent.load(); job->install && percent != this->shown_percent_) {
    const uint32_t now = millis();
    if (percent == 100 || this->shown_percent_ < 0 || now - this->shown_progress_at_ >= 1000) {
      this->shown_percent_ = percent;
      this->shown_progress_at_ = now;
      this->update_info_.has_progress = true;
      this->update_info_.progress = static_cast<float>(percent);
      this->publish_state();
    }
  }
  if (!job->done.load()) return;
  this->job_ = nullptr;
  this->finish_(job);
  delete job;
}

// The one place the Hatch is told to start from another firmware; which one is written down first
// (hatch_fallback), so that a firmware that falls over before it can count a start of its own is still known to
// have been tried. On the main loop: what is kept in flash is written from there only.
bool HatchUpdate::commit_(Job *job) {
  if (job->cancel.load() || job->backend == nullptr) return false;
  auto *fallback = this->fallback_;
  if (fallback != nullptr) fallback->install_written(job->outcome.offer.version.empty() ? job->wanted : job->outcome.offer.version);
  const auto error = job->backend->end();
  if (error != ota::OTA_RESPONSE_OK) {
    ESP_LOGE(TAG, "The image could not be made the one to start (%d)", error);
    if (fallback != nullptr) fallback->install_dropped();
    return false;
  }
  if (fallback != nullptr) fallback->install_switched();
  return true;
}

void HatchUpdate::finish_(Job *job) {
  // An address asked for while the job ran is the address from now on, and is looked at next.
  const bool moved = this->address_.poll(false);
  if (moved) this->look_wanted_ = true;
  const Offer &offer = job->outcome.offer;
  // An answer from the update address: the network, this task and the main loop work (for a firmware on trial).
  if (offer.result != Looked::COULD_NOT && this->fallback_ != nullptr) this->fallback_->note_update_answered();
  if (!job->install) {
    // (What was found at the address before is not what this Hatch reads any more.)
    if (!moved) this->show_(offer);
    if (!job->asked || offer.result != Looked::COULD_NOT) this->look_again_later_(offer.result != Looked::COULD_NOT);
    return;
  }
  switch (job->outcome.result) {
    case Installed::DONE:
      ESP_LOGI(TAG, "Installed %s: restarting", offer.version.c_str());
      delay(10);
      App.safe_reboot();
      return;
    case Installed::NOTHING:
      this->night_.install_ended(false, millis());
      this->show_(offer);
      return;
    case Installed::UNCHECKED:
      this->night_.install_ended(false, millis());
      this->offer_ = offer;
      if (this->ota_ != nullptr) {
        // ESPHome's own install: it returns only when it did not happen.
        this->ota_->set_md5(offer.md5);
        this->ota_->set_url(offer.image_url);
        this->ota_->flash();
      }
      this->refuse_(NOT_FETCHED_TEXT);
      return;
    case Installed::REFUSED: {
      this->night_.install_ended(std::string_view(job->outcome.why) == MISMATCH_TEXT, millis());
      if (job->cancel.load()) ESP_LOGW(TAG, "Another update began: this one stopped");
      // What the manifest says now is what is shown from here on.
      if (offer.result != Looked::COULD_NOT) this->offer_ = offer;
      // Why the download did not bring the image, said where it is seen: the log (with the bytes), the page and
      // "Recent" (in a few words).
      const std::string detail = outcome_detail(job->outcome);
      if (!detail.empty()) {
        const Failure &f = job->outcome.failure;
        ESP_LOGW(TAG, "%s: %s (%u of %u bytes, %u requests for the image)", job->outcome.why, detail.c_str(),
                 static_cast<unsigned>(f.at), static_cast<unsigned>(f.of), static_cast<unsigned>(job->outcome.tries));
      }
      this->refuse_(job->outcome.why, detail);
      return;
    }
  }
}

// What a look found, as the entity's state. A look that got no answer leaves what was shown, marked.
void HatchUpdate::show_(const Offer &offer) {
  const Shown now = shown(offer, RUNNING);
  if (!now.known) {
    ESP_LOGW(TAG, "Could not look for an update");
    this->status_set_error();
    return;
  }
  this->status_clear_error();
  if (&offer != &this->offer_) this->offer_ = offer;
  const bool was_available = this->state_ == update::UPDATE_STATE_AVAILABLE;
  this->update_info_.latest_version = now.latest;
  this->update_info_.current_version = RUNNING;
  this->update_info_.title = offer.title;
  this->update_info_.summary = now.available ? offer.summary : std::string();
  this->update_info_.release_url = now.available ? offer.release_url : std::string();
  this->update_info_.firmware_url = now.available ? offer.image_url : std::string();
  this->update_info_.md5 = now.available ? offer.md5 : std::string();
  this->update_info_.has_progress = false;
  this->update_info_.progress = 0;
  this->state_ = now.available ? update::UPDATE_STATE_AVAILABLE : update::UPDATE_STATE_NO_UPDATE;
  if (this->refused_ != now.refused) {
    this->refused_ = now.refused;
    if (!this->refused_.empty()) {
      ESP_LOGE(TAG, "%s", now.refused);
      this->note_ = now.refused;
    }
  }
  this->publish_state();
  if (now.available && !was_available) this->get_update_available_trigger()->trigger(this->update_info_);
}

void HatchUpdate::night(int day, int minute) {
  const std::string &latest = this->update_info_.latest_version;
  const bool ready = this->state_ == update::UPDATE_STATE_AVAILABLE &&
                     (this->fallback_ != nullptr ? this->fallback_->may_install_by_itself(latest, RUNNING)
                                                 : this->may_(latest, false) == Install::GO);
  switch (this->night_.tick(day, minute, millis(), this->job_ != nullptr, ready)) {
    case NightInstall::Step::NOTHING: break;
    case NightInstall::Step::LOOK: this->check(); break;
    case NightInstall::Step::INSTALL:
      ESP_LOGW(TAG, "Installing %s by itself", latest.c_str());
      this->perform(false);
      if (this->job_ == nullptr) this->night_.install_ended(false, millis());   // it did not begin
      break;
  }
}

void HatchUpdate::check() {
  if (this->job_ != nullptr) return;
  this->refused_.clear();
  this->look_wanted_ = false;
  if (!this->start_(false, false)) this->status_set_error();
  else this->job_->asked = true;
}

void HatchUpdate::perform(bool force) {
  if (this->job_ != nullptr) return;
  // The one check every install passes, whoever asked: the page, Home Assistant's entity, the Hatch at night.
  // (The task makes it again, on the version the manifest names when the install reads it: updater.h.)
  switch (this->may_(this->update_info_.latest_version, force)) {
    case Install::GO: break;
    case Install::NOTHING: return;
    case Install::ON_TRIAL: this->refuse_(ON_TRIAL_TEXT); return;
    case Install::OLDER: this->refuse_(OLDER_TEXT); return;
  }
  if (this->state_ != update::UPDATE_STATE_AVAILABLE) return;
  this->refused_.clear();
  if (!this->start_(true, force)) {
    this->refuse_(NOT_FETCHED_TEXT);
    return;
  }
  this->state_ = update::UPDATE_STATE_INSTALLING;
  this->update_info_.has_progress = false;
  this->publish_state();
}

// An install that did not happen: what is on offer is shown again, with the reason. `detail`: what is known of the
// way to the image ("HTTP 404", "stopped at 812 of 1934 KB, 30 s quiet"): on the page after the reason, and in
// "Recent" with a word for which reason it is.
void HatchUpdate::refuse_(const char *text, const std::string &detail) {
  ESP_LOGE(TAG, "%s", text);
  if (this->offer_.result != Looked::COULD_NOT) {
    this->show_(this->offer_);
  } else if (this->state_ == update::UPDATE_STATE_INSTALLING) {
    this->state_ = update::UPDATE_STATE_AVAILABLE;
  }
  // (A manifest that offers nothing says why itself; that reason stays.)
  if (this->offer_.result != Looked::REFUSED || this->refused_.empty()) {
    this->refused_ = detail.empty() ? std::string(text) : std::string(text) + ": " + detail;
    this->note_ = detail.empty() ? std::string(text)
                  : (std::string_view(text) == MISMATCH_TEXT ? "Download did not match: " : "Not fetched: ") + detail;
  }
  this->update_info_.has_progress = false;
  this->publish_state();
}

}  // namespace esphome::hatch_update
#endif  // USE_ESP32
