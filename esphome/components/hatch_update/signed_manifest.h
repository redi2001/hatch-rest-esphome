#pragma once
// Whether an update may be installed: is it what this firmware's publisher signed? Nothing of the Hatch is touched
// here (tested on a host: tests/host/hatch_update).
//
// The manifest a Hatch fetches is ESPHome's (name, version, builds[].ota.path / md5), which also names what a Hatch
// without this check installs. Two more fields carry the proof, in the same file, so that the proof and what it is
// about always arrive together (two files on a web server are not replaced at one moment):
//
//   "signed":    base64 of a short text, the statement (see parse_statement):
//                    hatch-update 1
//                    version=2026.12.14
//                    path=hatch-rest.ota.bin
//                    md5=<32 hex>
//                    sha256=<64 hex>
//                    size=<bytes>
//                    channel=stable
//   "signature": base64 of 64 bytes, r then s: ECDSA on P-256 over the SHA-256 of exactly those statement bytes.
//
// The statement is believed, never the fields beside it: what a Hatch offers and installs is what the statement
// names (updater.h), and the image written is checked against the statement's size and SHA-256 before the Hatch is
// told to start from it. Where the manifest is hosted proves
// nothing; a copy of it anywhere else is as good (scripts/sign_manifest.py writes and checks these).
//
// A firmware holds up to MAX_KEYS public keys (the one in use and a spare whose private half is kept offline): a
// statement signed with either is the publisher's. The statement's channel is the one a Hatch reading the built-in
// address reads (channel_ok): the early manifest copied over the stable one is not an update for everyone.
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace esphome::hatch_update {

constexpr size_t KEY_SIZE = 65;          // an uncompressed P-256 point: 04, x, y
constexpr size_t SIGNATURE_SIZE = 64;    // r, s
constexpr size_t MAX_KEYS = 2;           // the key in use and a spare
constexpr size_t MAX_MANIFEST = 8192;    // the whole file a Hatch will read
constexpr size_t MAX_STATEMENT = 1024;   // the statement, decoded
constexpr uint32_t MAX_IMAGE = 3u * 1024u * 1024u;   // a firmware slot of these units

// Standard base64 with its padding, nothing else in it; at most `max` bytes come out.
inline bool base64_decode(std::string_view in, std::vector<uint8_t> &out, size_t max) {
  out.clear();
  if (in.empty() || in.size() % 4 != 0 || in.size() / 4 * 3 > max + 2) return false;
  const auto value = [](char c) -> int {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
  };
  size_t pad = 0;
  if (in[in.size() - 1] == '=') pad = in[in.size() - 2] == '=' ? 2 : 1;
  out.reserve(in.size() / 4 * 3);
  for (size_t i = 0; i < in.size(); i += 4) {
    const bool last = i + 4 == in.size();
    uint32_t group = 0;
    for (size_t j = 0; j < 4; j++) {
      const bool padding = last && j >= 4 - pad;
      const int v = padding ? 0 : value(in[i + j]);
      if (v < 0) { out.clear(); return false; }
      group = group << 6 | static_cast<uint32_t>(v);
    }
    const size_t bytes = last ? 3 - pad : 3;
    // The bits a padded group leaves over are zero in what an encoder writes: one text for one statement.
    if (last && pad != 0 && (group & (pad == 1 ? 0xFFu : 0xFFFFu)) != 0) { out.clear(); return false; }
    for (size_t j = 0; j < bytes; j++) out.push_back(static_cast<uint8_t>(group >> (16 - 8 * j)));
  }
  if (out.size() > max) { out.clear(); return false; }
  return true;
}

constexpr bool is_hex(std::string_view text, size_t length) {
  if (text.size() != length) return false;
  for (char c : text)
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  return true;
}

// What the publisher signed.
struct Statement {
  std::string version, path, md5, sha256, channel;
  uint32_t size{0};
};

// The statement's text: the first line names the format, then one "key=value" line for each of the six keys, each
// once, every line ended by a line feed. Anything else (another key, a blank line, a carriage return) is refused:
// there is one way to write a statement, so there is nothing to read two ways.
inline bool parse_statement(std::string_view text, Statement &out) {
  out = Statement{};
  constexpr std::string_view head = "hatch-update 1\n";
  if (text.size() > MAX_STATEMENT || text.substr(0, head.size()) != head) return false;
  text.remove_prefix(head.size());
  unsigned seen = 0;
  bool size_ok = false;
  while (!text.empty()) {
    const size_t end = text.find('\n');
    if (end == std::string_view::npos) return false;
    const std::string_view line = text.substr(0, end);
    text.remove_prefix(end + 1);
    const size_t eq = line.find('=');
    if (eq == std::string_view::npos || eq == 0) return false;
    const std::string_view key = line.substr(0, eq), value = line.substr(eq + 1);
    if (value.empty()) return false;
    for (char c : value)
      if (static_cast<unsigned char>(c) < 0x21 || static_cast<unsigned char>(c) > 0x7e) return false;
    unsigned bit = 0;
    if (key == "version") { bit = 1; out.version = value; }
    else if (key == "path") { bit = 2; out.path = value; }
    else if (key == "md5") { bit = 4; out.md5 = value; }
    else if (key == "sha256") { bit = 8; out.sha256 = value; }
    else if (key == "channel") { bit = 16; out.channel = value; }
    else if (key == "size") {
      bit = 32;
      uint64_t n = 0;
      if (value.size() > 8 || value[0] == '0') return false;
      for (char c : value) {
        if (c < '0' || c > '9') return false;
        n = n * 10 + static_cast<uint64_t>(c - '0');
      }
      out.size = static_cast<uint32_t>(n);
      size_ok = n > 0 && n <= MAX_IMAGE;
    } else return false;
    if (seen & bit) return false;
    seen |= bit;
  }
  return seen == 63 && size_ok && is_hex(out.md5, 32) && is_hex(out.sha256, 64);
}

// The one cryptographic step, apart so that everything around it is tested without it (ecdsa_p256.h is the real one).
struct Verifier {
  virtual ~Verifier() = default;
  // True when `signature` (r, s) is `key`'s (an uncompressed P-256 point) over the SHA-256 of `message`.
  virtual bool verify(const uint8_t *key, const uint8_t *message, size_t length, const uint8_t *signature) = 0;
};

enum class Proof : uint8_t {
  SIGNED,      // the statement is the publisher's
  MISSING,     // the manifest carries no statement or no signature
  MALFORMED,   // they are there and cannot be read
  NOT_OURS,    // the signature is not this key's over this statement
};

// `statement_b64`, `signature_b64`: the manifest's two fields ("" where it has none). `keys`: the firmware's public
// keys, `count` of them; a statement signed with any one of them is the publisher's. `out` is filled only for SIGNED.
inline Proof check_statement(std::string_view statement_b64, std::string_view signature_b64, const uint8_t *const *keys,
                             size_t count, Verifier &verifier, Statement &out) {
  out = Statement{};
  if (statement_b64.empty() || signature_b64.empty()) return Proof::MISSING;
  std::vector<uint8_t> text, signature;
  if (!base64_decode(statement_b64, text, MAX_STATEMENT) || text.empty()) return Proof::MALFORMED;
  if (!base64_decode(signature_b64, signature, SIGNATURE_SIZE) || signature.size() != SIGNATURE_SIZE) return Proof::MALFORMED;
  // The signature first: nothing of a statement is read before it is known whose it is.
  bool ours = false;
  for (size_t i = 0; i < count && i < MAX_KEYS && !ours; i++)
    ours = keys[i] != nullptr && verifier.verify(keys[i], text.data(), text.size(), signature.data());
  if (!ours) return Proof::NOT_OURS;
  Statement parsed;
  if (!parse_statement({reinterpret_cast<const char *>(text.data()), text.size()}, parsed)) return Proof::MALFORMED;
  out = parsed;
  return Proof::SIGNED;
}
// The same with one key.
inline Proof check_statement(std::string_view statement_b64, std::string_view signature_b64, const uint8_t *key,
                             Verifier &verifier, Statement &out) {
  return check_statement(statement_b64, signature_b64, &key, 1, verifier, out);
}

// Whether a statement signed for `signed_channel` is an update for a Hatch reading `reading`: "stable" or "early"
// for the firmware's two built-in addresses, "" for an address someone set by hand (which may serve either).
constexpr bool channel_ok(std::string_view signed_channel, std::string_view reading) {
  if (signed_channel != "stable" && signed_channel != "early") return false;
  return reading.empty() || signed_channel == reading;
}

// ---- the manifest file ----
// The manifest is read by a reader of its own that takes JSON one way only: a file in which any object names a key
// twice is refused (readers differ on which of the two they believe), as is anything that is not one JSON object,
// nests deeper than MAX_DEPTH, or goes on after it ends. It takes the two fields of the proof and, beside them, what
// ESPHome's manifest says: nothing of that is signed (see updater.h for what each is used for).
constexpr int MAX_DEPTH = 8;
constexpr size_t MAX_BUILDS = 4;         // the builds of a manifest that are looked at
// One entry of the manifest's "builds".
struct Build {
  std::string chip, path, md5, summary, release_url;
};
struct Manifest {
  std::string statement_b64, signature_b64;   // "signed", "signature": "" where there is none, or it is not a text
  std::string name, version;
  std::vector<Build> builds;
};
namespace json_detail {
// Which part of the manifest an object or an array is.
enum class In : uint8_t { OTHER, ROOT, BUILDS, BUILD, OTA };
struct Reader {
  std::string_view in;
  Manifest *out{nullptr};
  Build *build{nullptr};
  size_t at{0};
  bool more() const { return at < in.size(); }
  void space() { while (more() && (in[at] == ' ' || in[at] == '\t' || in[at] == '\n' || in[at] == '\r')) at++; }
  bool take(char c) { if (more() && in[at] == c) { at++; return true; } return false; }
  bool word(std::string_view w) { if (in.substr(at, w.size()) != w) return false; at += w.size(); return true; }
  // A string, decoded. What is not plain ASCII comes out as '?': nothing looked for here has any.
  bool string(std::string &out) {
    out.clear();
    if (!take('"')) return false;
    while (more()) {
      const char c = in[at++];
      if (c == '"') return true;
      if (static_cast<unsigned char>(c) < 0x20) return false;
      if (c != '\\') { out.push_back(static_cast<unsigned char>(c) < 0x80 ? c : '?'); continue; }
      if (!more()) return false;
      const char e = in[at++];
      switch (e) {
        case '"': case '\\': case '/': out.push_back(e); break;
        case 'b': case 'f': case 'n': case 'r': case 't': out.push_back('?'); break;
        case 'u': {
          if (in.size() - at < 4) return false;
          unsigned code = 0;
          for (int i = 0; i < 4; i++) {
            const char h = in[at++];
            const int v = h >= '0' && h <= '9' ? h - '0' : h >= 'a' && h <= 'f' ? h - 'a' + 10 : h >= 'A' && h <= 'F' ? h - 'A' + 10 : -1;
            if (v < 0) return false;
            code = code << 4 | static_cast<unsigned>(v);
          }
          out.push_back(code >= 0x20 && code < 0x7f ? static_cast<char>(code) : '?');
          break;
        }
        default: return false;
      }
    }
    return false;
  }
  bool number() {
    const size_t start = at;
    take('-');
    if (take('0')) {
    } else {
      if (!more() || in[at] < '1' || in[at] > '9') return false;
      while (more() && in[at] >= '0' && in[at] <= '9') at++;
    }
    if (take('.')) {
      if (!more() || in[at] < '0' || in[at] > '9') return false;
      while (more() && in[at] >= '0' && in[at] <= '9') at++;
    }
    if (more() && (in[at] == 'e' || in[at] == 'E')) {
      at++;
      if (more() && (in[at] == '+' || in[at] == '-')) at++;
      if (!more() || in[at] < '0' || in[at] > '9') return false;
      while (more() && in[at] >= '0' && in[at] <= '9') at++;
    }
    return at > start;
  }
  // Any value. `text`: where a string's text goes (nullptr: nowhere). `part`: what an object or an array here is.
  bool value(int depth, std::string *text, In part) {
    space();
    if (!more()) return false;
    const char c = in[at];
    if (c == '"') {
      std::string scratch;
      return string(text != nullptr ? *text : scratch);
    }
    if (c == '{') return object(depth + 1, part);
    if (c == '[') {
      if (depth + 1 > MAX_DEPTH) return false;
      at++;
      space();
      if (take(']')) return true;
      while (true) {
        if (!value(depth + 1, nullptr, part == In::BUILDS ? In::BUILD : In::OTHER)) return false;
        space();
        if (take(']')) return true;
        if (!take(',')) return false;
      }
    }
    if (c == 't') return word("true");
    if (c == 'f') return word("false");
    if (c == 'n') return word("null");
    return number();
  }
  bool object(int depth, In part) {
    if (depth > MAX_DEPTH) return false;
    space();
    if (!take('{')) return false;
    // (An object where the list of builds belongs is not a build.)
    if (part == In::BUILDS) part = In::OTHER;
    Build scratch;
    if (part == In::BUILD) {
      build = &scratch;
      if (out != nullptr && out->builds.size() < MAX_BUILDS) {
        out->builds.emplace_back();
        build = &out->builds.back();
      }
    }
    Build *const mine = build;
    std::vector<std::string> keys;
    space();
    if (take('}')) return true;
    while (true) {
      space();
      std::string key;
      if (!string(key)) return false;
      for (const auto &had : keys)
        if (had == key) return false;
      space();
      if (!take(':')) return false;
      std::string *into = nullptr;
      In child = In::OTHER;
      if (part == In::ROOT && out != nullptr) {
        if (key == "signed") into = &out->statement_b64;
        else if (key == "signature") into = &out->signature_b64;
        else if (key == "name") into = &out->name;
        else if (key == "version") into = &out->version;
        else if (key == "builds") child = In::BUILDS;
      } else if (part == In::BUILD) {
        if (key == "chipFamily") into = &mine->chip;
        else if (key == "ota") child = In::OTA;
      } else if (part == In::OTA) {
        if (key == "path") into = &mine->path;
        else if (key == "md5") into = &mine->md5;
        else if (key == "summary") into = &mine->summary;
        else if (key == "release_url") into = &mine->release_url;
      }
      build = mine;
      if (!value(depth, into, child)) return false;
      keys.push_back(std::move(key));
      space();
      if (take('}')) return true;
      if (!take(',')) return false;
    }
  }
};
}  // namespace json_detail

// The whole manifest. False when the file is not a manifest this reads at all: then nothing in it is looked at.
inline bool read_manifest(std::string_view manifest, Manifest &out) {
  out = Manifest{};
  if (manifest.empty() || manifest.size() > MAX_MANIFEST) return false;
  json_detail::Reader reader{manifest, &out};
  if (!reader.object(1, json_detail::In::ROOT)) { out = Manifest{}; return false; }
  reader.space();
  if (reader.more()) { out = Manifest{}; return false; }
  return true;
}
// Only the manifest's "signed" and "signature" ("" where it has none, or where one is not a text).
inline bool manifest_fields(std::string_view manifest, std::string &statement_b64, std::string &signature_b64) {
  Manifest all;
  const bool ok = read_manifest(manifest, all);
  statement_b64 = all.statement_b64;
  signature_b64 = all.signature_b64;
  return ok;
}

// Where a manifest's "path" is fetched from, as ESPHome's update platform works it out: an address of its own, one
// from the manifest's server's root, or one beside the manifest.
inline std::string resolve(std::string_view source, std::string_view path) {
  if (path.empty() || path.find("http") != std::string_view::npos) return std::string(path);
  size_t prefix = 0;
  if (path[0] == '/') {
    const size_t host_end = source.size() > 8 ? source.find('/', 8) : std::string_view::npos;
    prefix = host_end != std::string_view::npos ? host_end : source.size();
  } else {
    const size_t dir_end = source.rfind('/');
    prefix = dir_end != std::string_view::npos ? dir_end + 1 : 0;
  }
  std::string url(source.substr(0, prefix));
  url.append(path);
  return url;
}

// A SHA-256 as the statement writes it against one worked out.
inline bool same_digest(std::string_view hex, const uint8_t *digest) {
  if (!is_hex(hex, 64)) return false;
  const auto nibble = [](char c) -> uint8_t { return static_cast<uint8_t>(c <= '9' ? c - '0' : c - 'a' + 10); };
  uint8_t diff = 0;
  for (size_t i = 0; i < 32; i++) diff |= static_cast<uint8_t>((nibble(hex[2 * i]) << 4 | nibble(hex[2 * i + 1])) ^ digest[i]);
  return diff == 0;
}

// What the page and the log say.
constexpr const char *NOT_SIGNED_TEXT = "This update is not signed by this firmware's publisher";
// The manifest is the publisher's, and what the server sent as its image is not that image (another size, another
// SHA-256): where the manifest and the image are two files that a server keeps for a while each, one of them can be
// the one from before a release for some minutes.
constexpr const char *MISMATCH_TEXT = "The download did not match; try again later";
constexpr const char *NOT_FETCHED_TEXT = "The update could not be fetched";
constexpr const char *UNCHECKED_TEXT = "Updates are not signature-checked";
constexpr const char *OTHER_CHANNEL_TEXT = "This update is signed for the other channel";
constexpr const char *OLDER_TEXT = "That version is older than the one running";
constexpr const char *ON_TRIAL_TEXT = "This version is still being checked";
constexpr const char *CHANGED_TEXT = "The update changed: check again";

}  // namespace esphome::hatch_update
