#include "library_service.h"
// Who calls what, and on which task: library_service.h.

#ifdef USE_ESP32

#include "card_paths.h"
#include "http_get.h"

#include "esphome/core/log.h"

#include <esp_heap_caps.h>
#include <esp_random.h>
#include <ff.h>
// (after ff.h, whose types it uses)
#include <diskio_sdmmc.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace esphome::sd_cache {

static const char *const TAG = "sd_cache";

// A file is being copied off the card for this long after its last piece was read.
static constexpr uint32_t COPY_QUIET_MS = 10000;

// A folder of the card read through the file system itself, which hands over each record's name, kind and size in
// one pass. (readdir() gives no size, and stat() finds the file by reading the folder again from its start.) The
// records, their order and their names are those readdir() gives: it is the same call underneath.
namespace {
class FatDirReader final : public library::DirReader {
 public:
  explicit FatDirReader(const sdmmc_card_t *card) : card_(card) {}
  ~FatDirReader() override { this->close(); }
  bool open(const std::string &base, const std::string &directory) override {
    this->close();
    this->failed_ = false;
    const BYTE drive = this->card_ != nullptr ? ff_diskio_get_pdrv_card(this->card_) : 0xff;
    if (drive > 9)
      return false;
    const std::string path = std::string(1, char('0' + drive)) + ":" + directory;
    this->open_ = f_opendir(&this->dir_, path.c_str()) == FR_OK;
    return this->open_;
  }
  const char *next() override {
    if (f_readdir(&this->dir_, &this->info_) != FR_OK) {
      this->failed_ = true;
      return nullptr;
    }
    return this->info_.fname[0] != 0 ? this->info_.fname : nullptr;
  }
  bool stat(bool &is_directory, bool &is_file, uint64_t &size) override {
    is_directory = (this->info_.fattrib & AM_DIR) != 0;
    is_file = !is_directory;
    size = uint64_t(this->info_.fsize);
    return true;
  }
  bool failed() const override { return this->failed_; }
  void close() override {
    if (this->open_)
      f_closedir(&this->dir_);
    this->open_ = false;
  }

 protected:
  const sdmmc_card_t *card_;
  FF_DIR dir_{};
  FILINFO info_{};
  bool open_{false};
  bool failed_{false};
};

void *index_alloc(size_t size) { return heap_caps_malloc(size, MALLOC_CAP_SPIRAM); }
void index_free(void *block) { heap_caps_free(block); }
}  // namespace

LibraryService::LibraryService(CardMount &card) : card_(card), index_(library::DirIndex::Memory{index_alloc, index_free}) {}

void LibraryService::fill(CardUse &use) const {
  use.fetching = this->fetch_state_.load() == static_cast<uint8_t>(fetch::State::RUNNING);
  use.uploading = this->upload_active_.load();
  use.copying = this->read_seen_ && elapsed_ms(millis(), this->read_at_ms_) < COPY_QUIET_MS;
}

LibraryPage LibraryService::page(const std::string &directory, int32_t offset, int32_t limit) {
  if (!this->owner_->card_use().present()) {
    LibraryPage result;
    result.error = "Card not mounted";
    return result;
  }
  FatDirReader reader(this->card_.card());
  return this->index_.page(reader, BASE_PATH, directory, offset, limit);
}

LibraryChunk LibraryService::read(const std::string &path, int32_t offset, int32_t length) {
  if (const char *why = this->owner_->card_use().may_start(CardUse::Kind::COPY)) {
    LibraryChunk result;
    result.error = why;
    return result;
  }
  this->read_at_ms_ = millis();
  this->read_seen_ = true;
  return library::read(BASE_PATH, path, offset, length);
}

std::string LibraryService::stock_routines(std::string &out) {
  if (const char *why = this->owner_->card_use().may_start(CardUse::Kind::COPY)) return why;
  return library::read_stock_routines(BASE_PATH, out);
}

// ---- a person's own recording onto the card (recordings.h) ----
std::string LibraryService::recording_begin(const std::string &name, uint64_t bytes) {
  if (const char *why = this->owner_->card_use().may_start(CardUse::Kind::UPLOAD)) return why;
  std::lock_guard lock(this->upload_mutex_);
  // (The card keeps count of its free room once it has been asked, at the mount: this does not read it through.)
  this->card_.refresh_free();
  const std::string error = this->upload_.begin(BASE_PATH, name, bytes, this->card_.free_bytes());
  if (!error.empty()) return error;
  if (++this->upload_serial_ == 0) this->upload_serial_ = 1;
  this->upload_touched_.touch(millis());
  this->upload_active_ = true;
  this->index_.invalidate();  // its part-file is in the folder
  ESP_LOGI(TAG, "Taking a recording of %u bytes as %s", static_cast<unsigned>(bytes), this->upload_.path().c_str());
  return "";
}

std::string LibraryService::recording_write(const uint8_t *data, size_t size) { return this->recording_write_(0, data, size); }

std::string LibraryService::recording_write_(uint32_t serial, const uint8_t *data, size_t size) {
  std::lock_guard lock(this->upload_mutex_);
  // A piece that was on its way to an upload that has ended meanwhile is not the next upload's.
  if (serial != 0 && (serial != this->upload_serial_ || !this->upload_.active())) return recordings::pieces::NONE;
  const std::string error = this->upload_.write(data, size);
  if (error.empty()) {
    this->upload_touched_.touch(millis());
    this->card_.note_ok();
  } else {
    if (error == "The card stopped taking the file") this->card_.note_error("write");
    this->upload_active_ = false;
    this->index_.invalidate();
  }
  return error;
}

std::string LibraryService::recording_finish(std::string &path) {
  std::lock_guard lock(this->upload_mutex_);
  path = this->upload_.path();
  const std::string error = this->upload_.finish();
  this->upload_active_ = false;
  this->index_.invalidate();
  if (error.empty()) {
    this->card_.refresh_free();
    ESP_LOGI(TAG, "%s is on the card (%u bytes)", path.c_str(), static_cast<unsigned>(this->upload_.total()));
  } else {
    ESP_LOGW(TAG, "%s was not kept: %s", path.c_str(), error.c_str());
  }
  return error;
}

void LibraryService::recording_abort() {
  {
    // (Waits for a piece that is being written this moment.)
    std::lock_guard lock(this->upload_mutex_);
    if (this->upload_.active()) ESP_LOGW(TAG, "%s was given up part-way", this->upload_.path().c_str());
    this->upload_.abort();
    this->upload_active_ = false;
    this->index_.invalidate();
  }
  this->pieces_drop_();
}

// ---- the same recording in pieces, through Home Assistant (recording_pieces.h) ----
// What the main loop and the transfer's task share. The loop decodes a piece into `buffer` and sets `pending`; the
// task writes it and clears `pending`. The loop lets go of it with `quit` and never looks at it again; the task
// frees it.
struct LibraryService::PiecesJob final : recordings::pieces::Writer {
  LibraryService *service{nullptr};
  uint32_t serial{0};
  TaskHandle_t task{nullptr};
  uint8_t *buffer{nullptr};
  std::atomic<size_t> pending{0};
  std::atomic<bool> quit{false}, stopped{false};
  std::string error;  // written by the task before `stopped` is set, read by the loop after

  bool busy() const override { return this->pending.load() != 0; }
  std::string failed() const override { return this->stopped.load() ? this->error : std::string(); }
  uint8_t *room() override { return this->buffer; }
  void write(size_t size) override {
    this->pending.store(size);
    xTaskNotifyGive(this->task);
  }
};

void LibraryService::pieces_task_(void *arg) {
  auto *job = static_cast<PiecesJob *>(arg);
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    if (job->quit.load()) break;
    const size_t size = job->pending.load();
    if (size == 0) continue;
    std::string error = job->service->recording_write_(job->serial, job->buffer, size);
    if (!error.empty()) {
      job->error = std::move(error);
      job->stopped.store(true);
    }
    job->pending.store(0);
  }
  heap_caps_free(job->buffer);
  delete job;
  vTaskDelete(nullptr);
}

void LibraryService::pieces_drop_() {
  this->pieces_.close();
  PiecesJob *job = this->pieces_job_;
  if (job == nullptr) return;
  this->pieces_job_ = nullptr;
  const TaskHandle_t task = job->task;
  job->quit.store(true);  // from here the job is the task's
  xTaskNotifyGive(task);
}

LibraryService::PiecesReply LibraryService::pieces_answer_(const recordings::pieces::Answer &answer) {
  PiecesReply reply;
  reply.error = answer.error;
  reply.next = answer.next;
  reply.wait = answer.wait;
  reply.transfer = this->pieces_.id();
  // The transfer ended over this call: nothing of it stays on the card.
  if (!this->pieces_.active() && this->pieces_job_ != nullptr) {
    ESP_LOGW(TAG, "A recording in pieces ended at %u bytes: %s", static_cast<unsigned>(answer.next), answer.error.c_str());
    this->recording_abort();
  }
  return reply;
}

LibraryService::PiecesReply LibraryService::pieces_begin(const std::string &name, int32_t size, const std::string &crc) {
  PiecesReply reply;
  bool crc_given = false;
  uint32_t crc_want = 0;
  if (!recordings::pieces::read_crc(crc, crc_given, crc_want)) {
    reply.error = "That checksum could not be read";
    return reply;
  }
  reply.error = this->recording_begin(name, size > 0 ? static_cast<uint64_t>(size) : 0);
  if (!reply.error.empty()) return reply;
  auto *job = new (std::nothrow) PiecesJob();
  if (job != nullptr) {
    job->buffer = static_cast<uint8_t *>(heap_caps_malloc(recordings::pieces::PIECE_BYTES, MALLOC_CAP_SPIRAM));
    if (job->buffer == nullptr) job->buffer = static_cast<uint8_t *>(heap_caps_malloc(recordings::pieces::PIECE_BYTES, MALLOC_CAP_DEFAULT));
  }
  if (job != nullptr && job->buffer != nullptr) {
    job->service = this;
    {
      std::lock_guard lock(this->upload_mutex_);
      job->serial = this->upload_serial_;
    }
    // Below the audio tasks, like a download: a sound that starts meanwhile is never kept waiting by this.
    if (xTaskCreate(LibraryService::pieces_task_, "sd_pieces", 6144, job, tskIDLE_PRIORITY + 1, &job->task) == pdPASS) {
      this->pieces_job_ = job;
      this->pieces_.open((esp_random() & 0x3FFFFFFFu) + 1, static_cast<uint32_t>(size), crc_given, crc_want, millis());
      reply.transfer = this->pieces_.id();
      reply.path = this->upload_.path();
      this->owner_->library_wake();  // pieces_loop() watches it from here
      return reply;
    }
  }
  if (job != nullptr) {
    heap_caps_free(job->buffer);
    delete job;
  }
  this->recording_abort();
  reply.error = "The Hatch is busy";
  return reply;
}

LibraryService::PiecesReply LibraryService::pieces_put(int32_t transfer, int32_t offset, const char *text, size_t length) {
  recordings::pieces::Answer answer;
  if (this->pieces_job_ == nullptr) {
    answer.error = recordings::pieces::NONE;
    return this->pieces_answer_(answer);
  }
  return this->pieces_answer_(this->pieces_.piece(*this->pieces_job_, transfer, offset, text, length, millis()));
}

LibraryService::PiecesReply LibraryService::pieces_finish(int32_t transfer) {
  recordings::pieces::Answer answer;
  if (this->pieces_job_ == nullptr) {
    answer.error = recordings::pieces::NONE;
    return this->pieces_answer_(answer);
  }
  answer = this->pieces_.finish(*this->pieces_job_, transfer, millis());
  PiecesReply reply = this->pieces_answer_(answer);
  if (!reply.error.empty() || reply.wait) return reply;
  // Every piece is on the card (the task has nothing pending): what the upload still holds, and its name.
  reply.error = this->recording_finish(reply.path);
  this->pieces_drop_();
  return reply;
}

LibraryService::PiecesReply LibraryService::pieces_cancel(int32_t transfer) {
  PiecesReply reply;
  if (this->pieces_job_ == nullptr || !this->pieces_.active()) {
    reply.error = recordings::pieces::NONE;
  } else if (static_cast<int64_t>(transfer) != static_cast<int64_t>(this->pieces_.id())) {
    reply.error = recordings::pieces::OTHER;
  } else {
    this->recording_abort();
  }
  return reply;
}

void LibraryService::pieces_loop() {
  if (this->pieces_job_ == nullptr) return;
  if (this->pieces_.quiet(millis()) || this->pieces_job_->stopped.load()) this->recording_abort();
}

std::string LibraryService::recording_busy_(const std::string &path) const {
  const CardUse use = this->owner_->card_use();
  if (const char *why = use.may_start(CardUse::Kind::CHANGE)) return why;
  // The one file that may not be touched: the one being played. The card does not tell capitals apart.
  if (use.playing && same_file(this->owner_->library_playing_uri(), std::string(library::SCHEME) + path)) return "It is playing; stop it first";
  return "";
}

std::string LibraryService::recording_delete(const std::string &path) {
  std::string error = this->recording_busy_(path);
  if (!error.empty()) return error;
  error = recordings::remove(BASE_PATH, path);
  this->index_.invalidate();
  if (error.empty()) {
    this->card_.refresh_free();
    ESP_LOGI(TAG, "%s was deleted", path.c_str());
  }
  return error;
}

std::string LibraryService::recording_rename(const std::string &path, const std::string &title, std::string &new_path) {
  std::string error = this->recording_busy_(path);
  if (!error.empty()) return error;
  error = recordings::rename(BASE_PATH, path, title, new_path);
  this->index_.invalidate();
  return error;
}

// ---- a sound file onto the card (library_fetch.h) ----
namespace {
class HttpSource final : public fetch::Source {
 public:
  explicit HttpSource(const std::string &url) : url_(url) {}
  int64_t open(std::string &error) override {
    const HttpAnswer answer = http_open_get(http_policy_download(this->url_.c_str()));
    this->http_ = answer.http;
    if (answer.fail == HttpFail::MEMORY) {
      error = "No memory for the download";
      return -1;
    }
    if (answer.fail == HttpFail::CONNECT) {
      error = "The address did not answer";
      return -1;
    }
    if (answer.status != 200) {
      error = "The address answered " + std::to_string(answer.status);
      return -1;
    }
    if (answer.length <= 0) {
      error = "The address did not say how long the file is";
      return -1;
    }
    return answer.length;
  }
  int read(uint8_t *buffer, size_t size) override {
    return esp_http_client_read(this->http_, reinterpret_cast<char *>(buffer), static_cast<int>(size));
  }
  void close() override { http_close(this->http_); }

 protected:
  std::string url_;
  esp_http_client_handle_t http_{nullptr};
};
}  // namespace

std::string LibraryService::fetch(const std::string &url, const std::string &path, bool replace) {
  if (const char *why = this->owner_->card_use().may_start(CardUse::Kind::FETCH)) return why;
  if (!fetch::allowed_url(url)) return "Only a plain http address can be fetched";
  if (!fetch::allowed_target(path)) return "A download can only go to /Downloaded/<name>.mp3 or .wav";
  this->fetch_url_ = url;
  this->fetch_path_ = path;
  this->fetch_replace_ = replace;
  this->fetch_error_.clear();
  this->fetch_received_.store(0);
  this->fetch_total_.store(0);
  this->fetch_cancel_.store(false);
  this->fetch_state_.store(static_cast<uint8_t>(fetch::State::RUNNING));
  // Below the audio tasks: a download never takes time from what is playing.
  if (xTaskCreate(LibraryService::fetch_task_, "sd_fetch", 8192, this, tskIDLE_PRIORITY + 1, nullptr) != pdPASS) {
    this->fetch_error_ = "No memory for the download";
    this->fetch_state_.store(static_cast<uint8_t>(fetch::State::FAILED));
    return this->fetch_error_;
  }
  ESP_LOGI(TAG, "Fetching %s to the card as %s", url.c_str(), path.c_str());
  return "";
}

void LibraryService::fetch_task_(void *arg) {
  auto *self = static_cast<LibraryService *>(arg);
  std::string error;
  if (!self->card_.refresh_free()) {
    error = "The card did not say how much room it has";
  } else {
    HttpSource source(self->fetch_url_);
    error = fetch::download(source, BASE_PATH, self->fetch_path_, self->fetch_replace_, self->card_.free_bytes(),
                            self->fetch_received_, self->fetch_total_, self->fetch_cancel_);
    self->card_.refresh_free();  // a file came, or one that was replaced went
  }
  self->index_.invalidate();  // ... and the folder is no longer as it was listed
  if (error.empty()) {
    ESP_LOGI(TAG, "%s is on the card (%u bytes)", self->fetch_path_.c_str(), static_cast<unsigned>(self->fetch_received_.load()));
  } else {
    ESP_LOGW(TAG, "%s was not fetched: %s", self->fetch_path_.c_str(), error.c_str());
  }
  self->fetch_error_ = error;
  // From here on this task touches nothing on the card: whoever waits to put the card away may go ahead.
  self->fetch_state_.store(static_cast<uint8_t>(error.empty() ? fetch::State::DONE : fetch::State::FAILED));
  self->owner_->library_wake();
  vTaskDelete(nullptr);
}

fetch::Status LibraryService::fetch_status() {
  fetch::Status status;
  status.state = static_cast<fetch::State>(this->fetch_state_.load());
  status.received = this->fetch_received_.load();
  status.total = this->fetch_total_.load();
  if (status.state != fetch::State::IDLE) status.path = this->fetch_path_;
  if (status.state == fetch::State::FAILED) status.error = this->fetch_error_;
  return status;
}

}  // namespace esphome::sd_cache

#endif  // USE_ESP32
