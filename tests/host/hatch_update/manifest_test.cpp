// The decisions around a signed update manifest (esphome/components/hatch_update/signed_manifest.h), with a pretend
// signature check: the real one is tried in verify_main.cpp. Driven by tests/test_hatch_update.py.
#include "signed_manifest.h"
#include <cassert>
#include <cstdio>
#include <cstring>

using namespace esphome::hatch_update;

// "Signed" here: the signature is the first 64 bytes of the message, each xored with the key's first byte.
struct Pretend : Verifier {
  int asked{0};
  size_t longest{0};
  bool verify(const uint8_t *key, const uint8_t *message, size_t length, const uint8_t *signature) override {
    asked++;
    if (length > longest) longest = length;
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
static std::string pretend_signature(std::string_view text, uint8_t key) {
  std::string raw(text.substr(0, SIGNATURE_SIZE));
  for (auto &c : raw) c = static_cast<char>(c ^ key);
  return b64(raw);
}
static const std::string MD5 = "0123456789abcdef0123456789abcdef";
static const std::string SHA = "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff";
static std::string statement(const std::string &version = "2026.12.14", const std::string &path = "hatch-rest.ota.bin",
                             const std::string &size = "1900000") {
  return "hatch-update 1\nversion=" + version + "\npath=" + path + "\nmd5=" + MD5 + "\nsha256=" + SHA + "\nsize=" + size +
         "\nchannel=stable\n";
}

int main() {
  const uint8_t key[KEY_SIZE] = {0x04, 1, 2, 3}, other[KEY_SIZE] = {0x05, 1, 2, 3};
  {  // base64: what an encoder writes and nothing else, and never more than asked for.
    std::vector<uint8_t> out;
    assert(base64_decode("aGF0Y2g=", out, 16) && std::string(out.begin(), out.end()) == "hatch");
    assert(base64_decode("aGF0Yw==", out, 16) && std::string(out.begin(), out.end()) == "hatc");
    assert(base64_decode("aGF0", out, 3) && out.size() == 3);
    for (const char *bad : {"", "aGF0Y2g", "aGF0Y2g= ", " aGF0Y2g=", "aGF0\nY2g=", "aGF0Y2=g", "a===", "====", "aGF0Y2h=", "aGF0Yx==", "aGF0Y2g*", "aGF0-2g="})
      assert(!base64_decode(bad, out, 64) && out.empty());
    assert(!base64_decode("aGF0Y2g=", out, 4) && out.empty());          // five bytes, four allowed
    assert(base64_decode(b64(std::string(1024, 'x')), out, 1024) && out.size() == 1024);
    assert(!base64_decode(b64(std::string(1025, 'x')), out, 1024) && out.empty());
    assert(!base64_decode(std::string(4 * 1024 * 1024, 'A'), out, 1024) && out.empty());
    std::printf("base64: ok\n");
  }
  {  // The statement: one way to write it.
    Statement s;
    assert(parse_statement(statement(), s));
    assert(s.version == "2026.12.14" && s.path == "hatch-rest.ota.bin" && s.md5 == MD5 && s.sha256 == SHA &&
           s.size == 1900000 && s.channel == "stable");
    const std::string good = statement();
    assert(!parse_statement("", s) && !parse_statement("hatch-update 1\n", s) && !parse_statement("hatch-update 2" + good.substr(14), s));
    assert(!parse_statement(good.substr(0, good.size() - 1), s));       // the last line not ended
    assert(!parse_statement(good + "\n", s));                            // a blank line
    assert(!parse_statement(good + "extra=1\n", s));                     // a key it does not know
    assert(!parse_statement(good + "version=2026.12.15\n", s));          // a key twice
    assert(!parse_statement(good.substr(0, good.find("channel")), s));   // a key missing
    std::string spaced = good;
    spaced.replace(spaced.find("version="), 8, "version= ");
    assert(!parse_statement(spaced, s));                                 // a space
    std::string crlf = good;
    crlf.replace(crlf.find("\npath"), 1, "\r\n");
    assert(!parse_statement(crlf, s));
    for (const char *size : {"0", "01900000", "3145729", "-5", "1e6", "123456789", "4294967297"}) assert(!parse_statement(statement("v", "p", size), s));
    assert(parse_statement(statement("v", "p", "3145728"), s) && s.size == MAX_IMAGE);
    std::string upper = good;
    upper[upper.find("md5=") + 14] = 'A';
    assert(!parse_statement(upper, s));                                  // digests in lower case only
    assert(!parse_statement(good + std::string(MAX_STATEMENT, 'x'), s));
    assert(s.version.empty() && s.size == 0);                            // nothing is left of a refused one
    std::printf("statement: ok\n");
  }
  {  // The proof: signature first, then the statement; every way of being wrong has its answer.
    Pretend v;
    Statement s;
    const std::string text = statement(), good_sig = pretend_signature(text, key[0]);
    assert(check_statement(b64(text), good_sig, key, v, s) == Proof::SIGNED && s.version == "2026.12.14" && v.asked == 1);
    assert(check_statement(b64(text), good_sig, other, v, s) == Proof::NOT_OURS && s.version.empty());       // another key
    assert(check_statement("", good_sig, key, v, s) == Proof::MISSING && check_statement(b64(text), "", key, v, s) == Proof::MISSING);
    assert(check_statement("", "", key, v, s) == Proof::MISSING && v.asked == 2);
    std::string changed = text;
    changed[20] ^= 1;                                                     // one bit of the statement
    assert(check_statement(b64(changed), good_sig, key, v, s) == Proof::NOT_OURS);
    std::string raw_sig = text.substr(0, SIGNATURE_SIZE);
    for (auto &c : raw_sig) c = static_cast<char>(c ^ key[0]);
    std::string flipped = raw_sig;
    flipped[63] ^= 0x80;                                                  // one bit of the signature
    assert(check_statement(b64(text), b64(flipped), key, v, s) == Proof::NOT_OURS);
    const int asked = v.asked;
    assert(check_statement(b64(text), b64(raw_sig.substr(0, 63)), key, v, s) == Proof::MALFORMED);   // cut short
    assert(check_statement(b64(text), b64(raw_sig + "x"), key, v, s) == Proof::MALFORMED);           // too long
    assert(check_statement(b64(text), good_sig + " ", key, v, s) == Proof::MALFORMED);
    assert(check_statement(b64(text) + "\n", good_sig, key, v, s) == Proof::MALFORMED);
    assert(check_statement(b64(text + std::string(MAX_STATEMENT, 'x')), good_sig, key, v, s) == Proof::MALFORMED);
    assert(check_statement(std::string(1 << 20, 'A'), good_sig, key, v, s) == Proof::MALFORMED);
    assert(v.asked == asked && v.longest <= MAX_STATEMENT);              // none of those reached the signature check
    // Signed by the key, and still not a statement: refused after the check, nothing of it kept.
    const std::string junk = std::string(80, 'j');
    assert(check_statement(b64(junk), pretend_signature(junk, key[0]), key, v, s) == Proof::MALFORMED && s.version.empty());
    // The same statement with other spacing is other bytes: its old signature is not its signature.
    const std::string other_bytes = text + " ";
    assert(check_statement(b64(other_bytes), good_sig, key, v, s) == Proof::MALFORMED);   // signed prefix, unreadable text
    std::string respaced = text;
    respaced.replace(0, 14, "hatch-update  1");
    assert(check_statement(b64(respaced), good_sig, key, v, s) == Proof::NOT_OURS);
    std::printf("proof: ok\n");
  }
  {  // Where the image is fetched from: as ESPHome's update platform works it out.
    const std::string source = "https://raw.example.org/owner/repo/firmware/manifest.json";
    assert(resolve(source, "hatch-rest.ota.bin") == "https://raw.example.org/owner/repo/firmware/hatch-rest.ota.bin");
    assert(resolve(source, "/files/a.bin") == "https://raw.example.org/files/a.bin");
    assert(resolve(source, "https://elsewhere.example/a.bin") == "https://elsewhere.example/a.bin");
    assert(resolve("https://host.example", "/a.bin") == "https://host.example/a.bin");
    assert(resolve(source, "") == "");
    std::printf("resolve: ok\n");
  }
  {  // The image's digest against the statement's.
    uint8_t digest[32];
    for (size_t i = 0; i < 32; i++) digest[i] = static_cast<uint8_t>((i % 16) * 0x11);
    assert(same_digest(SHA, digest));
    digest[31] ^= 1;
    assert(!same_digest(SHA, digest));
    digest[31] ^= 1;
    assert(!same_digest(SHA.substr(0, 63), digest) && !same_digest("", digest) && !same_digest(std::string(64, 'g'), digest));
    std::printf("digest: ok\n");
  }
  {  // Two keys: the one in use and a spare. A statement signed with either is the publisher's; with neither, not.
    Pretend v;
    Statement s;
    const uint8_t spare[KEY_SIZE] = {0x06, 9, 9, 9};
    const uint8_t *const both[] = {key, spare}, *const swapped[] = {spare, key}, *const one[] = {key}, *const gap[] = {nullptr, spare};
    const std::string text = statement();
    assert(check_statement(b64(text), pretend_signature(text, key[0]), both, 2, v, s) == Proof::SIGNED && s.version == "2026.12.14");
    assert(check_statement(b64(text), pretend_signature(text, spare[0]), both, 2, v, s) == Proof::SIGNED);
    assert(check_statement(b64(text), pretend_signature(text, spare[0]), swapped, 2, v, s) == Proof::SIGNED);
    assert(check_statement(b64(text), pretend_signature(text, spare[0]), gap, 2, v, s) == Proof::SIGNED);
    assert(check_statement(b64(text), pretend_signature(text, other[0]), both, 2, v, s) == Proof::NOT_OURS && s.version.empty());
    // A build with the one key does not take what only the spare signed; a build with none takes nothing.
    assert(check_statement(b64(text), pretend_signature(text, spare[0]), one, 1, v, s) == Proof::NOT_OURS);
    assert(check_statement(b64(text), pretend_signature(text, key[0]), both, 0, v, s) == Proof::NOT_OURS);
    // Never more keys than a build holds, whatever the count says.
    const uint8_t *const three[] = {other, other, key};
    assert(check_statement(b64(text), pretend_signature(text, key[0]), three, 3, v, s) == Proof::NOT_OURS);
    static_assert(MAX_KEYS == 2);
    std::printf("two keys: ok\n");
  }
  {  // The channel: at the firmware's own addresses the one read there; at an address set by hand, either.
    static_assert(channel_ok("stable", "stable") && channel_ok("early", "early"));
    static_assert(!channel_ok("early", "stable") && !channel_ok("stable", "early"));   // the early manifest copied to stable
    static_assert(channel_ok("stable", "") && channel_ok("early", ""));
    static_assert(!channel_ok("test", "") && !channel_ok("", "") && !channel_ok("", "stable") && !channel_ok("Stable", "stable"));
    std::printf("channel: ok\n");
  }
  {  // The manifest file: the two fields, from JSON read one way only.
    std::string a, b;
    assert(manifest_fields(R"({"name":"n","version":"v","builds":[{"chipFamily":"ESP32","ota":{"md5":"m","path":"p"}}],"signed":"QUJD","signature":"REVG"})", a, b));
    assert(a == "QUJD" && b == "REVG");
    assert(manifest_fields(" {\n \"signed\" : \"QUJD\" ,\r\n\t\"signature\":\"REVG\" }\n", a, b) && a == "QUJD" && b == "REVG");
    // None, or not texts: read as a manifest without a proof.
    assert(manifest_fields(R"({"name":"n"})", a, b) && a.empty() && b.empty());
    assert(manifest_fields(R"({"signed":5,"signature":["REVG"]})", a, b) && a.empty() && b.empty());
    assert(manifest_fields(R"({"builds":[{"signed":"QUJD","signature":"REVG"}]})", a, b) && a.empty() && b.empty());   // only the outermost
    // An escaped slash is the slash; anything a base64 text cannot hold comes out as something it cannot hold.
    assert(manifest_fields("{\"signed\":\"QU\\/D\",\"signature\":\"R\\u0045VG\"}", a, b) && a == "QU/D" && b == "REVG");
    assert(manifest_fields("{\"signed\":\"QU\\nD\",\"signature\":\"R\\u00e9VG\"}", a, b) && a == "QU?D" && b == "R?VG");
    // A KEY TWICE, in any object: one reader would take the first, another the last. Refused whole.
    assert(!manifest_fields(R"({"signed":"QUJD","signature":"REVG","signed":"WFla"})", a, b) && a.empty() && b.empty());
    assert(!manifest_fields(R"({"version":"1","signed":"QUJD","signature":"REVG","version":"2"})", a, b));
    assert(!manifest_fields(R"({"signed":"QUJD","signature":"REVG","builds":[{"ota":{"path":"a","path":"b"}}]})", a, b));
    assert(!manifest_fields("{\"signed\":\"QUJD\",\"signature\":\"REVG\",\"sign\\u0065d\":\"WFla\"}", a, b));   // the same key, written otherwise
    // Not one JSON object, and nothing after it.
    for (const char *bad : {"", " ", "[]", "\"signed\"", "{", "{}x", "{} {}", R"({"signed":"QUJD",})", R"({"signed" "QUJD"})", R"({signed:"QUJD"})",
                            R"({"signed":"QUJD)", R"({"signed":"QU\xD"})", "{\"signed\":\"QU\\u00\"}", R"({"a":01})", R"({"a":1.})", R"({"a":+1})", R"({"a":tru})",
                            R"({"a":NaN})", R"({"a":[1,]})", R"({"a":[1 2]})", "{\"a\":\"\x01\"}", R"({"a":'b'})"})
      assert(!manifest_fields(bad, a, b) && a.empty() && b.empty());
    assert(manifest_fields(R"({"a":[1,-2.5e3,true,false,null,"x",{},[]],"b":{}})", a, b));
    assert(manifest_fields("{}", a, b));
    // Nesting has an end, and so has the file.
    std::string deep = R"({"a":)" + std::string(7, '[') + std::string(7, ']') + "}", deeper = R"({"a":)" + std::string(8, '[') + std::string(8, ']') + "}";
    assert(manifest_fields(deep, a, b) && !manifest_fields(deeper, a, b));
    assert(!manifest_fields(R"({"a":)" + std::string(100000, '[') + "}", a, b));
    assert(!manifest_fields(R"({"signed":"QUJD","signature":"REVG","pad":")" + std::string(MAX_MANIFEST, 'x') + "\"}", a, b));
    std::printf("manifest file: ok\n");
  }
  std::printf("signed manifest ok\n");
  return 0;
}
