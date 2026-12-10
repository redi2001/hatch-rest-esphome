// A file on repeat is played pass after pass by one session (pass_loop.h), read again from its start each time
// (card_feed.h); whatever stands in the way of that ends the session the way it always ended, and whoever runs it
// starts another. Driven by tests/test_sd_cache_seek.py.
#define _GNU_SOURCE 1
#include "card_feed.h"
#include "pass_loop.h"
#include <cassert>
#include <cstring>
#include <string>
#include <unistd.h>
#include <vector>
#if defined(__GLIBC__)
#include <stdio_ext.h>
#endif

using namespace esphome::sd_cache;

static int opens = 0, closes = 0;

// A session as PlaySession is one, with the decoder and the tasks taken out: a pass reads the file to its end and
// counts as heard what it read.
struct Session {
  CardFeed feed;
  std::string &heard;
  bool repeat_on{true}, stop{false}, seek{false}, streamed{false};
  int passes{0}, rewinds{0};
  int repeat_off_in_pass{-1}, stop_in_pass{-1}, seek_in_pass{-1}, no_rewind_after_pass{-1};
  bool complete{false};
  CardFeed::Read last{CardFeed::Read::DATA};

  explicit Session(std::string &heard) : heard(heard) {}
  bool pass() {
    this->passes++;
    this->complete = false;
    uint8_t buffer[CARD_READ_CHUNK];
    size_t n = 0;
    size_t in_pass = 0;
    for (;;) {
      if (this->passes == this->stop_in_pass && in_pass >= 3000) {
        this->stop = true;
        return false;
      }
      if (this->passes == this->seek_in_pass && in_pass >= 3000) {
        this->seek = true;
        return false;
      }
      this->last = this->feed.read(buffer, sizeof(buffer), n);
      if (this->last != CardFeed::Read::DATA)
        break;
      this->heard.append(reinterpret_cast<char *>(buffer), n);
      in_pass += n;
    }
    this->complete = this->last == CardFeed::Read::END;
    if (this->passes == this->repeat_off_in_pass)
      this->repeat_on = false;
    return false;
  }
  bool stopped() const { return this->stop; }
  bool seeking() const { return this->seek; }
  bool source_complete() const { return this->complete; }
  bool repeat() const { return this->repeat_on; }
  bool from_file() const { return !this->streamed; }
  bool rewind() {
    if (this->passes == this->no_rewind_after_pass || !this->feed.rewind())
      return false;
    this->rewinds++;
    return true;
  }
  PassEnd finish(bool failed) {
    this->feed.close();
    closes++;
    return pass_end(failed, this->stop, this->seek, this->complete);
  }
};

// A file that the card stops giving after `good` bytes.
struct Failing {
  FILE *real;
  long good;
};
static ssize_t failing_read(void *cookie, char *buffer, size_t size) {
  auto *f = static_cast<Failing *>(cookie);
  const long at = ftell(f->real);
  if (at >= f->good) {
    errno = EIO;
    return -1;
  }
  return ssize_t(fread(buffer, 1, std::min<size_t>(size, size_t(f->good - at)), f->real));
}
static int failing_seek(void *cookie, off64_t *offset, int whence) {
  auto *f = static_cast<Failing *>(cookie);
  if (fseek(f->real, long(*offset), whence) != 0) return -1;
  *offset = ftell(f->real);
  return 0;
}

int main(int argc, char **argv) {
  assert(argc == 2);
  const std::string path = std::string(argv[1]) + "/loop.wav";
  std::string sound(20001, '\0');
  for (size_t i = 0; i < sound.size(); i++) sound[i] = char((i * 131 + i / 7) & 0xff);
  { FILE *w = fopen(path.c_str(), "wb"); assert(w != nullptr); fwrite(sound.data(), 1, sound.size(), w); fclose(w); }
  const auto times = [&](int n) { std::string all; for (int i = 0; i < n; i++) all += sound; return all; };

  // The rule: only a file, only on repeat, only when the pass was heard out.
  assert(loop_in_place(false, false, false, true, true, true));
  assert(!loop_in_place(false, false, false, true, false, true));   // repeat is off
  assert(!loop_in_place(false, false, false, true, true, false));   // a stream
  assert(!loop_in_place(true, false, false, true, true, true));     // the decoder failed
  assert(!loop_in_place(false, true, false, true, true, true));     // stopped
  assert(!loop_in_place(false, false, true, true, true, true));     // a seek: the next pass starts elsewhere
  assert(!loop_in_place(false, false, false, false, true, true));   // the card stopped giving the file

  // A file on the card is opened for reading a card-sized piece at a time, and read again from its start.
  {
    CardFeed feed;
    assert(feed.open(path.c_str()));
    uint8_t piece[100];
    size_t n = 0;
    assert(feed.read(piece, sizeof(piece), n) == CardFeed::Read::DATA && n == 100 && memcmp(piece, sound.data(), 100) == 0);
#if defined(__GLIBC__)
    assert(__fbufsize(feed.file) == CARD_READ_CHUNK);
#endif
    assert(lseek(fileno(feed.file), 0, SEEK_CUR) == off_t(CARD_READ_CHUNK));
    assert(feed.rewind() && feed.read(piece, sizeof(piece), n) == CardFeed::Read::DATA && memcmp(piece, sound.data(), 100) == 0);
    feed.close();
    assert(feed.file == nullptr && !feed.rewind() && !feed.open((path + ".missing").c_str()));
  }

  // Seven passes with one session: the file is opened once, every byte of every pass is heard in order, and the
  // session ends at the end of the pass in which repeat was switched off.
  {
    std::string heard;
    Session session(heard);
    assert(session.feed.open(path.c_str()));
    opens++;
    session.repeat_off_in_pass = 7;
    assert(run_passes(session) == PassEnd::ENDED);
    assert(session.passes == 7 && session.rewinds == 6 && opens == 1 && closes == 1 && heard == times(7));
    assert(!pass_again(PassEnd::ENDED, session.repeat()));
  }
  // The alarm tone: a sound in memory loops the same way.
  {
    std::string heard;
    Session session(heard);
    assert(session.feed.open_memory(reinterpret_cast<const uint8_t *>(sound.data()), sound.size()));
    session.repeat_off_in_pass = 40;
    assert(run_passes(session) == PassEnd::ENDED && session.passes == 40 && heard == times(40));
  }
  // Repeat off from the start: one pass, as ever.
  {
    std::string heard;
    Session session(heard);
    assert(session.feed.open(path.c_str()));
    session.repeat_on = false;
    assert(run_passes(session) == PassEnd::ENDED && session.passes == 1 && session.rewinds == 0 && heard == sound);
  }
  // A pass that started part-way (a seek in a WAV: its header, then the audio from the place asked for) is
  // followed by whole passes.
  {
    std::string heard;
    Session session(heard);
    assert(session.feed.open(path.c_str()));
    session.feed.head_left = 44;
    session.feed.resume_at = 9000;
    session.repeat_off_in_pass = 3;
    assert(run_passes(session) == PassEnd::ENDED && session.passes == 3);
    assert(heard == sound.substr(0, 44) + sound.substr(9000) + sound + sound);
  }
  // In the middle of looping the file cannot be put back to its start: the session ends as a pass always ended
  // ("ended", repeat still on), so another session is started for the next pass, and nothing is lost or doubled.
  {
    std::string heard;
    int sessions = 0;
    PassEnd end;
    bool repeat = true;
    do {
      Session session(heard);
      assert(session.feed.open(path.c_str()));
      sessions++;
      if (sessions == 1) session.no_rewind_after_pass = 3;
      if (sessions == 2) session.repeat_off_in_pass = 2;
      end = run_passes(session);
      repeat = session.repeat();
      assert(end == PassEnd::ENDED);
    } while (pass_again(end, repeat));
    assert(sessions == 2 && heard == times(5));
  }
  // ... the same when the file itself cannot be read again from its start (here: a pipe).
  {
    int ends[2];
    assert(pipe(ends) == 0);
    assert(write(ends[1], sound.data(), 4000) == 4000);
    close(ends[1]);
    std::string heard;
    Session session(heard);
    session.feed.file = fdopen(ends[0], "rb");
    assert(session.feed.file != nullptr);
    assert(run_passes(session) == PassEnd::ENDED && session.passes == 1 && session.rewinds == 0 && heard == sound.substr(0, 4000));
    assert(pass_again(PassEnd::ENDED, session.repeat()));   // the caller starts another session
  }
  // In the middle of the third pass the card stops giving the file: a failure, not an end. What was read is
  // heard, the file is not started again, and no other session follows.
  {
    std::string heard;
    Session session(heard);
    Failing failing{fopen(path.c_str(), "rb"), 100000};
    assert(failing.real != nullptr);
    cookie_io_functions_t io = {failing_read, nullptr, failing_seek, nullptr};
    session.feed.file = fopencookie(&failing, "rb", io);
    assert(session.feed.file != nullptr);
    setvbuf(session.feed.file, nullptr, _IOFBF, CARD_READ_CHUNK);
    // Two whole passes, then the card fails 8192 bytes into the third.
    struct Trip : Session {
      using Session::Session;
      Failing *failing{nullptr};
      bool rewind() {
        if (!Session::rewind()) return false;
        if (this->passes == 2) this->failing->good = 8192;
        return true;
      }
    };
    Trip trip(heard);
    trip.feed = session.feed;
    trip.failing = &failing;
    const PassEnd end = run_passes(trip);
    assert(end == PassEnd::FAILED && trip.passes == 3 && trip.last == CardFeed::Read::FAILED);
    assert(heard == times(2) + sound.substr(0, 8192));
    assert(!pass_again(end, trip.repeat()));
    fclose(failing.real);
  }
  // A stop in the middle of a pass, and a seek: the session ends there.
  {
    std::string heard;
    Session session(heard);
    assert(session.feed.open(path.c_str()));
    session.stop_in_pass = 4;
    assert(run_passes(session) == PassEnd::STOPPED && session.passes == 4 && heard.size() > 3 * sound.size() && heard.size() < 4 * sound.size());
    std::string heard2;
    Session seeker(heard2);
    assert(seeker.feed.open(path.c_str()));
    seeker.seek_in_pass = 2;
    const PassEnd end = run_passes(seeker);
    assert(end == PassEnd::SEEK && seeker.passes == 2 && pass_again(end, true));
  }
  // A stream on repeat is never played again by the same session: its next pass may come from the card.
  {
    std::string heard;
    Session session(heard);
    assert(session.feed.open(path.c_str()));
    session.streamed = true;
    assert(run_passes(session) == PassEnd::ENDED && session.passes == 1 && pass_again(PassEnd::ENDED, session.repeat()));
  }
  std::puts("loop ok");
  return 0;
}
