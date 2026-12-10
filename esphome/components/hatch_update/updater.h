#pragma once
// The whole way from what a web server sends to what a Hatch offers and installs. Nothing of the Hatch is touched
// here: the network, the clock, the hash, the signature check and the firmware slot are behind small interfaces
// (transfer.h, signed_manifest.h, and Web below), so that every answer a server can give is tried on a host with
// pretend ones (tests/host/hatch_update/updater_test.cpp). hatch_update.cpp has the real ones.
//
//   look():    the manifest at an address -> what is on offer there, or why nothing is.
//   shown():   what is on offer -> what the Firmware entity shows.
//   install(): the manifest once more, the rules every install passes (install_rules.h), the image into the slot.
//
// What is believed, and when. In a build with a publisher's key nothing in the manifest is looked at before its
// statement's signature has been checked, and the version, the file, its size and its digests are the statement's
// own. A manifest with no statement, or one that is not the publisher's, offers nothing: it never shows as an
// update. Beside the statement the manifest carries three texts that are shown and never acted on (a name, a
// summary, a release address); they are not signed, so they are taken only from a manifest whose statement is the
// publisher's, cut short, and the address only when it is an https:// one.
#include <memory>
#include <string>
#include <string_view>
#include "install_rules.h"
#include "signed_manifest.h"
#include "transfer.h"

namespace esphome::hatch_update {

// One answer of a web server. Letting go of it ends the connection.
struct Reply : Stream {
  virtual int status() = 0;         // the HTTP status
  virtual size_t announced() = 0;   // the length the server said its reply has; 0 when it sends it in pieces
  virtual std::string content_range() { return ""; }   // its Content-Range header, for a reply to get_from()
};
struct Web {
  virtual ~Web() = default;
  // nullptr: there was no answer at all.
  virtual std::unique_ptr<Reply> get(const std::string &url) = 0;
  // From byte `from` on ("Range: bytes=<from>-"). A server, or a Web, that does not do ranges sends all of it.
  virtual std::unique_ptr<Reply> get_from(const std::string &url, size_t from) {
    (void) from;
    return this->get(url);
  }
  // After a get() that had no answer: which part of the way failed, in a few words.
  virtual const char *no_answer() { return "no answer"; }
};

// How often, and after what pauses, one install asks again for the image. A try that brought part of the image
// lets the next one go on from there; only tries that brought nothing count towards giving up. Pauses grow:
// 2, 5, 10, 20, 30 s.
struct FetchTries {
  static constexpr uint8_t FRUITLESS_MAX = 5;   // tries in a row that brought nothing
  static constexpr uint8_t ALL_MAX = 24;        // every try of one install
  static constexpr uint32_t pause_ms(uint8_t fruitless) {
    return fruitless <= 1 ? 2000u : fruitless == 2 ? 5000u : fruitless == 3 ? 10000u : fruitless == 4 ? 20000u : 30000u;
  }
};
// A part of the image that does not come for this long ends the try (the network layer's own wait for a reply is
// shorter: a link that is slow for a while is waited for, not given up on).
constexpr uint32_t IMAGE_QUIET_MS = 30000;
// Requests for the manifest at the start of one install.
constexpr uint8_t MANIFEST_TRIES = 3;

// The signed image from `url` into the slot: asked for again after a failure, from where the slot ends when the
// server sends ranges, never past the signed size, and made the one to start only when all of it is the signed
// image (its size and its SHA-256). The slot is opened at the first reply that brings the image and aborted on
// every outcome but OK. `why`: the last failure (NONE on OK); `tries`: the requests made.
inline Received fetch_image(Web &web, Pace &pace, Hasher &hasher, Slot &slot, uint32_t timeout_ms, const std::string &url,
                            const Statement &statement, Failure &why, uint8_t *tries = nullptr) {
  why = Failure{};
  const size_t size = statement.size;
  why.of = size;
  uint8_t asked = 0, fruitless = 0;
  if (tries != nullptr) *tries = 0;
  if (size == 0 || size > MAX_IMAGE) {
    why.what = Failed::SIZE;
    return Received::WRONG_SIZE;
  }
  bool open = false, ranges = true;
  size_t total = 0;
  const auto give_up = [&](Received result) {
    if (open) slot.abort();
    return result;
  };
  while (true) {
    if (pace.cancelled()) return give_up(Received::STOPPED);
    const size_t before = total;
    asked++;
    if (tries != nullptr) *tries = asked;
    {
      const bool ranged = total != 0 && ranges;
      const auto reply = ranged ? web.get_from(url, total) : web.get(url);
      if (reply == nullptr) {
        why = Failure{};
        why.what = Failed::NO_ANSWER;
        why.text = web.no_answer();
        why.at = total;
        why.of = size;
      } else {
        size_t skip = 0;
        const size_t announced = reply->announced();
        switch (judge_reply(reply->status(), reply->content_range(), announced, total, size, skip, ranged)) {
          case ReplyUse::WRONG_SIZE:
            why = Failure{};
            why.what = Failed::SIZE;
            why.code = static_cast<long>(announced);
            why.at = total;
            why.of = size;
            return give_up(Received::WRONG_SIZE);
          case ReplyUse::BAD_STATUS:
            why = Failure{};
            why.what = Failed::STATUS;
            why.code = reply->status();
            why.at = total;
            why.of = size;
            break;
          case ReplyUse::BAD_RANGE:
            // Not the rest of the image: from here on all of it is asked for, and what is in the slot read past.
            why = Failure{};
            why.what = Failed::RANGE;
            why.at = total;
            why.of = size;
            ranges = false;
            break;
          case ReplyUse::USE:
            if (!open) {
              if (!slot.begin(size)) {
                why.what = Failed::SLOT;
                return Received::NO_SLOT;
              }
              open = true;
              if (!hasher.start()) {
                why.what = Failed::READ_ERROR;
                return give_up(Received::STOPPED);
              }
            }
            if (receive_part(*reply, pace, hasher, slot, timeout_ms, announced, size, total, skip, why)) {
              const Received result = finish_image(hasher, slot, statement, why);
              if (result == Received::OK) why = Failure{};
              return result == Received::OK ? result : give_up(result);
            }
            // The image is not what was signed, or the slot cannot take it: asking again changes nothing.
            if (why.what == Failed::LONGER || why.what == Failed::SLOT) return give_up(received_for(why.what));
            break;
        }
      }
    }
    // The connection is let go before the pause.
    fruitless = total > before ? 0 : static_cast<uint8_t>(fruitless + 1);
    if (fruitless >= FetchTries::FRUITLESS_MAX || asked >= FetchTries::ALL_MAX) return give_up(Received::STOPPED);
    rest(pace, FetchTries::pause_ms(fruitless == 0 ? 1 : fruitless));
  }
}

// Whose updates this build installs. No key: a build of one's own, which takes ESPHome's manifest as it is.
struct Trust {
  const uint8_t *const *keys{nullptr};
  size_t count{0};
  Verifier *verifier{nullptr};
  std::string_view chip{"ESP32"};   // the manifest's "chipFamily" a build without a key picks its entry by
};

constexpr size_t MAX_TITLE = 64, MAX_SUMMARY = 255, MAX_RELEASE_URL = 200;

enum class Looked : uint8_t {
  COULD_NOT,   // no answer, not all of it, too much of it, or not a manifest: nothing is known ("couldn't check")
  REFUSED,     // a manifest that offers nothing to this Hatch: `refused` says why
  FOUND,       // `version` is what is there (it may be the one running, or an older one)
};
struct Offer {
  Looked result{Looked::COULD_NOT};
  const char *refused{""};
  bool is_signed{false};
  Statement statement;                      // is_signed only
  std::string version, image_url, md5;      // from the statement when signed
  std::string title, summary, release_url;  // shown, never acted on
  Failure failure;                          // COULD_NOT: what happened to the request (NONE: it was not a manifest)
};

namespace updater_detail {
constexpr bool https(std::string_view url) { return url.size() > 8 && url.substr(0, 8) == "https://"; }
inline std::string cut(const std::string &text, size_t max) { return text.size() > max ? text.substr(0, max) : text; }
inline void shown_texts(const Manifest &manifest, const Build *build, Offer &offer) {
  offer.title = cut(manifest.name, MAX_TITLE);
  if (build == nullptr) return;
  offer.summary = cut(build->summary, MAX_SUMMARY);
  if (https(build->release_url) && build->release_url.size() <= MAX_RELEASE_URL) offer.release_url = build->release_url;
}
}  // namespace updater_detail

// What the manifest at `url` offers a Hatch that reads `channel` there ("stable", "early", or "" for an address
// set by hand). Only an https:// address is asked.
inline Offer look(Web &web, Pace &pace, uint32_t timeout_ms, std::string_view url, std::string_view channel, const Trust &trust) {
  using namespace updater_detail;
  Offer offer;
  if (!https(url)) return offer;
  Manifest manifest;
  {
    std::vector<uint8_t> bytes;
    {
      const auto reply = web.get(std::string(url));
      if (reply == nullptr) {
        offer.failure.what = Failed::NO_ANSWER;
        offer.failure.text = web.no_answer();
        return offer;
      }
      if (reply->status() != 200) {
        offer.failure.what = Failed::STATUS;
        offer.failure.code = reply->status();
        return offer;
      }
      if (!read_bounded(*reply, pace, timeout_ms, reply->announced(), MAX_MANIFEST, bytes)) {
        offer.failure.what = Failed::STALLED;
        offer.failure.quiet_s = timeout_ms / 1000;
        return offer;
      }
    }
    // Something else than a manifest (the sign-in page of a hotel's Wi-Fi, an error page sent as 200): nothing is known.
    if (!read_manifest({reinterpret_cast<const char *>(bytes.data()), bytes.size()}, manifest)) return offer;
  }
  if (trust.count == 0 || trust.keys == nullptr || trust.verifier == nullptr) {
    // A build of one's own: ESPHome's manifest as it is.
    const Build *build = nullptr;
    for (const auto &b : manifest.builds)
      if (build == nullptr && b.chip == trust.chip && !b.path.empty() && !b.md5.empty()) build = &b;
    if (trust.count != 0 || build == nullptr || manifest.version.empty()) return offer;
    const std::string image = resolve(url, build->path);
    if (!https(image)) return offer;
    offer.result = Looked::FOUND;
    offer.version = manifest.version;
    offer.image_url = image;
    offer.md5 = build->md5;
    shown_texts(manifest, build, offer);
    return offer;
  }
  // The signature before anything else in the file.
  Statement statement;
  if (check_statement(manifest.statement_b64, manifest.signature_b64, trust.keys, trust.count, *trust.verifier, statement) != Proof::SIGNED) {
    offer.result = Looked::REFUSED;
    offer.refused = NOT_SIGNED_TEXT;
    return offer;
  }
  // Signed for the channel this Hatch reads: the early build put where the stable one belongs is not for everyone.
  if (!channel_ok(statement.channel, channel)) {
    offer.result = Looked::REFUSED;
    offer.refused = OTHER_CHANNEL_TEXT;
    return offer;
  }
  const std::string image = resolve(url, statement.path);
  if (!https(image)) {
    offer.result = Looked::REFUSED;
    offer.refused = NOT_SIGNED_TEXT;
    return offer;
  }
  offer.result = Looked::FOUND;
  offer.is_signed = true;
  offer.version = statement.version;
  offer.image_url = image;
  offer.md5 = statement.md5;
  const Build *build = nullptr;
  for (const auto &b : manifest.builds)
    if (build == nullptr && b.path == statement.path) build = &b;
  shown_texts(manifest, build, offer);
  offer.statement = std::move(statement);
  return offer;
}

// What the Firmware entity shows after a look.
struct Shown {
  bool known{false};        // false: the look failed; what was shown before stays, marked "couldn't check"
  bool available{false};    // a version other than the one running is offered (newer, or older: install_rules.h)
  std::string latest;       // the version on offer; the one running when nothing is
  const char *refused{""};  // why the manifest there offers nothing
};
inline Shown shown(const Offer &offer, std::string_view running) {
  Shown out;
  out.latest = std::string(running);
  if (offer.result == Looked::COULD_NOT) return out;
  out.known = true;
  if (offer.result == Looked::REFUSED) {
    out.refused = offer.refused;
    return out;
  }
  if (offer.version.empty() || hatch_fallback::same_version(offer.version, running)) return out;
  out.available = true;
  out.latest = offer.version;
  return out;
}

enum class Installed : uint8_t {
  DONE,        // the signed image is in the slot and the slot is the one to start from
  NOTHING,     // what is there is the version running
  REFUSED,     // `why` says why not
  UNCHECKED,   // a build without a key: the rules passed; `offer` names the file ESPHome's own install fetches
};
struct Outcome {
  Installed result{Installed::REFUSED};
  const char *why{NOT_FETCHED_TEXT};
  Failure failure;   // what went wrong on the way to the image, when that is why (`why` NOT_FETCHED_TEXT or MISMATCH_TEXT)
  uint8_t tries{0};  // the requests for the image
  Offer offer;       // what the look of this install found (result COULD_NOT: nothing)
};
// The reason of an install that did not happen, with what is known of the way: for the page and the log.
inline std::string outcome_detail(const Outcome &out) {
  if (out.failure.what != Failed::NONE) return failure_text(out.failure);
  if (out.offer.result != Looked::COULD_NOT) return "";
  // The manifest itself did not come.
  if (out.offer.failure.what == Failed::STALLED) return "manifest unreadable";
  if (out.offer.failure.what != Failed::NONE) return "manifest: " + failure_text(out.offer.failure);
  return "not a manifest";
}
inline std::string outcome_text(const Outcome &out) {
  const std::string detail = outcome_detail(out);
  return detail.empty() ? std::string(out.why) : std::string(out.why) + ": " + detail;
}
// One install. The manifest is read again, so that what is installed is what is there now, and only `wanted`, the
// version that was shown to whoever asked. `allow_older`: a person's choice to go back (install_rules.h).
inline Outcome install(Web &web, Pace &pace, Hasher &hasher, Slot &slot, uint32_t timeout_ms, std::string_view url,
                       std::string_view channel, const Trust &trust, std::string_view wanted, std::string_view running,
                       bool proven, bool allow_older) {
  Outcome out;
  // The manifest, asked for again a few times when it does not come (a moment after a release, a weak link).
  for (uint8_t i = 1;; i++) {
    out.offer = look(web, pace, timeout_ms, url, channel, trust);
    if (out.offer.result != Looked::COULD_NOT || i >= MANIFEST_TRIES || pace.cancelled()) break;
    rest(pace, FetchTries::pause_ms(i));
  }
  if (out.offer.result == Looked::COULD_NOT) return out;
  if (out.offer.result == Looked::REFUSED) {
    out.why = out.offer.refused;
    return out;
  }
  if (out.offer.version != wanted) {
    out.why = CHANGED_TEXT;
    return out;
  }
  switch (may_install(out.offer.version, running, proven, allow_older)) {
    case Install::GO: break;
    case Install::NOTHING: out.result = Installed::NOTHING; out.why = ""; return out;
    case Install::ON_TRIAL: out.why = ON_TRIAL_TEXT; return out;
    case Install::OLDER: out.why = OLDER_TEXT; return out;
  }
  if (!out.offer.is_signed) {
    out.result = Installed::UNCHECKED;
    out.why = "";
    return out;
  }
  const uint32_t quiet = timeout_ms > IMAGE_QUIET_MS ? timeout_ms : IMAGE_QUIET_MS;
  switch (fetch_image(web, pace, hasher, slot, quiet, out.offer.image_url, out.offer.statement, out.failure, &out.tries)) {
    case Received::OK: out.result = Installed::DONE; out.why = ""; break;
    // The statement was the publisher's (the look above checked it); it is the image that is not what it names.
    case Received::WRONG_SIZE:
    case Received::NOT_SIGNED: out.why = MISMATCH_TEXT; break;
    case Received::STOPPED:
    case Received::NO_SLOT: break;
  }
  return out;
}

}  // namespace esphome::hatch_update
