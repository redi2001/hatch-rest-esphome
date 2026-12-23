// The Hatch's page, its requests: which one is answered by what, and who may make it (web_api.h).
#include "web_api.h"

namespace esphome::hatch_web {
Reply Api::handle(const Request &req) {
  using namespace internal;
  if (req.ha) {
    // The same requests and the same answers as the page's; only who is asking differs.
    const HomeAssistant scope(ha_);
    if (req.post && req.path == "/api/do") return do_(req.body, access::from_home_assistant(dev_.has_wifi()));
    if (!req.post && req.path == "/api/items") return items_();
    if (!req.post && req.path == "/api/stock") return stock_();
    return fail("Not found", 404);
  }
  const bool first_login = dev_.first_login_required();
  if (first_login && !req.setup) return fail("Open the Hatch setup network to set the browser password", 403);
  const access::Where where{first_login, req.setup, dev_.has_wifi(), req.window, req.signed_in};
  if (!req.post && req.path == "/api/state") return state_(where);
  if (req.post && req.path == "/api/do") return do_(req.body, where);
  if (first_login) return fail("Set your browser password first", 403);
  // A recording is never taken over the Hatch's own network from a Hatch that has a home Wi-Fi; what is kept on
  // the Hatch is read there only inside the button's window.
  const bool upload = req.post && req.path == "/api/upload";
  const bool read = !req.post && (req.path == "/api/about" || req.path == "/api/items" || req.path == "/api/recent" || req.path == "/api/library" || req.path == "/api/stock");
  if (!upload && !read) return fail("Not found", 404);
  const Reply refused = refusal_(access::gate(upload ? access::OWNER : 0, where), nullptr);
  if (refused.status != 200) return refused;
  if (upload) return upload_(req);
  if (req.path == "/api/about") return about_(where);
  if (req.path == "/api/items") return items_();
  if (req.path == "/api/recent") return recent_();
  if (req.path == "/api/stock") return stock_();
  return library_(req.query);
}
// Home Assistant's two actions (hatch_request, hatch_items), answered into the action's reply.
// hatch_request(body): one request of POST /api/do, as the page would send it. `status` and `body` are what the
// page would have got, the body as the text it is.
void Api::ha_request(const std::string &body, JsonObject out) {
  Request req;
  req.post = true;
  req.path = "/api/do";
  req.body = body;
  req.ha = true;
  const Reply r = handle(req);
  out["status"] = r.status;
  out["body"] = r.body;
}
// hatch_items(offset): GET /api/items, a piece at a time (an action's reply has to stay small). `data` is the
// piece that starts at `offset`, `next` the offset to ask for after it (-1: that was the last), `total` the
// length of the whole, `rev` its revision: a reader that sees `rev` change between pieces starts again at 0.
// Asked with offset -1, only the revision is told: the lists are not put together for a reader that wants to know
// whether to read them again.
void Api::ha_items(long offset, JsonObject out, size_t limit) {
  if (offset == -1) {
    out["status"] = 200;
    out["rev"] = revision();
    out["total"] = 0;
    out["offset"] = -1;
    out["next"] = -1;
    out["data"] = "";
    return;
  }
  const HomeAssistant scope(ha_);
  const auto busy = [&] {
    const auto r = internal::busy();
    out["status"] = r.status;
    out["body"] = r.body;
  };
  auto doc = document_();
  if (!fill_items_(doc)) return busy();
  internal::PieceWriter piece(offset, limit);
  // The action normally asks for at most HA_ITEMS_PIECE. Count as we write, even past the
  // last character we need. Only measure separately for a tight heap or an oversized request.
  if (offset >= 0 && limit > 0) {
    const size_t block = dev_.largest_block();
    size_t bytes = std::max<size_t>(4, limit);
    if (bytes > HA_ITEMS_PIECE || block < bytes + 4097) {
      const size_t total = measureJson(doc);
      const size_t from = static_cast<size_t>(offset);
      bytes = from < total ? std::min(total - from, bytes) : 0;
      if (bytes && block < bytes + 4097) return busy();
    }
    piece.data.reserve(bytes + 1);
  }
  serializeJson(doc, piece);
  piece.finish();
  doc.clear();
  out["status"] = 200;
  out["rev"] = revision();
  out["total"] = piece.total;
  out["offset"] = offset;
  out["next"] = piece.next;
  if (!out["data"].set(piece.data)) busy();
}
static std::string encode_piece(const char *bytes, size_t count) {
  static const char LETTERS[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string data;
  data.reserve((count + 2) / 3 * 4);
  for (size_t at = 0; at < count; at += 3) {
    const uint8_t a = static_cast<uint8_t>(bytes[at]);
    const bool two = at + 1 < count, three = at + 2 < count;
    const uint8_t b = two ? static_cast<uint8_t>(bytes[at + 1]) : 0, c = three ? static_cast<uint8_t>(bytes[at + 2]) : 0;
    data += LETTERS[a >> 2];
    data += LETTERS[((a & 3) << 4) | (b >> 4)];
    data += two ? LETTERS[((b & 15) << 2) | (c >> 6)] : '=';
    data += three ? LETTERS[c & 63] : '=';
  }
  return data;
}

// The same read-only request for the page and the card. Never expose recordings over setup or travel Wi-Fi.
Reply Api::op_preview_(const Ask &ask) {
  using namespace internal;
  const std::string uri = ask.doc["uri"] | "";
  // Existing installations without a page password can preview the factory folders at home.
  // Never offer uploaded recordings or downloads through an unsigned page request. The reader
  // also validates the whole library path, including its directory, file extension and traversal.
  if (!access::owner_at_home(ask.where)) {
    const bool factory = uri.starts_with("hatch-library:///Rest_Sounds/wav/") || uri.starts_with("hatch-library:///Sleep_Sounds/") ||
                         uri.starts_with("hatch-library:///Alarm_Sounds/") || uri.starts_with("hatch-library:///RestMini_Sounds/") ||
                         uri.starts_with("hatch-library:///Restore_Sounds/");
    if (dev_.has_browser_password() || !factory) return fail("Sign in at home to preview", 403);
  }
  long offset;
  if (!whole(ask.doc["offset"], 0, 95999, offset)) return fail("Invalid preview offset");
  if (dev_.largest_block() < 12288 || dev_.buffer_free() < 32768) return fail("Preview busy", 503);
  unsigned rate = 0;
  bool more = false;
  std::string bytes;
  if (!dev_.preview_sound(uri, offset, bytes, rate, more) || bytes.empty())
    return fail("Preview unavailable", 404);
  auto out = document_();
  out["rate"] = rate;  // 0 for MP3, otherwise mono mu-law samples per second
  out["next"] = more ? offset + long(bytes.size()) : -1L;
  out["data"] = encode_piece(bytes.data(), bytes.size());
  return json(out);
}

// hatch_stock(offset): the routine file the original firmware kept on the card (GET /api/stock), for a reader that
// reaches the Hatch only through Home Assistant: the piece of `limit` bytes that starts at `offset`, in base64.
// The file is read from the card for every piece (it is a few kilobytes, asked for by hand).
void Api::ha_stock(long offset, JsonObject out, size_t limit) {
  Request req;
  req.path = "/api/stock";
  req.ha = true;
  const Reply r = handle(req);
  out["status"] = r.status;
  if (r.status != 200) {
    out["body"] = r.body;
    return;
  }
  const size_t total = r.body.size();
  const size_t from = offset < 0 || static_cast<size_t>(offset) > total ? total : static_cast<size_t>(offset);
  const size_t count = total - from < limit ? total - from : limit;
  const auto data = encode_piece(r.body.data() + from, count);
  out["total"] = total;
  out["offset"] = from;
  out["next"] = from + count < total ? static_cast<long>(from + count) : -1L;
  out["data"] = data;
}
// A touch-ring item or a schedule plays this file, in its first step or a later one. (The card does not tell
// capitals from small letters: "/Recordings/A.mp3" and "/recordings/a.MP3" are one file.)
bool Api::in_use_(const std::string &uri) {
  auto copy = copy_stores_();
  // (A plan holds every later step's sound: kept off the loop's stack like the stores.)
  auto plan = scratch_<hatch_plus::RoutinePlan>();
  if (!copy || !plan) return true;  // not known: treated as used, so nothing is taken away from under a schedule
  for (const auto &f : copy->favorites.favorites) {
    if (!f.used) continue;
    if (access::same_file(uri, f.uri)) return true;
    if (!dev_.routine(f, *plan)) continue;
    for (size_t i = 0; i < plan->extra_count; i++)
      if (access::same_file(uri, plan->extra[i].uri)) return true;
  }
  return false;
}
const Api::Op *Api::find_op_(const std::string &name) {
  using namespace access;
  static const Op OPS[] = {
      {"browser_password", EARLY | OWNER, &Api::op_browser_password_, nullptr},
      {"first_setup", EARLY | AP_ONLY, &Api::op_first_setup_, "Join the Hatch's own Wi-Fi to set it up"},
      {"wifi_change", HOME_ONLY, &Api::op_wifi_change_, nullptr},
      {"wifi_scan", AP_ONLY, &Api::op_wifi_scan_, "Join the Hatch's own Wi-Fi to look for networks"},
      {"browser_password_clear", OWNER, &Api::op_browser_password_clear_, nullptr},
      {"wifi_setup", AP_ONLY, &Api::op_wifi_setup_, "Join the Hatch's own Wi-Fi to change its network"},
      {"light", 0, &Api::op_light_, nullptr},
      {"preview", HOME_ONLY, &Api::op_preview_, nullptr},
      {"sound", 0, &Api::op_sound_, nullptr},
      {"stop", 0, &Api::op_stop_, nullptr},
      {"pause", 0, &Api::op_pause_, nullptr},
      {"resume", 0, &Api::op_resume_, nullptr},
      {"vol", 0, &Api::op_vol_, nullptr},
      {"mute", 0, &Api::op_mute_, nullptr},
      {"loop", 0, &Api::op_loop_, nullptr},
      {"seek", 0, &Api::op_seek_, nullptr},
      {"off", 0, &Api::op_off_, nullptr},
      {"next_step", 0, &Api::op_next_step_, nullptr},
      {"snooze", 0, &Api::op_snooze_, nullptr},
      {"alarms", 0, &Api::op_alarms_, nullptr},
      {"timer", 0, &Api::op_timer_, nullptr},
      {"more_time", 0, &Api::op_more_time_, nullptr},
      {"start_next", 0, &Api::op_start_next_, nullptr},
      {"scroll", 0, &Api::op_scroll_, nullptr},
      {"play", 0, &Api::op_play_, nullptr},
      {"play_sched", 0, &Api::op_play_sched_, nullptr},
      {"lock", 0, &Api::op_lock_, nullptr},
      {"set_time", 0, &Api::op_set_time_, nullptr},
      {"local_controls", 0, &Api::op_local_controls_, nullptr},
      {"clock", 0, &Api::op_clock_, nullptr},
      {"night", 0, &Api::op_night_, nullptr},
      {"address", 0, &Api::op_address_, nullptr},
      {"restart", 0, &Api::op_restart_, nullptr},
      {"about", 0, &Api::op_about_, nullptr},
      {"recent", 0, &Api::op_recent_, nullptr},
      {"controls", 0, &Api::op_controls_, nullptr},
      {"update_check", HOME_ONLY, &Api::op_update_check_, nullptr},
      {"update_address", HOME_ONLY, &Api::op_update_address_, nullptr},
      {"update_auto", HOME_ONLY, &Api::op_update_auto_, nullptr},
      {"update_early", HOME_ONLY, &Api::op_update_early_, nullptr},
      {"update_install", HOME_ONLY, &Api::op_update_install_, nullptr},
      {"travel", 0, &Api::op_travel_, nullptr},
      {"start_over", OWNER, &Api::op_start_over_, nullptr},
      {"label", 0, &Api::op_label_, nullptr},
      {"zone", 0, &Api::op_zone_, nullptr},
      {"zone_auto", 0, &Api::op_zone_auto_, nullptr},
      {"ring_save", 0, &Api::op_ring_save_, nullptr},
      {"ring_delete", 0, &Api::op_ring_delete_, nullptr},
      {"ring_move", 0, &Api::op_ring_move_, nullptr},
      {"sched_save", 0, &Api::op_sched_save_, nullptr},
      {"sched_skip", 0, &Api::op_sched_skip_, nullptr},
      {"loudest", 0, &Api::op_loudest_, nullptr},
      {"spoken", 0, &Api::op_spoken_, nullptr},
      {"button", 0, &Api::op_button_, nullptr},
      {"light_depth", 0, &Api::op_light_depth_, nullptr},
      {"sched_on", 0, &Api::op_sched_on_, nullptr},
      {"rec_delete", 0, &Api::op_recording_, nullptr},
      {"rec_rename", 0, &Api::op_recording_, nullptr},
      {"sched_delete", 0, &Api::op_sched_delete_, nullptr},
  };
  for (const Op &op : OPS)
    if (name == op.name) return &op;
  return nullptr;
}
Reply Api::do_(const std::string &body, const access::Where &where) {
  using namespace internal;
  // Who the changes are by, for "Recent": the page, or (nobody named) an app through Home Assistant.
  struct Source {
    Device &dev;
    Source(Device &d, bool page) : dev(d) {
      dev.set_source(page ? "the page" : nullptr);
      dev.set_by_hand(true);
    }
    ~Source() {
      dev.set_by_hand(false);
      dev.set_source(nullptr);
    }
  } source(dev_, !ha_);
  JsonDocument doc;
  if (body.size() > limits::BODY_MAX || deserializeJson(doc, body) != DeserializationError::Ok || !doc.is<JsonObject>())
    return fail("That request cannot be read");
  const Ask ask{doc, doc["op"] | "", where};
  const Op *op = find_op_(ask.op);
  const Reply refused = refusal_(access::gate(op != nullptr ? op->flags : 0, where), op != nullptr ? op->join : nullptr);
  if (refused.status != 200) return refused;
  if (op == nullptr) return fail("The Hatch does not know that request");
  if (!changes_lists_(*op)) return (this->*op->handler)(ask);
  // A change to the lists goes by places in them ("i"), and the places are those of the state the asker last read.
  // With "rev" the asker says which state that was: if the lists have changed since, nothing is done and the
  // asker is told to read again. Without it the request is taken as it comes (a client from before this).
  const auto reply = [this](bool done, int status) {
    JsonDocument out;
    out["ok"] = done;
    if (!done) out["error"] = "This changed on the Hatch; look again";
    out["rev"] = revision();
    return json(out, status);
  };
  if (!doc["rev"].isNull() && !(doc["rev"].is<double>() && doc["rev"].as<double>() == static_cast<double>(revision()))) return reply(false, 409);
  const Reply r = (this->*op->handler)(ask);
  return r.status == 200 ? reply(true, 200) : r;
}
bool Api::changes_lists_(const Op &op) {
  for (const auto handler : {&Api::op_ring_save_, &Api::op_ring_delete_, &Api::op_ring_move_, &Api::op_sched_save_, &Api::op_sched_skip_,
                             &Api::op_sched_on_, &Api::op_sched_delete_})
    if (op.handler == handler) return true;
  return false;
}
// What a request that may not be made here is told.
Reply Api::refusal_(access::Gate gate, const char *join) {
  using namespace internal;
  switch (gate) {
    case access::Gate::OPEN: return ok();
    case access::Gate::PASSWORD_FIRST: return fail("Set your browser password first", 403);
    case access::Gate::JOIN_AP: return fail(join != nullptr ? join : "Join the Hatch's own Wi-Fi first", 403);
    case access::Gate::HOME_NETWORK: return fail("Only from the home Wi-Fi", 403);
    case access::Gate::PRESS_BUTTON: return fail("Press the Hatch's bottom button first", 403);
  }
  return fail("Not here", 403);
}
}  // namespace esphome::hatch_web
