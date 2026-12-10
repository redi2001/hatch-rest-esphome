#pragma once

// The sounds on the card as a library: listing a folder (local_library.h), copying a file off the card, fetching
// one onto it (library_fetch.h), and a person's own recordings (recordings.h). The component only forwards here.
//
// Who calls: everything on the main loop, except recording_write(), which the web server's task calls between a
// recording_begin() and a recording_finish() it has itself waited for, and the download, which runs in a task of
// its own (one at a time) and reports through the fetch_* atomics. upload_mutex_ is for the one case of two tasks
// at once: the loop giving up an upload (the card is being put away) while another task writes a piece of it. The
// download task writes fetch_error_ before it sets the state; the loop reads it after.
// A recording that comes in pieces through Home Assistant (recording_pieces.h, the pieces_* calls) is the same
// upload: the main loop decodes each piece and a task that lives as long as the transfer writes it to the card.
// A folder that was listed is kept (library_index.h): whatever adds, removes or renames a file in the library, on
// whichever task, tells the index so, and so does the card being put away (forget_folders()).

#include "card_mount.h"
#include "library_fetch.h"
#include "library_index.h"
#include "local_library.h"
#include "recording_pieces.h"
#include "recordings.h"

#ifdef USE_ESP32

#include <atomic>
#include <mutex>
#include <string>

namespace esphome::sd_cache {

class LibraryService {
 public:
  class Owner {
   public:
    // Who is using the card now (card_use.h). Main loop.
    virtual CardUse card_use() const = 0;
    // What is playing, as it was asked for; only looked at while something plays. Main loop.
    virtual const std::string &library_playing_uri() const = 0;
    // Have the component's loop() run again soon. Any task.
    virtual void library_wake() = 0;
  };

  explicit LibraryService(CardMount &card);
  void set_owner(Owner *owner) { this->owner_ = owner; }
  // This service's part of "who is using the card".
  void fill(CardUse &use) const;

  LibraryPage page(const std::string &directory, int32_t offset, int32_t limit);
  // The card was mounted or is being put away: what was read of its folders is no longer true. Any task.
  void forget_folders() { this->index_.invalidate(); }
  // One piece of a library file (read-only), to copy a sound off the card.
  LibraryChunk read(const std::string &path, int32_t offset, int32_t length);
  // What the original firmware saved for Hatch's app (read_stock_routines): "" and the text, or why not.
  std::string stock_routines(std::string &out);

  // A sound file from a web address in the house onto the card, under /Downloaded. Returns "" when the download
  // has started, else why it has not. It runs beside everything else; ask fetch_status().
  std::string fetch(const std::string &url, const std::string &path, bool replace);
  fetch::Status fetch_status();
  void fetch_cancel() { this->fetch_cancel_.store(true); }

  // A person's own recording onto the card, under /Recordings, in pieces. One at a time, and only while the card
  // has nothing else to do. Each answers "" or what to tell the person.
  std::string recording_begin(const std::string &name, uint64_t bytes);
  std::string recording_write(const uint8_t *data, size_t size);
  std::string recording_finish(std::string &path);
  // Whatever is coming in is given up, by whichever way it comes (the card is being put away).
  void recording_abort();
  // The page's own upload is given up; one that comes in pieces through Home Assistant is not the page's to end.
  void recording_abort_page() {
    if (!this->pieces_active()) this->recording_abort();
  }
  bool recording_active() const { return this->upload_active_.load(); }
  // How long since the last piece arrived. (The moment is written by the web server's task: read with a clock
  // that may be a moment behind it.)
  uint32_t recording_idle_ms() const { return this->upload_touched_.idle_ms(millis()); }
  // Deleting a recording and giving it another title (its file another name). Not the one that is playing.
  std::string recording_delete(const std::string &path);
  std::string recording_rename(const std::string &path, const std::string &title, std::string &new_path);

  // The same recording in pieces, through Home Assistant's actions (recording_pieces.h). One at a time, like every
  // upload. `crc`: the whole file's CRC-32 as eight hex digits, or "" for none. `text`: one piece as base64.
  struct PiecesReply {
    std::string error;  // "" when it went well
    uint32_t transfer{0}, next{0};
    bool wait{false};
    std::string path;  // begin and finish: "/Recordings/<name>", the name the card gave it
  };
  PiecesReply pieces_begin(const std::string &name, int32_t size, const std::string &crc);
  PiecesReply pieces_put(int32_t transfer, int32_t offset, const char *text, size_t length);
  PiecesReply pieces_finish(int32_t transfer);
  PiecesReply pieces_cancel(int32_t transfer);
  bool pieces_active() const { return this->pieces_job_ != nullptr; }
  // A transfer nobody has asked about for recordings::pieces::QUIET_MS, or whose card failed, is given up.
  void pieces_loop();

 protected:
  struct PiecesJob;
  static void pieces_task_(void *arg);
  void pieces_drop_();
  PiecesReply pieces_answer_(const recordings::pieces::Answer &answer);
  // `serial`: the upload the bytes are for (0: whichever is under way).
  std::string recording_write_(uint32_t serial, const uint8_t *data, size_t size);
  static void fetch_task_(void *arg);
  std::string recording_busy_(const std::string &path) const;

  CardMount &card_;
  Owner *owner_{nullptr};
  std::atomic<uint8_t> fetch_state_{0};
  std::atomic<uint32_t> fetch_received_{0}, fetch_total_{0};
  std::atomic<bool> fetch_cancel_{false};
  std::string fetch_url_, fetch_path_, fetch_error_;
  bool fetch_replace_{false};
  recordings::Upload upload_;
  std::mutex upload_mutex_;
  std::atomic<bool> upload_active_{false};
  uint32_t upload_serial_{0};  // which upload is under way; counted and read under upload_mutex_
  recordings::pieces::Transfer pieces_;
  PiecesJob *pieces_job_{nullptr};  // shared with the transfer's task, which frees it
  LastTouch upload_touched_;
  // The last read(): pieces of a file being copied off the card come a few a second.
  uint32_t read_at_ms_{0};
  bool read_seen_{false};
  library::DirIndex index_;
};

}  // namespace esphome::sd_cache

#endif  // USE_ESP32
