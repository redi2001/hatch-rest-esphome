// The sound: the player as LightSound reaches it (Outputs; the fades, the volume's glide and a schedule's slow sound
// are LightSound's: light_sound.h), which stock sound is playing, and sounds started from an app. The thin layer
// over the media player; must not know schedules or flash.
#include "hatch_plus.h"
#include "esphome/core/log.h"
#include "esphome/core/hal.h"
#include <cmath>

namespace esphome::hatch_plus {
static const char *const TAG = "hatch_plus";
bool HatchPlus::play_sound(const std::string &uri, float volume, bool repeat) {
  if (uri.empty() || !valid_uri(uri) || !unit_value(volume)) return false;
  {
    std::string file = uri.substr(uri.find_last_of('/') + 1);
    file = file.substr(0, file.find_last_of('.'));
    note_(who_now_(), "Played %s", file.c_str());
  }
  cancel_routine_();
  // A schedule's run that was on is over, with its end, its wind-down and its slow sound; a snoozed alarm too.
  scheduler_.taken_by_hand();
  light_sound_.end_slow_sound();
  touched_ = true;
  started_by_hand_ = true;
  clear_power_favorite_();
  const auto command = repeat ? media_player::MEDIA_PLAYER_COMMAND_REPEAT_ONE : media_player::MEDIA_PLAYER_COMMAND_REPEAT_OFF;
  // A slider may ask for the same sound again before the volume reaches its last target.
  if (resume_uri_ && light_sound_.may_glide(/*retarget=*/true) && resume_uri_() == uri &&
      light_sound_.glide_volume(volume)) {
    player_->make_call().set_command(command).perform();
    return true;
  }
  light_sound_.start_sound(volume, uri, repeat);
  return true;
}
// A schedule's run that was on is told as stopped; its light stays and still goes off at the schedule's end. An
// alarm that is snoozed has no sound to stop, and stays snoozed (turning everything off is what ends it).
void HatchPlus::stop_sound() {
  clear_power_favorite_();
  cancel_routine_();
  scheduler_.end_active();
  touched_ = true;
  light_sound_.fade_out_and_stop();
}
bool HatchPlus::give_way_to_line() {
  if (interlude_.on()) return true;  // a second line inside the first one's time: the same sound comes back
  // A sound change that is still fading out (a stop, or another sound about to start) is made now, so that it
  // cannot land on the line; nothing is brought back then.
  if (!light_sound_.fade_idle() && !light_sound_.fading_in()) {
    light_sound_.finish_fade();
    return false;
  }
  if (!playing_() || player_->is_muted() || !resume_uri_) return false;
  const std::string uri = resume_uri_();
  if (!resumable_uri(uri)) return false;
  // A sound still fading in comes back at the volume it was heading for.
  const float volume = light_sound_.volume_heading();
  light_sound_.finish_fade();
  interlude_.begin(uri, volume, loop_switch_ == nullptr || loop_switch_->state,
                   resume_position_ ? resume_position_() : -1, light_sound_.changes(), millis());
  ESP_LOGI(TAG, "A spoken line over %s: it comes back after the line", uri.c_str());
  return true;
}
void HatchPlus::interlude_loop_() {
  if (!interlude_.on()) return;
  const bool playing = playing_();
  const std::string now_uri = playing && resume_uri_ ? resume_uri_() : std::string();
  switch (interlude_.tick(playing && line_uri(now_uri), playing && now_uri == interlude_.uri(), millis())) {
    case Interlude::Do::BRING_BACK:
      // Someone chose or stopped a sound during the line: theirs stands.
      if (light_sound_.changes() != interlude_.changes() || (playing && !line_uri(now_uri))) {
        interlude_.end();
        break;
      }
      ESP_LOGI(TAG, "The line is over: %s again", interlude_.uri().c_str());
      light_sound_.start_sound(interlude_.volume(), interlude_.uri(), interlude_.repeat());
      break;
    case Interlude::Do::SEEK:
      if (!resume_seek_ || resume_seek_(interlude_.position_ms())) interlude_.sought();
      break;
    case Interlude::Do::NOTHING:
      break;
  }
}
uint32_t HatchPlus::out_now_ms() const { return millis(); }
void HatchPlus::out_repeat(bool repeat) {
  player_->make_call().set_command(repeat ? media_player::MEDIA_PLAYER_COMMAND_REPEAT_ONE
                                          : media_player::MEDIA_PLAYER_COMMAND_REPEAT_OFF).perform();
}
void HatchPlus::out_play(const std::string &uri) {
  tell_stock_sound_(stock::name_of_address(uri));
  player_->make_call().set_media_url(uri).perform();
}
void HatchPlus::out_stop_sound() {
  tell_stock_sound_(stock::NONE);
  player_->make_call().set_command(media_player::MEDIA_PLAYER_COMMAND_STOP).perform();
}
void HatchPlus::out_volume_step(bool up) {
  player_->make_call().set_command(up ? media_player::MEDIA_PLAYER_COMMAND_VOLUME_UP
                                      : media_player::MEDIA_PLAYER_COMMAND_VOLUME_DOWN).perform();
}
const std::string &HatchPlus::playing_uri_() {
  const uint32_t now = millis();
  const bool playing = playing_();
  if (!playing_uri_read_.set || playing != playing_uri_was_playing_ || playing_uri_read_.for_at_least(now, PLAYING_URI_POLL_MS)) {
    playing_uri_read_.start(now);
    playing_uri_was_playing_ = playing;
    if (resume_uri_) playing_uri_cache_ = resume_uri_();
    else playing_uri_cache_.clear();
  }
  return playing_uri_cache_;
}
// Home Assistant's sound list says what plays, whoever started it: the name the table has for the card file that
// is on (through a pause too), "None" for no sound, a file with no name in the table, or music from elsewhere.
// What the controller itself starts or stops is told as it asks the player (tell_stock_sound_), so a preset saved
// right after says the right sound. A named sound from anywhere else is told the moment the player shows it.
// Everything else waits until list and player have disagreed for STOCK_FOLLOW_MS: a choice made in the list
// stands while its sound starts, and the gap between one sound and the next is not told as "None".
void HatchPlus::tell_stock_sound_(const char *name) {
#ifdef USE_HATCH_PLUS_PRESETS
  if (stock_sound_ == nullptr) return;
  stock_differs_.clear();
  if (!stock_sound_->has_state() || !(stock_sound_->current_option() == name)) stock_sound_->publish_state(name);
#else
  (void) name;
#endif
}
void HatchPlus::stock_sound_loop_() {
#ifdef USE_HATCH_PLUS_PRESETS
  if (stock_sound_ == nullptr || !resume_uri_) return;
  const char *name = stock::name_of_address(playing_uri_());  // one of the table's own names, or stock::NONE
  const bool other = name != stock_shown_;                    // so the pointers tell them apart
  stock_shown_ = name;
  if (stock_sound_->has_state() && stock_sound_->current_option() == name) {
    stock_differs_.clear();
    return;
  }
  const uint32_t now = millis();
  if (other && name != stock::NONE) tell_stock_sound_(name);
  else if (!stock_differs_.set || other) stock_differs_.start(now);
  else if (stock_differs_.for_at_least(now, STOCK_FOLLOW_MS)) tell_stock_sound_(name);
#endif
}
}  // namespace esphome::hatch_plus
