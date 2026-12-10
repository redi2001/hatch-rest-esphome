// Who may use the card when (card_use.h), and what a file is by its name (audio_ext.h).
#include "card_use.h"
#include "audio_ext.h"
#include <cassert>
#include <string>

using namespace esphome::sd_cache;
using Kind = CardUse::Kind;

static CardUse quiet() {
  CardUse use;
  use.mounted = true;
  use.library = true;
  return use;
}
static std::string why(const CardUse &use, Kind kind) {
  const char *text = use.may_start(kind);
  return text == nullptr ? "" : text;
}
static const Kind ALL[] = {Kind::PLAY, Kind::FETCH, Kind::UPLOAD, Kind::COPY, Kind::CHANGE, Kind::CLEAR_CACHE};

int main() {
  { // A quiet card takes anything, and may be put away.
    const CardUse use = quiet();
    for (const Kind kind : ALL) assert(use.may_start(kind) == nullptr);
    assert(use.may_unmount() && use.idle() && !use.must_stop_playing() && !use.must_stop_fetching());
  }
  { // No card, or a card put away for a power-off: nothing begins, whatever else is true.
    CardUse none = quiet();
    none.mounted = false;
    CardUse held = quiet();
    held.held = true;
    for (const Kind kind : ALL) assert(why(none, kind) == "Card not mounted" && why(held, kind) == "Card not mounted");
  }
  { // The library switched off: sounds still play and the cache can be cleared; nothing is added or changed.
    CardUse use = quiet();
    use.library = false;
    assert(use.may_start(Kind::PLAY) == nullptr && use.may_start(Kind::CLEAR_CACHE) == nullptr && use.may_start(Kind::COPY) == nullptr);
    for (const Kind kind : {Kind::FETCH, Kind::UPLOAD, Kind::CHANGE}) assert(why(use, kind) == "The card's library is switched off");
  }
  { // A sound is playing: it wins. Nothing is written beside it, the cache is not cleared under it, and the card
    // stays until it has been asked to end and has ended.
    for (const bool caching : {false, true}) {
      CardUse use = quiet();
      use.playing = true;
      use.caching = caching;
      for (const Kind kind : {Kind::FETCH, Kind::UPLOAD, Kind::CLEAR_CACHE})
        assert(why(use, kind) == "The Hatch is playing; try again when it is quiet");
      assert(use.may_start(Kind::CHANGE) == nullptr && use.may_start(Kind::COPY) == nullptr);
      assert(!use.may_unmount() && use.must_stop_playing() && !use.must_stop_fetching() && !use.idle());
    }
  }
  { // A download is running: a sound may start beside it, a second download or an upload may not, and the card is
    // not taken from under it.
    CardUse use = quiet();
    use.fetching = true;
    assert(use.may_start(Kind::PLAY) == nullptr && use.may_start(Kind::COPY) == nullptr && use.may_start(Kind::CLEAR_CACHE) == nullptr);
    assert(why(use, Kind::FETCH) == "A download is already running");
    assert(why(use, Kind::UPLOAD) == "A download is running; try again when it has finished");
    assert(!use.may_unmount() && use.must_stop_fetching() && !use.must_stop_playing() && !use.idle());
  }
  { // A recording is coming in: no second one and no download; a sound plays all the same. The card may be put
    // away (the unmount gives the upload up itself), but it is not a moment for work on the card.
    CardUse use = quiet();
    use.uploading = true;
    assert(why(use, Kind::UPLOAD) == "Another recording is being added");
    assert(why(use, Kind::FETCH) == "A recording is being added; try again when it has finished");
    assert(use.may_start(Kind::PLAY) == nullptr && use.may_unmount() && !use.idle());
  }
  { // A file is being copied off the card: nothing is written meanwhile.
    CardUse use = quiet();
    use.copying = true;
    for (const Kind kind : {Kind::FETCH, Kind::UPLOAD})
      assert(why(use, kind) == "A sound is being copied off the card; try again when it has finished");
    assert(use.may_start(Kind::PLAY) == nullptr && use.may_start(Kind::COPY) == nullptr && use.may_unmount() && !use.idle());
  }
  { // The mount task is at work: the card is not unmounted under it.
    CardUse use;
    use.mounting = true;
    assert(!use.may_unmount() && !use.idle());
  }
  { // What is said first when several things are true (what a person can do something about comes first).
    CardUse use = quiet();
    use.fetching = use.copying = use.playing = true;
    assert(why(use, Kind::UPLOAD) == "A download is running; try again when it has finished");
    use.fetching = false;
    assert(why(use, Kind::UPLOAD) == "A sound is being copied off the card; try again when it has finished");
  }

  // --- names ---
  namespace ext = audio_ext;
  assert(ext::kind_of("a.mp3") == ext::Kind::MP3 && ext::kind_of("A.MP3") == ext::Kind::MP3 && ext::kind_of("/Sleep_Sounds/x.Wav") == ext::Kind::WAV);
  assert(ext::kind_of("x.FLAC") == ext::Kind::FLAC && ext::kind_of("x.flac") == ext::Kind::FLAC);
  for (const char *none : {"", "mp3", "x.", "x.m4a", "x.mp3.part", "x.mp3.old", "/a.wav/b", "x.wav ", "x.mp33"}) assert(ext::kind_of(none) == ext::Kind::NONE);
  assert(std::string(ext::ending(ext::Kind::WAV)) == "wav" && ext::ending(ext::Kind::NONE) == nullptr);
  assert(ext::storable(ext::Kind::MP3) && ext::storable(ext::Kind::WAV) && !ext::storable(ext::Kind::FLAC) && !ext::storable(ext::Kind::NONE));
  assert(ext::playable(ext::Kind::MP3) && ext::playable(ext::Kind::WAV) && !ext::playable(ext::Kind::NONE) && !ext::playable_name("x.txt"));
  assert(ext::lower(std::string("AbC-9.Z")) == "abc-9.z" && ext::ends_with_text("Story.MP3.PART", ".part") && !ext::ends_with_text("part", ".part"));
  // The same file on the card, whatever the capitals; never two different ones.
  assert(same_file("/Recordings/Story.mp3", "/recordings/STORY.MP3"));
  assert(same_file("hatch-library:///Recordings/a b.wav", "hatch-library:///Recordings/A B.WAV"));
  assert(!same_file("/Recordings/Story.mp3", "/Recordings/Story2.mp3") && !same_file("/Recordings/Story.mp3", "/Recordings/Story.mp") && !same_file("a", ""));
  assert(same_file("", ""));
  return 0;
}
