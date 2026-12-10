// The whole updater, from the bytes a web server sends to what a Hatch shows and installs
// (esphome/components/hatch_update/updater.h), with a pretend server, clock, hash, signature check and firmware
// slot. Driven by tests/test_hatch_update.py.
#include "updater.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

using namespace esphome::hatch_update;

// ---- a pretend web ----
// What one address answers: `body` in pieces of `piece` bytes, with its length announced or not (a reply "in
// pieces", as a server that sends chunks does). `stall_at`: from there on nothing comes and it never ends.
// `fail_at`: the connection breaks there. `ends` false: the reply just stops without saying it is over.
struct Page {
  std::string body;
  int status{200};
  bool announce{true}, ends{true}, answers{true};
  size_t piece{100}, stall_at{SIZE_MAX}, fail_at{SIZE_MAX};
  size_t announced_as{SIZE_MAX};   // a length other than the body's
};
struct Answer : Reply {
  explicit Answer(const Page &page, int &open) : page_(page), open_(open) { open_++; }
  ~Answer() override { open_--; }
  int read(uint8_t *buffer, size_t max) override {
    if (sent_ >= page_.fail_at) return -1;
    if (sent_ >= page_.stall_at || sent_ >= page_.body.size()) return 0;
    size_t n = page_.body.size() - sent_;
    if (n > page_.piece) n = page_.piece;
    if (n > max) n = max;
    if (page_.stall_at != SIZE_MAX && sent_ + n > page_.stall_at) n = page_.stall_at - sent_;
    std::memcpy(buffer, page_.body.data() + sent_, n);
    sent_ += n;
    return static_cast<int>(n);
  }
  bool complete() override { return page_.ends && sent_ >= page_.body.size() && sent_ < page_.stall_at; }
  int status() override { return page_.status; }
  size_t announced() override { return page_.announced_as != SIZE_MAX ? page_.announced_as : page_.announce ? page_.body.size() : 0; }
  Page page_;
  int &open_;
  size_t sent_{0};
};
struct Net : Web {
  std::map<std::string, Page> pages;
  std::vector<std::string> asked;
  int open{0};
  std::unique_ptr<Reply> get(const std::string &url) override {
    asked.push_back(url);
    const auto found = pages.find(url);
    if (found == pages.end() || !found->second.answers) return nullptr;
    return std::make_unique<Answer>(found->second, open);
  }
};
struct Clock : Pace {
  uint32_t now{4294960000u};
  uint32_t now_ms() override { return now; }
  void breathe() override {}
  void wait() override { now += 10; }
};
// A pretend SHA-256: enough to tell one image from another.
struct Sum : Hasher {
  uint8_t state[32]{};
  size_t n{0};
  bool start() override { std::memset(state, 0, sizeof(state)); n = 0; return true; }
  bool add(const uint8_t *data, size_t length) override {
    for (size_t i = 0; i < length; i++, n++) state[n % 32] = static_cast<uint8_t>(state[n % 32] * 31 + data[i] + n);
    return true;
  }
  bool finish(uint8_t *digest32) override { std::memcpy(digest32, state, 32); return true; }
};
static std::string digest_of(const std::string &image) {
  Sum sum;
  sum.start();
  sum.add(reinterpret_cast<const uint8_t *>(image.data()), image.size());
  static const char *hex = "0123456789abcdef";
  std::string out;
  for (const uint8_t b : sum.state) { out.push_back(hex[b >> 4]); out.push_back(hex[b & 15]); }
  return out;
}
struct Flash : Slot {
  std::string written;
  bool begun{false}, committed{false}, aborted{false}, commits{true};
  bool begin(size_t) override { begun = true; return true; }
  bool write(const uint8_t *data, size_t length) override { written.append(reinterpret_cast<const char *>(data), length); return true; }
  bool commit() override { committed = commits; return commits; }
  void abort() override { aborted = true; }
};
// "Signed" here: the signature is the first 64 bytes of the message, each xored with the key's first byte.
struct Pretend : Verifier {
  int asked{0};
  bool verify(const uint8_t *key, const uint8_t *message, size_t length, const uint8_t *signature) override {
    asked++;
    if (length < SIGNATURE_SIZE) return false;
    for (size_t i = 0; i < SIGNATURE_SIZE; i++)
      if (signature[i] != static_cast<uint8_t>(message[i] ^ key[0])) return false;
    return true;
  }
};
static std::string b64(std::string_view raw) {
  static const char *alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  for (size_t i = 0; i < raw.size(); i += 3) {
    const size_t n = raw.size() - i < 3 ? raw.size() - i : 3;
    uint32_t group = 0;
    for (size_t j = 0; j < 3; j++) group = group << 8 | (j < n ? static_cast<uint8_t>(raw[i + j]) : 0);
    for (size_t j = 0; j < 4; j++) out.push_back(j <= n ? alphabet[group >> (18 - 6 * j) & 63] : '=');
  }
  return out;
}
static std::string image_of(size_t size) {
  std::string image(size, 0);
  for (size_t i = 0; i < size; i++) image[i] = static_cast<char>(i * 7 + i / 251);
  return image;
}

static const std::string MD5 = "0123456789abcdef0123456789abcdef";
static const std::string IMAGE = image_of(5000);
static const uint8_t KEY[KEY_SIZE] = {0x04, 1, 2, 3}, SPARE[KEY_SIZE] = {0x07, 9}, STRANGER[KEY_SIZE] = {0x05, 1, 2, 3};
static const char *const SOURCE = "https://updates.example/hatch/manifest.json";
static const char *const FILE_URL = "https://updates.example/hatch/hatch-rest.ota.bin";

// A manifest as scripts/sign_manifest.py writes it. `beside`: what the fields next to the statement say.
struct Made {
  std::string version{"2026.12.14"}, channel{"stable"}, path{"hatch-rest.ota.bin"};
  std::string beside_version{"2026.12.14"}, summary{"Quieter fades"}, release_url{"https://updates.example/notes"};
  uint8_t signer{0x04};
  bool with_proof{true};
  std::string text() const {
    const std::string statement = "hatch-update 1\nversion=" + version + "\npath=" + path + "\nmd5=" + MD5 + "\nsha256=" + digest_of(IMAGE) +
                                  "\nsize=" + std::to_string(IMAGE.size()) + "\nchannel=" + channel + "\n";
    std::string signature(statement.substr(0, SIGNATURE_SIZE));
    for (auto &c : signature) c = static_cast<char>(c ^ signer);
    std::string out = R"({"name":"Hatch","version":")" + beside_version + R"(","builds":[{"chipFamily":"ESP32","ota":{"path":")" + path +
                      R"(","md5":")" + MD5 + R"(","summary":")" + summary + R"(","release_url":")" + release_url + R"("}}])";
    if (with_proof) out += R"(,"signed":")" + b64(statement) + R"(","signature":")" + b64(signature) + "\"";
    return out + "}";
  }
};

int main() {
  constexpr uint32_t TIMEOUT = 5000;
  const uint8_t *const keys[] = {KEY, SPARE};
  Pretend verifier;
  const Trust publisher{keys, 2, &verifier, "ESP32"};
  const Trust nobody{nullptr, 0, nullptr, "ESP32"};
  const char *const RUNNING = "2026.12.10";
  Clock clock;
  const auto net_with = [](const std::string &manifest) {
    Net net;
    net.pages[SOURCE].body = manifest;
    net.pages[FILE_URL].body = IMAGE;
    return net;
  };
  const auto looked = [&](Net &net, const char *channel = "stable") { return look(net, clock, TIMEOUT, SOURCE, channel, publisher); };

  {  // ---- a look: bytes in, state out ----
    {  // The publisher's manifest, its length announced: offered.
      Net net = net_with(Made().text());
      const Offer offer = looked(net);
      assert(offer.result == Looked::FOUND && offer.is_signed && offer.version == "2026.12.14" && offer.image_url == FILE_URL && offer.md5 == MD5);
      assert(offer.summary == "Quieter fades" && offer.release_url == "https://updates.example/notes" && offer.title == "Hatch");
      assert(net.asked.size() == 1 && net.open == 0);          // one request for one look, and the connection is let go
      const Shown s = shown(offer, RUNNING);
      assert(s.known && s.available && s.latest == "2026.12.14" && !*s.refused);
    }
    {  // THE SAME FROM A SERVER THAT SENDS IT IN PIECES and announces no length.
      Net net = net_with(Made().text());
      net.pages[SOURCE].announce = false;
      net.pages[SOURCE].piece = 17;
      const Offer offer = looked(net);
      assert(offer.result == Looked::FOUND && offer.version == "2026.12.14");
      assert(shown(offer, RUNNING).available);
    }
    {  // Signed with the spare key.
      Made made; made.signer = 0x07;
      Net net = net_with(made.text());
      assert(looked(net).result == Looked::FOUND);
    }
    // No answer, an error page, a reply that is cut off, stalls, breaks, is too long, or is not a manifest: nothing is
    // known ("couldn't check"), nothing is offered, and nothing is said about signatures.
    const auto could_not = [&](Net &net) {
      const Offer offer = looked(net);
      const Shown s = shown(offer, RUNNING);
      return offer.result == Looked::COULD_NOT && offer.version.empty() && !s.known && !s.available && !*s.refused && net.open == 0;
    };
    {
      Net none; assert(could_not(none));                                                         // no connection
      Net refused = net_with(Made().text()); refused.pages[SOURCE].answers = false; assert(could_not(refused));
      Net missing = net_with(Made().text()); missing.pages[SOURCE].status = 404; assert(could_not(missing));
      Net error = net_with(Made().text()); error.pages[SOURCE].status = 500; assert(could_not(error));
      Net truncated = net_with(Made().text()); truncated.pages[SOURCE].body.resize(200); truncated.pages[SOURCE].announced_as = Made().text().size(); assert(could_not(truncated));
      Net cut = net_with(Made().text().substr(0, 200)); cut.pages[SOURCE].announce = false; assert(could_not(cut));   // in pieces, ends early: not JSON
      Net stalled = net_with(Made().text()); stalled.pages[SOURCE].announce = false; stalled.pages[SOURCE].stall_at = 150;
      const uint32_t began = clock.now;
      assert(could_not(stalled) && clock.now - began >= TIMEOUT && clock.now - began < TIMEOUT + 100);
      Net broken = net_with(Made().text()); broken.pages[SOURCE].fail_at = 100; assert(could_not(broken));
      Net empty = net_with(""); assert(could_not(empty));
      Net html = net_with("<html><body>Sign in to the hotel Wi-Fi</body></html>"); assert(could_not(html));
    }
    {  // OVERSIZE, announced or not: refused without being read past the limit.
      Made big; big.summary = std::string(MAX_MANIFEST, 'x');
      Net announced = net_with(big.text()); assert(could_not(announced));
      Net pieces = net_with(big.text()); pieces.pages[SOURCE].announce = false; pieces.pages[SOURCE].piece = 4096; assert(could_not(pieces));
      Net endless = net_with(std::string(1 << 20, ' ')); endless.pages[SOURCE].announce = false; endless.pages[SOURCE].ends = false; assert(could_not(endless));
    }
    {  // Only a secure address is asked at all.
      Net net = net_with(Made().text());
      net.pages["http://updates.example/hatch/manifest.json"].body = Made().text();
      const Offer offer = look(net, clock, TIMEOUT, "http://updates.example/hatch/manifest.json", "stable", publisher);
      assert(offer.result == Looked::COULD_NOT && net.asked.empty());
      assert(look(net, clock, TIMEOUT, "", "stable", publisher).result == Looked::COULD_NOT && net.asked.empty());
    }
    // A MANIFEST THAT IS NOT THE PUBLISHER'S IS NEVER SHOWN AS AN UPDATE: nothing offered, with the reason.
    const auto refused = [&](const std::string &manifest, const char *why, const char *channel = "stable") {
      Net net = net_with(manifest);
      const Offer offer = looked(net, channel);
      const Shown s = shown(offer, RUNNING);
      return offer.result == Looked::REFUSED && offer.version.empty() && offer.image_url.empty() && offer.summary.empty() &&
             offer.release_url.empty() && s.known && !s.available && s.latest == RUNNING && std::string(s.refused) == why;
    };
    {
      Made unsigned_; unsigned_.with_proof = false; unsigned_.beside_version = "2099.1.1";
      assert(refused(unsigned_.text(), NOT_SIGNED_TEXT));                                        // no statement at all
      Made stranger; stranger.signer = 0x05; stranger.version = stranger.beside_version = "2099.1.1";
      assert(refused(stranger.text(), NOT_SIGNED_TEXT));                                         // someone else's signature
      std::string tampered = Made().text();                                                      // the statement changed after signing
      const size_t at = tampered.find("\"signed\":\"") + 10 + 24;
      tampered[at] = tampered[at] == 'A' ? 'B' : 'A';
      assert(refused(tampered, NOT_SIGNED_TEXT));
      assert(refused(R"({"signed":"QUJD","signature":"REVG"})", NOT_SIGNED_TEXT));
      assert(refused("{}", NOT_SIGNED_TEXT));
    }
    {  // The fields beside the statement decide nothing: the version offered is the signed one.
      Made lying; lying.beside_version = "2099.1.1";
      Net net = net_with(lying.text());
      const Offer offer = looked(net);
      assert(offer.result == Looked::FOUND && offer.version == "2026.12.14" && shown(offer, RUNNING).latest == "2026.12.14");
    }
    {  // What is shown beside it is cut short, and a release address that is not https:// is left out.
      Made loud; loud.summary = std::string(600, 's'); loud.release_url = "http://updates.example/notes";
      Net net = net_with(loud.text());
      const Offer offer = looked(net);
      assert(offer.result == Looked::FOUND && offer.summary.size() == MAX_SUMMARY && offer.release_url.empty());
      Made script; script.release_url = "javascript:alert(1)";
      Net other = net_with(script.text());
      assert(looked(other).release_url.empty());
    }
    {  // THE WRONG CHANNEL: the early build where the stable one belongs, and the other way round.
      Made early; early.channel = "early";
      assert(refused(early.text(), OTHER_CHANNEL_TEXT, "stable"));
      assert(refused(Made().text(), OTHER_CHANNEL_TEXT, "early"));
      Made none; none.channel = "nightly";
      assert(refused(none.text(), OTHER_CHANNEL_TEXT, "stable") && refused(none.text(), OTHER_CHANNEL_TEXT, ""));
      // An address set by hand may serve either.
      Net net = net_with(early.text());
      assert(looked(net, "").result == Looked::FOUND);
      Net stable = net_with(early.text());
      assert(looked(stable, "early").result == Looked::FOUND);
    }
    {  // A signed statement whose file is not at a secure address.
      Made plain; plain.path = "http://updates.example/hatch/hatch-rest.ota.bin";
      assert(refused(plain.text(), NOT_SIGNED_TEXT));
    }
    {  // The same version as the one running: nothing to install. An older one: offered, as a way back.
      Net net = net_with(Made().text());
      const Offer offer = looked(net);
      const Shown same = shown(offer, "2026.12.14");
      assert(same.known && !same.available && same.latest == "2026.12.14" && !*same.refused);
      const Shown older = shown(offer, "2026.12.20");
      assert(older.known && older.available && older.latest == "2026.12.14" && is_older(older.latest, "2026.12.20"));
    }
    {  // A build without a key takes ESPHome's manifest as it is.
      Made plain; plain.with_proof = false;
      Net net = net_with(plain.text());
      const Offer offer = look(net, clock, TIMEOUT, SOURCE, "stable", nobody);
      assert(offer.result == Looked::FOUND && !offer.is_signed && offer.version == "2026.12.14" && offer.image_url == FILE_URL && offer.md5 == MD5);
      Net other = net_with(R"({"name":"Hatch","version":"2026.12.14","builds":[{"chipFamily":"ESP8266","ota":{"path":"a.bin","md5":"m"}}]})");
      assert(look(other, clock, TIMEOUT, SOURCE, "stable", nobody).result == Looked::COULD_NOT);
      // A build with keys and no way to check them offers nothing.
      const Trust blind{keys, 2, nullptr, "ESP32"};
      Net third = net_with(Made().text());
      assert(look(third, clock, TIMEOUT, SOURCE, "stable", blind).result == Looked::COULD_NOT);
    }
    std::printf("look: ok\n");
  }

  {  // ---- an install ----
    const auto run = [&](Net &net, Flash &flash, const char *wanted = "2026.12.14", const char *running = "2026.12.10", bool proven = true,
                         bool allow_older = false, const char *channel = "stable", const Trust *trust = nullptr) {
      Sum sum;
      return install(net, clock, sum, flash, TIMEOUT, SOURCE, channel, trust != nullptr ? *trust : publisher, wanted, running, proven, allow_older);
    };
    const auto untouched = [](const Flash &flash) { return !flash.begun && !flash.committed && flash.written.empty(); };
    {  // The signed image, whole: the slot is made the one to start. Two requests: the manifest, the image.
      Net net = net_with(Made().text()); Flash flash;
      const Outcome out = run(net, flash);
      assert(out.result == Installed::DONE && flash.committed && flash.written == IMAGE && net.asked.size() == 2 && net.asked[1] == FILE_URL && net.open == 0);
    }
    {  // The image from a server that sends it in pieces.
      Net net = net_with(Made().text()); net.pages[FILE_URL].announce = false; net.pages[FILE_URL].piece = 333; Flash flash;
      assert(run(net, flash).result == Installed::DONE && flash.committed && flash.written == IMAGE);
    }
    // REFUSED BEFORE ANYTHING IS WRITTEN:
    {  // the manifest cannot be fetched now;
      Net net = net_with(Made().text()); net.pages[SOURCE].status = 503; Flash flash;
      const Outcome out = run(net, flash);
      assert(out.result == Installed::REFUSED && std::string(out.why) == NOT_FETCHED_TEXT && out.offer.result == Looked::COULD_NOT && untouched(flash));
      // Asked for a few times first, and the reason says where it failed.
      assert(net.asked.size() == MANIFEST_TRIES && outcome_text(out) == "The update could not be fetched: manifest: HTTP 503");
      Net silent = net_with(Made().text()); silent.pages[SOURCE].answers = false; Flash flash2;
      assert(outcome_text(run(silent, flash2)) == "The update could not be fetched: manifest: no answer");
      // There a moment later (just after a release): the install goes on.
      struct Late : Net {
        int misses{1};
        std::unique_ptr<Reply> get(const std::string &url) override {
          if (url == SOURCE && misses-- > 0) { asked.push_back(url); return nullptr; }
          return Net::get(url);
        }
      } late;
      late.pages = net_with(Made().text()).pages;
      Flash flash3;
      assert(run(late, flash3).result == Installed::DONE && flash3.committed);
    }
    {  // it is not the publisher's any more (the file was replaced after the look that offered it);
      Made stranger; stranger.signer = 0x05;
      Net net = net_with(stranger.text()); Flash flash;
      const Outcome out = run(net, flash);
      assert(out.result == Installed::REFUSED && std::string(out.why) == NOT_SIGNED_TEXT && untouched(flash) && net.asked.size() == 1);
    }
    {  // it is for the other channel;
      Made early; early.channel = "early";
      Net net = net_with(early.text()); Flash flash;
      const Outcome out = run(net, flash);
      assert(out.result == Installed::REFUSED && std::string(out.why) == OTHER_CHANNEL_TEXT && untouched(flash));
    }
    {  // it names another version than the one that was shown to whoever asked;
      Made newer; newer.version = "2026.12.16";
      Net net = net_with(newer.text()); Flash flash;
      const Outcome out = run(net, flash);
      assert(out.result == Installed::REFUSED && std::string(out.why) == CHANGED_TEXT && untouched(flash) && out.offer.version == "2026.12.16");
    }
    {  // THE RUNNING FIRMWARE IS STILL ON TRIAL;
      Net net = net_with(Made().text()); Flash flash;
      const Outcome out = run(net, flash, "2026.12.14", "2026.12.10", false);
      assert(out.result == Installed::REFUSED && std::string(out.why) == ON_TRIAL_TEXT && untouched(flash) && net.asked.size() == 1);
      Net again = net_with(Made().text()); Flash flash2;
      assert(run(again, flash2, "2026.12.14", "2026.12.20", false, true).result == Installed::REFUSED && untouched(flash2));
    }
    {  // AN OLDER VERSION, unless a person chose it;
      Net net = net_with(Made().text()); Flash flash;
      const Outcome out = run(net, flash, "2026.12.14", "2026.12.20");
      assert(out.result == Installed::REFUSED && std::string(out.why) == OLDER_TEXT && untouched(flash) && net.asked.size() == 1);
      Net back = net_with(Made().text()); Flash flash2;
      assert(run(back, flash2, "2026.12.14", "2026.12.20", true, true).result == Installed::DONE && flash2.committed);
    }
    {  // THE SAME VERSION: nothing to do, whoever asks and however.
      Net net = net_with(Made().text()); Flash flash;
      const Outcome out = run(net, flash, "2026.12.14", "2026.12.14", true, true);
      assert(out.result == Installed::NOTHING && untouched(flash) && net.asked.size() == 1);
    }
    // REFUSED WITH THE SLOT LEFT AS IT WAS (never made the one to start):
    {  // the image is not there;
      Net net = net_with(Made().text()); net.pages[FILE_URL].status = 404; Flash flash;
      const Outcome out = run(net, flash);
      assert(out.result == Installed::REFUSED && std::string(out.why) == NOT_FETCHED_TEXT && untouched(flash));
      assert(outcome_text(out) == "The update could not be fetched: HTTP 404" && out.tries == FetchTries::FRUITLESS_MAX);
      Net gone = net_with(Made().text()); gone.pages.erase(FILE_URL); Flash flash2;
      assert(run(gone, flash2).result == Installed::REFUSED && untouched(flash2));
    }
    {  // it is another image than the signed one (the manifest is the publisher's: the reason is the download's, not
       // the signature's);
      Net net = net_with(Made().text()); net.pages[FILE_URL].body[1234] ^= 1; Flash flash;
      const Outcome out = run(net, flash);
      assert(out.result == Installed::REFUSED && std::string(out.why) == MISMATCH_TEXT && !flash.committed && flash.aborted);
      assert(std::string(MISMATCH_TEXT) == "The download did not match; try again later" && std::string(MISMATCH_TEXT) != NOT_SIGNED_TEXT);
      assert(outcome_text(out) == "The download did not match; try again later: not the signed image (SHA-256)" && out.tries == 1);
      // The image of the release before, still at the address for a while after a release: another size.
      Net stale = net_with(Made().text()); stale.pages[FILE_URL].body = std::string(IMAGE.size() - 4096, 'o'); Flash flash2;
      const Outcome old = run(stale, flash2);
      assert(old.result == Installed::REFUSED && std::string(old.why) == MISMATCH_TEXT && !flash2.committed);
    }
    {  // it is longer, or shorter, or stops on the way;
      Net longer = net_with(Made().text()); longer.pages[FILE_URL].body += "x"; Flash flash;
      const Outcome more = run(longer, flash);
      assert(more.result == Installed::REFUSED && std::string(more.why) == MISMATCH_TEXT && !flash.committed);
      Net pieces = net_with(Made().text()); pieces.pages[FILE_URL].body += "x"; pieces.pages[FILE_URL].announce = false; Flash flash2;
      const Outcome extra = run(pieces, flash2);
      assert(extra.result == Installed::REFUSED && std::string(extra.why) == MISMATCH_TEXT && !flash2.committed && flash2.aborted);
      Net cut = net_with(Made().text()); cut.pages[FILE_URL].stall_at = 3000; Flash flash3;
      const Outcome out = run(cut, flash3);
      assert(out.result == Installed::REFUSED && std::string(out.why) == NOT_FETCHED_TEXT && !flash3.committed && flash3.aborted);
      // This server does not do ranges: each try reads past the 3000 bytes in the slot, and stops there again.
      assert(flash3.written == IMAGE.substr(0, 3000) && out.failure.what == Failed::STALLED && out.failure.at == 3000);
      assert(outcome_text(out) == "The update could not be fetched: stopped at 2 of 4 KB, 30 s quiet");
    }
    {  // the slot cannot be made the one to start.
      Net net = net_with(Made().text()); Flash flash; flash.commits = false;
      const Outcome out = run(net, flash);
      assert(out.result == Installed::REFUSED && !flash.committed && flash.aborted);
    }
    {  // A build without a key: the rules are the same, and the install is handed on with the file it names.
      Made plain; plain.with_proof = false;
      Net net = net_with(plain.text()); Flash flash;
      const Outcome out = run(net, flash, "2026.12.14", "2026.12.10", true, false, "stable", &nobody);
      assert(out.result == Installed::UNCHECKED && out.offer.image_url == FILE_URL && out.offer.md5 == MD5 && untouched(flash) && net.asked.size() == 1);
      Net trial = net_with(plain.text()); Flash flash2;
      assert(run(trial, flash2, "2026.12.14", "2026.12.10", false, false, "stable", &nobody).result == Installed::REFUSED);
      Net older = net_with(plain.text()); Flash flash3;
      assert(run(older, flash3, "2026.12.14", "2026.12.20", true, false, "stable", &nobody).result == Installed::REFUSED);
    }
    std::printf("install: ok\n");
  }
  std::printf("updater ok\n");
  return 0;
}
