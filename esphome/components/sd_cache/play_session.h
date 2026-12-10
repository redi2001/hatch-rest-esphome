#pragma once

// One pass through one sound: its source (a file on the card, a sound in memory, or a web address, which may be
// copied to the card while it plays), the buffer between source and decoder, the decoder, and the two helper
// tasks. The media source component starts a pass with run() and reports what PlayControl says.
//
// One playback runs as three tasks, so the speaker is never starved by the network or the card:
//   the play task (run() and everything it calls): opens the source, then decodes from `input` to the player;
//   fetch_task_: web or file -> `input`, plus a copy into `cache_ring` on a miss;
//   write_task_: `cache_ring` -> the .part file on the card, renamed into place only if the download completed.
// The decoder only ever waits on its own input. If the card falls behind and `cache_ring` fills, caching of that
// file is abandoned instead of holding up the download.
// A file on repeat is played pass after pass by the same session (pass_loop.h): at the end of the file the fetch
// task waits, the play task rewinds the file and restarts the decoder, and the fetch task reads on.
// The helpers live only inside run(), which waits for both to end before it returns. What the tasks share is
// atomics and the two ring buffers; the plain fields are each written by one task (named at the field) and read by
// another only before that task starts or after it has ended. No lock.

#include "cache_store.h"
#include "card_feed.h"
#include "card_mount.h"
#include "pass_loop.h"
#include "player_tuning.h"
#include "resilience.h"
#include "seek_math.h"

#ifdef USE_ESP32

#include "esphome/components/audio/audio.h"
#include "esphome/components/media_source/media_source.h"
#include "esphome/components/ring_buffer/ring_buffer.h"
#include "esphome/core/static_task.h"

#include <esp_http_client.h>

#include <atomic>
#include <cstdio>
#include <memory>
#include <string>

namespace esphome::audio {
class AudioDecoder;
}  // namespace esphome::audio

namespace esphome::sd_cache {

class OutputSink;

static constexpr size_t CHUNK = 4096;
static constexpr size_t WRITE_CHUNK = 8192;
// Internal RAM is tight once the speaker starts (it failed to with an 8 KB buffer here), so keep this small.
static constexpr size_t FETCH_CHUNK = CARD_READ_CHUNK;
static constexpr size_t HEADER_BYTES = 4096;
// All in PSRAM. The input buffer covers ~1.5 s of 44.1 kHz stereo WAV against network jitter; the card buffer
// covers ~3 s of card write stalls (up to 121 ms seen) before caching is abandoned.
static constexpr size_t DECODER_INPUT_BUFFER = 256 * 1024;
static constexpr size_t CACHE_WRITE_BUFFER = 512 * 1024;
// Start decoding once this much is buffered (or the file has all arrived), waiting at most PREBUFFER_MAX_MS. On a
// miss over a link slower than the audio's data rate, more is buffered first (see prebuffer_()), up to
// MAX_INPUT_BUFFER.
static constexpr size_t PREBUFFER = 64 * 1024;
static constexpr uint32_t PREBUFFER_MAX_MS = 1500;
static constexpr size_t MAX_INPUT_BUFFER = 2 * 1024 * 1024;
// Measure the download for this long before trusting the rate (the first second is a fast burst here).
static constexpr uint32_t RATE_SAMPLE_MS = 3000;
// During a miss, pause to rebuffer when the decoder's input drops below this.
static constexpr size_t REBUFFER_LOW_WATER = 32 * 1024;
// The play task connects (TLS handshake) and decodes; the fetch task reads TLS records.
static constexpr uint32_t PLAY_TASK_STACK = 10240;
static constexpr uint32_t FETCH_TASK_STACK = 8192;
static constexpr uint32_t WRITE_TASK_STACK = 4096;

// What the main loop and the play task tell each other about the playback. All atomics: the main loop writes the
// requests (stop, pause, repeat, seek), the play task and its output sink write the rest.
struct PlayControl {
  std::atomic<bool> stop_requested{false};
  std::atomic<bool> paused{false};
  // Repeat one: the play task starts the file again at the end instead of finishing. The speaker keeps running and
  // the decoder runs ahead of it, so the next pass starts while the last one is still playing: no gap.
  std::atomic<bool> repeat{false};
  std::atomic<bool> failed{false};
  std::atomic<bool> hit{false};
  std::atomic<uint32_t> hits{0}, misses{0};
  // Position and seek.
  std::atomic<uint64_t> out_frames{0};  // audio frames handed to the player in this pass
  std::atomic<uint32_t> out_rate{0};    // their sample rate
  std::atomic<uint32_t> base_ms{0};     // where in the file this pass started
  std::atomic<uint32_t> duration_ms{0};
  std::atomic<bool> seekable{false};
  std::atomic<bool> seek_requested{false};
  std::atomic<uint32_t> seek_ms{0};
  std::atomic<uint32_t> seek_hint_ms{0};
  // The play task's sign of life (resilience.h).
  std::atomic<uint32_t> beat_ms{0};
};

// Play task only: what one pass leaves for the next of the same playback.
struct PlayCarry {
  // Where the next pass starts, and that the pass before it ended for a seek.
  uint32_t start_ms{0};
  uint32_t start_hint_ms{0};
  bool seek_restart{false};
  // What the first pass of a download learned about the file, for a later request from the middle.
  MediaLayout web_layout;
};

// The helper tasks' stacks live in PSRAM: internal RAM is needed for the I2S DMA buffers, and with three internal
// stacks the speaker failed to start. A finished task parks itself; run() deletes it. They outlive a pass so that
// the stacks are allocated once.
struct PlayTasks {
  StaticTask fetch;
  StaticTask write;
};

class PlaySession {
 public:
  // `caching`: caching was on and the card mounted when this playback started.
  PlaySession(media_source::MediaSource *out, CardMount &card, CacheStore &cache, PlayControl &control,
              PlayCarry &carry, PlayTasks &tasks, const std::string &url, bool caching);
  ~PlaySession();

  // Through the sound once; a file on repeat, pass after pass until it is stopped or cannot be read again
  // (pass_loop.h). `again`: a repeat pass, so don't count or log it as a new play. How it ended is in resilience.h:
  // a source that gave up part-way is a failure, not an end. Play task.
  PassEnd run(bool again);

  // A stream broke off and the rest is being asked for on a new connection. Any task.
  static bool reconnecting();

 protected:
  // The steps of run(), in order. Play task.
  bool open_source_(bool again);  // the card, memory or the cache; false: it cannot be played
  void place_(bool again);        // position and seek
  bool open_web_(bool again);     // a source that is not on the card is streamed; false: it cannot be
  bool make_input_();
  void open_cache_writer_();
  void start_helpers_();
  void prebuffer_();
  bool decode_();  // true: it failed
  // What run_passes() (pass_loop.h) asks of a session.
  template<typename Session> friend PassEnd run_passes(Session &session);
  bool pass();
  bool stopped() const { return this->control_.stop_requested.load(); }
  bool seeking() const { return this->carry_.seek_restart; }
  bool source_complete() const { return this->fetch_complete.load() || this->closed_at_end.load(); }
  bool repeat() const { return this->control_.repeat.load(); }
  bool from_file() const { return this->feed.file != nullptr; }
  bool rewind();
  PassEnd finish(bool failed);
  uint64_t download_rate_() const;
  size_t needed_buffer_(uint64_t remaining, uint64_t d) const;

  // The connection (play_http.cpp). open_http_: play task; the others: fetch task.
  static esp_err_t http_event_(esp_http_client_event_t *evt);
  const char *open_http_();
  esp_http_client_handle_t reopen_http_at_(uint64_t from, const char *&error, bool &final);
  bool resume_download_(uint32_t stopped_ms);

  // The helper tasks (play_feed.cpp). arg: PlaySession *.
  static void fetch_task_(void *arg);
  static void write_task_(void *arg);

  media_source::MediaSource *out_;
  CardMount &card_;
  CacheStore &cache_;
  PlayControl &control_;
  PlayCarry &carry_;
  PlayTasks &tasks_;

  std::string url;
  bool caching_;
  // Play task, set by open_source_() for the later steps.
  uint32_t start_ms_{0}, start_hint_ms_{0};
  std::string key_;
  bool local_{false}, cacheable_{false}, store_{false}, adaptive_{false};

  std::string part_path, final_path;
  CardFeed feed;                           // a file on the card or in memory
  // The decoder and where its audio goes: made for the first pass, kept for the passes of a file on repeat.
  std::unique_ptr<audio::AudioDecoder> decoder_;
  std::unique_ptr<OutputSink> sink_;
  esp_http_client_handle_t http{nullptr};  // web (miss)
  std::string content_type;
  int64_t content_length{-1};  // -1: unknown (chunked or a live stream)
  audio::AudioFileType type{audio::AudioFileType::NONE};
  // Bytes per second of the *file* that playback consumes, from its header (0: unknown).
  std::atomic<uint32_t> byte_rate{0};
  std::shared_ptr<ring_buffer::RingBuffer> input;
  size_t input_size{0};
  std::shared_ptr<ring_buffer::RingBuffer> cache_ring;  // null when not caching
  FILE *cache_file{nullptr};
  uint64_t written{0};  // write task
  std::atomic<uint64_t> fetched{0};
  std::atomic<uint32_t> first_byte_ms{0};
  std::atomic<bool> abort{false};  // decoder finished, failed or was stopped: helpers wind down
  std::atomic<bool> fetch_done{false};
  std::atomic<bool> fetch_complete{false};  // the whole file arrived
  std::atomic<bool> closed_at_end{false};   // a download of unknown length that the server closed (resilience.h)
  std::atomic<bool> rewound{false};  // the file is at its start again: the fetch task, which waited, reads on
  std::atomic<bool> fetch_running{false};
  std::atomic<bool> write_running{false};
  std::atomic<bool> cache_abandoned{false};
  const char *abandon_reason{nullptr};
  uint32_t max_read_ms{0}, max_write_ms{0};  // fetch task, write task
  uint32_t resumes{0};  // times the download broke off and was picked up on a new connection (fetch task)
  // What the helper tasks saw of the card in this pass; the play task hands it on to the card.
  std::atomic<bool> card_read_ok{false}, card_read_error{false}, card_write_error{false};
  // Starting part-way (a seek) on the web: the request asks for bytes from `range_from`. (A file: see card_feed.h.)
  uint64_t range_from{0};
  // A download from the start: where its audio is, worked out by the fetch task from the first bytes.
  MediaLayout layout;
  std::atomic<bool> layout_ready{false};
};

}  // namespace esphome::sd_cache

#endif  // USE_ESP32
