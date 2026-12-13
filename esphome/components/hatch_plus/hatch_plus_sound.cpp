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
  cancel_routine_();
  scheduler_.end_active();
  touched_ = true;
  light_sound_.fade_out_and_stop();
}
uint32_t HatchPlus::out_now_ms() const { return millis(); }
void HatchPlus::out_repeat(bool repeat) {
  player_->make_call().set_command(repeat ? media_player::MEDIA_PLAYER_COMMAND_REPEAT_ONE
                                          : media_player::MEDIA_PLAYER_COMMAND_REPEAT_OFF).perform();
}
void HatchPlus::out_play(const std::string &uri) { player_->make_call().set_media_url(uri).perform(); }
void HatchPlus::out_stop_sound() { player_->make_call().set_command(media_player::MEDIA_PLAYER_COMMAND_STOP).perform(); }
void HatchPlus::out_volume_step(bool up) {
  player_->make_call().set_command(up ? media_player::MEDIA_PLAYER_COMMAND_VOLUME_UP
                                      : media_player::MEDIA_PLAYER_COMMAND_VOLUME_DOWN).perform();
}
// "Is this stock sound the one playing?" The selector cannot say: it keeps its last option while a card file, the
// app or Music Assistant plays something else. So when the controller asks the selector for a sound it notes the
// address playing just then, and takes the first other address the player shows as that sound's (loop()). The
// sound is "playing" only while the player still shows that address. Asked again for the sound that is playing,
// the address does not change, and what was learnt is kept.
void HatchPlus::note_select_sound_(const char *sound) {
  if (!resume_uri_) return;
  const std::string before = resume_uri_();
  const bool again = !sel_pending_ && sel_sound_ == sound && !sel_uri_.empty() && before == sel_uri_;
  sel_sound_ = sound;
  if (again) return;
  sel_uri_.clear();
  sel_before_ = before;
  sel_pending_ = true;
  sel_at_ = millis();
}
bool HatchPlus::select_sound_playing_(const char *sound) const {
  return resume_uri_ && !sel_pending_ && !sel_uri_.empty() && sel_sound_ == sound && resume_uri_() == sel_uri_;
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
void HatchPlus::select_sound_loop_() {
  // The address of the stock sound just asked for: the first one the player shows that is not the old sound's.
  if (sel_pending_) {
    const std::string now_uri = resume_uri_();
    if (!now_uri.empty() && now_uri != sel_before_) {
      sel_uri_ = now_uri;
      sel_pending_ = false;
    } else if (static_cast<uint32_t>(millis() - sel_at_) > 10000) {
      sel_pending_ = false;  // it never started: nothing learnt, so it is started afresh next time
      sel_sound_.clear();
    }
  }
}
}  // namespace esphome::hatch_plus
