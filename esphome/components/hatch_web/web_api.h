#pragma once
// The Hatch's own web page talks to the Hatch through this: a handful of JSON requests, answered from a `Device`.
// Nothing here knows about ESPHome or the network. On the Hatch, HatchWeb (hatch_web.h) is the Device and hands the
// requests in from its web server; on a computer a pretend Device takes its place, so the page and this code are
// tested together without a Hatch (tests/host/hatch_web).
//
//   GET  /api/state               what is on now: light, sound, clock, time, power, Wi-Fi (asked every few seconds)
//   POST /api/do {"op":"about"}   the same as GET /api/about, for Home Assistant's connection (hatch_request), which
//                                 has no GET: its owner's tools read this unit's update password this way.
//   GET  /api/about               what stays as it is until the next start and is not for every look: how the flash
//                                 is divided, this unit's update password, and what the Hatch will take from a
//                                 person ("limits": web_limits.h) (asked once, and again when "rev" changes)
//   GET  /api/items               the touch ring and the schedules
//   GET  /api/library?dir=&offset=  the sound files in one folder of the card
//   POST /api/do   {"op": ...}    one change (see find_op_() in api.cpp for the list, and for who may ask for which)
//   POST /api/upload?name=        a person's own recording onto the card: the body is the file itself, and it comes
//                                 here as three steps, not as a body (Request::upload): the Hatch's web server
//                                 writes the bytes to the card as they arrive, between a begin and a finish
//
// Touch ring and schedules are kept where the Hatch itself runs them (hatch_plus: favourite slots and schedule
// entries), so everything set up here works with Wi-Fi off. A Hatch that Home Assistant is connected to is set up
// from there: its lists are shown here, but not changed (an app there may keep a copy of its own of them). Home
// Assistant makes the very same requests through two actions (Api::ha_request, Api::ha_items), and reads the lists
// from the Hatch, which is where they are kept.
//
// Where what is:
//   web_limits.h       how long and of what the things a person types may be, and what is said when they are not
//   access.h           who may ask for what, over which network
//   api_types.h        the data that goes to and fro, and the Device
//   api_json.h         reading a request, writing a reply
//   web_api.h          the Api (this file)
//   api.cpp            which request is answered by what: handle(), the table of POST /api/do, Home Assistant's two
//   api_state.cpp      what the page reads: state, about, items, recent, library
//   api_ops_now.cpp    requests about what is on now: light, sound, clock, lock, timer
//   api_ops_lists.cpp  requests about what is kept: touch ring, schedules, recordings
//   api_ops_setup.cpp  requests about the Hatch itself: password, Wi-Fi, name, time, updates, travel, starting over
#include "access.h"
#include "api_json.h"
#include "api_types.h"
#include "web_limits.h"
#include <cstdint>
#include <memory>
#include <new>
#include <string>

namespace esphome::hatch_web {
class Api {
 public:
  explicit Api(Device &device, ArduinoJson::Allocator *allocator = nullptr) : dev_(device), allocator_(allocator) {}
  Reply handle(const Request &req);
  // Changes whenever the ring, the schedules or their options change, whoever changed them and wherever (the
  // Hatch counts every write of them: Device::stores_revision), and when the label or the timezone do: a reader
  // knows to read again, and a request that changes the lists can say which state it was made for (do_()). A
  // restart never gives a number again for other contents.
  uint32_t revision() const { return dev_.stores_revision() + own_revision_; }

  // Home Assistant's two actions (hatch_request, hatch_items), answered into the action's reply (api.cpp).
  void ha_request(const std::string &body, JsonObject out);
  void ha_items(long offset, JsonObject out, size_t limit = HA_ITEMS_PIECE);
  // hatch_stock(offset): GET /api/stock for Home Assistant, a piece at a time. The file is binary, so `data` is the
  // piece in base64; `offset`, `next` and `total` count the file's own bytes. `status` 404 with `body`: none here.
  void ha_stock(long offset, JsonObject out, size_t limit = HA_STOCK_PIECE);
  // The longest piece of the items: with the reply's own wrapping it stays well inside one frame of Home
  // Assistant's connection and what the Hatch can spare for it while it plays.
  static constexpr size_t HA_ITEMS_PIECE = 3000;
  static constexpr size_t HA_STOCK_PIECE = 2100;   // a multiple of three: 2800 letters of base64

 protected:
  Device &dev_;
  // On the device ESPHome supplies its PSRAM-first allocator. Host callers can use ArduinoJson's default.
  ArduinoJson::Allocator *allocator_;
  JsonDocument document_() const { return allocator_ ? JsonDocument(allocator_) : JsonDocument(); }
  // The changes that are not the Hatch's lists (the label, the timezone), counted here.
  uint32_t own_revision_{0};
  // The request being answered is Home Assistant's (handle()).
  bool ha_{false};
  struct HomeAssistant {
    bool &flag;
    explicit HomeAssistant(bool &f) : flag(f) { flag = true; }
    ~HomeAssistant() { flag = false; }
  };
  // Large temporary objects must stay off the main loop stack. ESPHome can use external RAM for them.
  template<typename T> static auto scratch_() {
#ifdef USE_ESP32
    return RAMAllocator<T>().make_unique();
#else
    return std::unique_ptr<T>(new (std::nothrow) T{});
#endif
  }
  auto copy_stores_() {
    auto copy = scratch_<ring::Stores>();
    if (copy) dev_.copy_stores(*copy);
    return copy;
  }
  bool in_use_(const std::string &uri);
  Reply check_step_events_(const Favorite &before, const hatch_plus::RoutinePlan &after, JsonVariantConst plan);
  // Changing the ring or the schedules: on a copy, then both records at once. The Hatch holds the only copy of
  // them, so the page and Home Assistant both change it here and each reads the other's change back (revision()).
  template<typename F> Reply edit_(F &&change, const hatch_plus::RoutinePlan *plan = nullptr, const int *slot = nullptr) {
    auto copy = copy_stores_();
    if (!copy) return internal::fail("The Hatch is busy", 503);
    auto &st = *copy;
    const Reply r = change(st);
    if (r.status != 200) return r;
    if (!ring::valid(st) || !(plan ? dev_.put_routine(st, *slot, *plan) : dev_.put_stores(st)))
      return internal::fail("The Hatch could not save that", 500);
    return r;
  }

  // What the page reads (api_state.cpp).
  Reply about_(const access::Where &where);
  Reply state_(const access::Where &where);
  void controls_(JsonDocument &doc);
  bool fill_items_(JsonDocument &doc);
  Reply items_();
  void time_(JsonDocument &doc);
  Reply recent_(size_t offset = 0, size_t count = hatch_plus::RECENT_COUNT);
  Reply stock_();
  void item_json_(JsonObject o, const Favorite &favorite);
  Reply library_(const std::string &query);
  // A recording coming in (api_ops_lists.cpp).
  Reply upload_(const Request &req);
  Reply recording_reply_(const std::string &path);

  // One request of POST /api/do, as its handler (op_..._) gets it. The handlers are listed in find_op_().
  struct Ask {
    JsonDocument &doc;
    std::string op;
    access::Where where;
  };
  // Every request of POST /api/do: its name, who may make it, and what answers it. This table is the whole policy:
  // a request with no flag is taken at home and, over the Hatch's own network, from a Hatch nobody has set up or
  // inside the bottom button's window (access.h: gate). `join` is what a request that only the Hatch's own network
  // may make says anywhere else.
  struct Op {
    const char *name;
    uint8_t flags;
    Reply (Api::*handler)(const Ask &);
    const char *join;
  };
  static const Op *find_op_(const std::string &name);
  // The request changes the touch ring or a schedule: it may name the revision it was made for ("rev"), and is
  // refused when that is not the Hatch's any more (do_()).
  static bool changes_lists_(const Op &op);
  Reply do_(const std::string &body, const access::Where &where);
  static Reply refusal_(access::Gate gate, const char *join);

  // What is on now (api_ops_now.cpp).
  Reply op_light_(const Ask &ask);
  Reply op_preview_(const Ask &ask);
  Reply op_sound_(const Ask &ask);
  Reply op_stop_(const Ask &ask);
  Reply op_pause_(const Ask &ask);
  Reply op_resume_(const Ask &ask);
  Reply op_vol_(const Ask &ask);
  Reply op_mute_(const Ask &ask);
  Reply op_loop_(const Ask &ask);
  Reply op_seek_(const Ask &ask);
  Reply op_off_(const Ask &ask);
  Reply op_next_step_(const Ask &ask);
  Reply op_snooze_(const Ask &ask);
  Reply op_timer_(const Ask &ask);
  Reply op_more_time_(const Ask &ask);
  Reply op_start_next_(const Ask &ask);
  Reply op_scroll_(const Ask &ask);
  Reply op_play_(const Ask &ask);
  Reply op_play_sched_(const Ask &ask);
  Reply op_lock_(const Ask &ask);
  Reply op_clock_(const Ask &ask);
  Reply op_night_(const Ask &ask);
  // What is kept (api_ops_lists.cpp).
  Reply op_ring_save_(const Ask &ask);
  Reply op_ring_delete_(const Ask &ask);
  Reply op_ring_move_(const Ask &ask);
  Reply op_sched_save_(const Ask &ask);
  Reply op_sched_skip_(const Ask &ask);
  Reply op_sched_on_(const Ask &ask);
  Reply op_sched_delete_(const Ask &ask);
  Reply op_recording_(const Ask &ask);
  // The Hatch itself (api_ops_setup.cpp).
  Reply op_browser_password_(const Ask &ask);
  Reply op_first_setup_(const Ask &ask);
  Reply op_wifi_scan_(const Ask &ask);
  Reply op_browser_password_clear_(const Ask &ask);
  Reply op_wifi_setup_(const Ask &ask);
  Reply op_wifi_change_(const Ask &ask);
  Reply op_label_(const Ask &ask);
  Reply op_zone_(const Ask &ask);
  Reply op_zone_auto_(const Ask &ask);
  Reply op_set_time_(const Ask &ask);
  Reply op_local_controls_(const Ask &ask);
  Reply op_alarms_(const Ask &ask);
  Reply op_button_(const Ask &ask);
  Reply op_loudest_(const Ask &ask);
  Reply op_spoken_(const Ask &ask);
  Reply op_light_depth_(const Ask &ask);
  Reply op_address_(const Ask &ask);
  Reply op_restart_(const Ask &ask);
  Reply op_about_(const Ask &ask);
  Reply op_recent_(const Ask &ask);
  Reply op_controls_(const Ask &ask);
  Reply op_update_check_(const Ask &ask);
  Reply op_update_address_(const Ask &ask);
  Reply op_update_auto_(const Ask &ask);
  Reply op_update_early_(const Ask &ask);
  Reply op_update_install_(const Ask &ask);
  Reply op_travel_(const Ask &ask);
  Reply op_start_over_(const Ask &ask);
};
}  // namespace esphome::hatch_web
