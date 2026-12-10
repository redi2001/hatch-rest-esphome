// Synthetic PCM and a passive source double; playlist/repeat/routing execute production C++.
#include "speaker_source_media_player.h"
#include <cassert>
#include <iostream>
#include <cmath>
using namespace esphome;
using namespace media_player;
using namespace media_source;
class Source : public MediaSource {
 public:
 bool internal=false, repeats=false, stop_pending=false; int starts=0,stops=0; uint32_t played=0;
 std::vector<std::string> uris; std::vector<MediaSourceCommand> commands;
 bool can_handle(const std::string& uri)const override{return uri.rfind("hatch-library:///",0)==0;}
 bool has_internal_playlist()const override{return internal;}
 bool play_uri(const std::string& uri)override{assert(get_state()==MediaSourceState::IDLE);uris.push_back(uri);++starts;set_state_(MediaSourceState::PLAYING);return true;}
 void handle_command(MediaSourceCommand c)override{commands.push_back(c);if(c==MediaSourceCommand::STOP){++stops;stop_pending=true;}if(c==MediaSourceCommand::REPEAT_ONE)repeats=true;if(c==MediaSourceCommand::REPEAT_OFF)repeats=false;}
 void idle(){stop_pending=false;set_state_(MediaSourceState::IDLE);}
 void fail(){stop_pending=false;set_state_(MediaSourceState::ERROR);set_state_(MediaSourceState::IDLE);}
 void notify_audio_played(uint32_t n,int64_t)override{played+=n;}
};
// Model Sendspin while a pending start/group leave does not report IDLE on STOP.
// Only an explicit disconnect releases it; it must not claim stock library URIs.
class SmartSource : public Source {
 public:
 SmartSource(){internal=true;}
 bool can_handle(const std::string& uri)const override{return uri.rfind("sendspin://",0)==0;}
};
// Sendspin as the firmware meets it: it asks the player to start it when a stream starts (once per request), sets
// itself PLAYING when that request is delivered, ignores STOP (a pending start swallows it, and leaving the group
// does nothing unless a stream is running), and only goes IDLE when its stream ends.
class SendspinLike : public Source {
 public:
 bool pending=false; int busy=0;
 SendspinLike(){internal=true;}
 bool can_handle(const std::string& uri)const override{return uri.rfind("sendspin://",0)==0;}
 bool play_uri(const std::string& uri)override{pending=false;if(get_state()!=MediaSourceState::IDLE){++busy;return false;}uris.push_back(uri);++starts;set_state_(MediaSourceState::PLAYING);return true;}
 void stream_start(){if(!pending){pending=true;request_play_uri_("sendspin://current");}}
 void stream_end(){if(get_state()!=MediaSourceState::IDLE)set_state_(MediaSourceState::IDLE);}
};
struct Fixture {
 speaker_source::SpeakerSourceMediaPlayer player; speaker::Speaker speaker; Source source;
 Fixture(){player.set_speaker(0,&speaker);player.add_media_source(0,&source);player.set_volume_initial(.5);player.set_volume_min(0);player.set_volume_max(1);player.set_volume_increment(.05);player.setup();}
 void ticks(int n=10){while(n--)player.loop();}
 void command(MediaPlayerCommand c){player.make_call().set_command(c).perform();ticks();}
 void play(const std::string& name="rain"){player.make_call().set_media_url("hatch-library:///"+name+".wav").perform();ticks();}
 void pcm(const std::vector<uint8_t>& bytes){size_t n=0;while(n<bytes.size()){auto wrote=source.write_output(bytes.data()+n,bytes.size()-n,1,{});assert(wrote>0);n+=wrote;}}
};

#include "micro_wav/wav_decoder.h"
// Build a known 16-bit PCM WAV, not an approximation of a Hatch asset.
static std::vector<uint8_t> wav_fixture(int channels,std::vector<uint8_t>& pcm){
 std::vector<uint8_t> w;
 auto text=[&](const char* s){w.insert(w.end(),s,s+4);};
 auto u16=[&](uint16_t v){w.push_back(v);w.push_back(v>>8);};
 auto u32=[&](uint32_t v){for(int i=0;i<4;i++)w.push_back(v>>(i*8));};
 for(int i=0;i<5003*channels;i++){uint16_t v=static_cast<uint16_t>((i*7919)^0xa531);pcm.push_back(v);pcm.push_back(v>>8);}
 text("RIFF");u32(36+12+pcm.size());text("WAVE");
 text("JUNK");u32(3);w.insert(w.end(),{11,22,33,0});
 text("fmt ");u32(16);u16(1);u16(channels);u32(16000);u32(32000*channels);u16(channels*2);u16(16);
 text("data");u32(pcm.size());w.insert(w.end(),pcm.begin(),pcm.end());return w;
}
static void real_wav(Fixture& f,size_t chunk,int channels){
 std::vector<uint8_t> original;auto wav=wav_fixture(channels,original);
 micro_wav::WAVDecoder decoder;std::vector<uint8_t> expected;
 f.command(MEDIA_PLAYER_COMMAND_REPEAT_ONE);f.play("synthetic-pcm");
 for(int cycle=0;cycle<3;cycle++){
  decoder.reset();assert(!decoder.is_header_ready());size_t pos=0;bool header=false;int guard=0;
  while(pos<wav.size()){
   size_t end=std::min(wav.size(),pos+chunk);
   while(pos<end){
    uint8_t out[258];size_t consumed=0,samples=0;
    auto result=decoder.decode(wav.data()+pos,end-pos,out,sizeof(out),consumed,samples);
    assert(result>=0);assert(++guard<200000);pos+=consumed;
    if(result==micro_wav::WAV_DECODER_HEADER_READY){header=true;assert(decoder.get_channels()==channels);assert(decoder.get_sample_rate()==16000);assert(decoder.get_bits_per_sample()==16);assert(decoder.get_data_chunk_size()==original.size());}
    if(samples)f.pcm(std::vector<uint8_t>(out,out+samples*decoder.get_bytes_per_output_sample()));
    assert(consumed||samples); // A full fixture cannot stall.
   }
  }
  size_t consumed=0,samples=0;uint8_t out[258];assert(header);
  assert(decoder.decode(nullptr,0,out,sizeof(out),consumed,samples)==micro_wav::WAV_DECODER_END_OF_STREAM);
  assert(decoder.get_bytes_remaining()==0);
  expected.insert(expected.end(),original.begin(),original.end());
  assert(f.speaker.accepted==expected); // Every byte, including final short chunk, exactly once.
  f.speaker.drain();f.source.idle();f.ticks();assert(f.source.starts==cycle+2);
 }
}

// One pass of the WAV through a decoder that starts on the file afresh, the way a playback session does for
// each pass of a file on repeat. Returns the PCM it handed to the player; stops after `stop_after` file bytes.
static void wav_pass(Fixture& f,const std::vector<uint8_t>& wav,size_t chunk,size_t stop_after=SIZE_MAX){
 micro_wav::WAVDecoder decoder;size_t pos=0;int guard=0;const size_t limit=std::min(wav.size(),stop_after);
 while(pos<limit){
  size_t end=std::min(limit,pos+chunk);
  while(pos<end){
   uint8_t out[258];size_t consumed=0,samples=0;
   auto result=decoder.decode(wav.data()+pos,end-pos,out,sizeof(out),consumed,samples);
   assert(result>=0);assert(++guard<200000);pos+=consumed;
   if(samples)f.pcm(std::vector<uint8_t>(out,out+samples*decoder.get_bytes_per_output_sample()));
   assert(consumed||samples);
  }
 }
}
// A file on repeat played pass after pass by ONE session of the source: the source never leaves PLAYING, is never
// started again or sent a command between passes, and the speaker gets every pass's PCM exactly once, in order.
static void wav_one_session(Fixture& f,size_t chunk,int channels){
 std::vector<uint8_t> original;auto wav=wav_fixture(channels,original);std::vector<uint8_t> expected;
 f.command(MEDIA_PLAYER_COMMAND_REPEAT_ONE);f.play("synthetic-pcm");
 const size_t commands=f.source.commands.size();
 for(int pass=0;pass<6;pass++){
  wav_pass(f,wav,chunk);expected.insert(expected.end(),original.begin(),original.end());
  f.ticks();
  assert(f.speaker.accepted==expected);assert(f.source.starts==1);assert(f.source.stops==0);
  assert(f.source.commands.size()==commands);assert(f.player.state==MEDIA_PLAYER_STATE_PLAYING);
  if(pass%2)f.speaker.drain(); // the speaker running dry between two passes changes nothing
  f.ticks();assert(f.source.starts==1);assert(f.player.state==MEDIA_PLAYER_STATE_PLAYING);
 }
 // Repeat off: the pass that is playing is the last one.
 f.command(MEDIA_PLAYER_COMMAND_REPEAT_OFF);
 wav_pass(f,wav,chunk);expected.insert(expected.end(),original.begin(),original.end());
 f.source.idle();f.speaker.drain();f.ticks();
 assert(f.speaker.accepted==expected);assert(f.source.starts==1);assert(f.player.state==MEDIA_PLAYER_STATE_IDLE);
}
// Two passes by one session, then the source breaks off in the middle of the third (the card stops giving the
// file): what the player does is what it does for any source that fails on repeat, and nothing already played is
// played again.
static void wav_session_breaks(Fixture& f,size_t chunk,int channels){
 std::vector<uint8_t> original;auto wav=wav_fixture(channels,original);std::vector<uint8_t> expected;
 f.command(MEDIA_PLAYER_COMMAND_REPEAT_ONE);f.play("synthetic-pcm");
 for(int pass=0;pass<2;pass++){wav_pass(f,wav,chunk);expected.insert(expected.end(),original.begin(),original.end());}
 wav_pass(f,wav,chunk,wav.size()/2);
 const std::vector<uint8_t> heard=f.speaker.accepted;
 assert(heard.size()>expected.size()&&heard.size()<expected.size()+original.size());
 assert(std::equal(expected.begin(),expected.end(),heard.begin()));
 f.source.fail();f.ticks();f.speaker.drain();f.ticks(40);
 // The same as a source that was built anew for every pass and failed in one ("broke_off_repeat").
 Fixture g;g.command(MEDIA_PLAYER_COMMAND_REPEAT_ONE);g.play("synthetic-pcm");g.pcm({1,2,3,4});g.source.fail();g.ticks();g.speaker.drain();g.ticks(40);
 assert(f.source.starts==g.source.starts);assert(f.player.state==g.player.state);
 assert(f.speaker.accepted==heard); // nothing more reached the speaker
}

int main(int argc,char** argv){assert(argc>=2);std::string mode=argv[1];Fixture f;
 const std::vector<uint8_t> pcm{1,2,3,4,5,6,7,8,9,10,11,12,13,14};
 if(mode=="wav"){assert(argc==4);real_wav(f,std::stoul(argv[2]),std::stoi(argv[3]));
 }else if(mode=="wav_one_session"){assert(argc==4);wav_one_session(f,std::stoul(argv[2]),std::stoi(argv[3]));
 }else if(mode=="wav_session_breaks"){assert(argc==4);wav_session_breaks(f,std::stoul(argv[2]),std::stoi(argv[3]));
 }else if(mode=="eof_repeat"){
  f.command(MEDIA_PLAYER_COMMAND_REPEAT_ONE);f.play();
  std::vector<uint8_t> expected;
  for(int i=0;i<4;i++){
   f.pcm(pcm);expected.insert(expected.end(),pcm.begin(),pcm.end());f.source.idle();
   f.ticks();assert(f.source.starts==i+1); // Do not restart until speaker drains.
   f.speaker.drain();f.ticks();assert(f.source.starts==i+2);
   assert(f.player.state==MEDIA_PLAYER_STATE_PLAYING);
  }
  assert(f.speaker.accepted==expected);assert(f.source.played==0); // IDLE detaches source before the speaker tail drains.assert(f.source.uris.size()==5);
 }else if(mode=="no_sound_repeat"){
  // Repeat one, and the item plays nothing (a file that is not there): not started again at once, but after a pause.
  f.command(MEDIA_PLAYER_COMMAND_REPEAT_ONE);f.play();assert(f.source.starts==1);
  f.source.idle();f.speaker.drain();f.ticks();
  assert(f.source.starts==1);
  const uint32_t id=speaker_source::PIPELINE_TIMEOUT_IDS[0];assert(f.player.timers.count(id)==1);
  {auto fire=f.player.timers[id];f.player.timers.erase(id);fire();f.ticks();}
  assert(f.source.starts==2);
  // It plays this time: at its end it is started again at once, as before.
  f.pcm(pcm);f.source.idle();f.speaker.drain();f.ticks();assert(f.source.starts==3);
  // A new sound meanwhile takes the place of a pause that is still to come.
  f.source.idle();f.speaker.drain();f.ticks();assert(f.player.timers.count(id)==1);
  f.play("ocean");assert(f.player.timers.count(id)==0&&f.source.uris.back()=="hatch-library:///ocean.wav");
 }else if(mode=="broke_off_repeat"){
  // Repeat one, and the item is heard for a while and then breaks off (the card stopped answering, a download was
  // given up): the source says ERROR, then IDLE. Not started over at once as if it had ended, but after the pause.
  f.command(MEDIA_PLAYER_COMMAND_REPEAT_ONE);f.play();f.pcm(pcm);assert(f.source.starts==1);
  f.source.fail();f.speaker.drain();f.ticks();
  assert(f.source.starts==1&&f.player.state==MEDIA_PLAYER_STATE_IDLE);   // quiet meanwhile: a wake alarm's own check sees silence
  const uint32_t id=speaker_source::PIPELINE_TIMEOUT_IDS[0];assert(f.player.timers.count(id)==1);
  {auto fire=f.player.timers[id];f.player.timers.erase(id);fire();f.ticks();}
  assert(f.source.starts==2&&f.source.uris.back()=="hatch-library:///rain.wav"&&f.player.state==MEDIA_PLAYER_STATE_PLAYING);
  // It plays to its end this time: started again at once, as any repeated sound.
  f.pcm(pcm);f.source.idle();f.speaker.drain();f.ticks();assert(f.source.starts==3&&f.player.timers.count(id)==0);
  // Without repeat a sound that broke off is simply over.
  f.command(MEDIA_PLAYER_COMMAND_REPEAT_OFF);f.pcm(pcm);f.source.fail();f.speaker.drain();f.ticks();
  assert(f.source.starts==3&&f.player.timers.count(id)==0&&f.player.state==MEDIA_PLAYER_STATE_IDLE);
 }else if(mode=="repeat_flags"){
  Source other,smart;smart.internal=true;f.player.add_media_source(0,&other);f.player.add_media_source(0,&smart);
  f.command(MEDIA_PLAYER_COMMAND_REPEAT_ONE);assert(f.source.repeats&&other.repeats&&smart.commands.empty());
  f.play();f.command(MEDIA_PLAYER_COMMAND_REPEAT_OFF);assert(!f.source.repeats&&!other.repeats);
  f.pcm(pcm);f.speaker.drain();f.source.idle();f.ticks();assert(f.source.starts==1);assert(f.player.state==MEDIA_PLAYER_STATE_IDLE);
  f.command(MEDIA_PLAYER_COMMAND_REPEAT_ONE);f.command(MEDIA_PLAYER_COMMAND_REPEAT_ALL);assert(!f.source.repeats);
 }else if(mode=="smart_to_stock"||mode=="idle_smart_to_stock"){
  Source smart;smart.internal=true;f.player.add_media_source(0,&smart);
  // Sendspin can become active independently of the player's local playlist.
  smart.play_uri("sendspin://session");
  if(mode=="idle_smart_to_stock")smart.idle();
  // Stock Sound queues REPEAT_ONE and then its URI, without a loop() between calls.
  f.player.make_call().set_command(MEDIA_PLAYER_COMMAND_REPEAT_ONE).perform();
  f.player.make_call().set_media_url("hatch-library:///rain.wav").perform();
  f.ticks();if(mode=="smart_to_stock")assert(smart.stop_pending);smart.idle();f.ticks();
  assert(f.source.starts==1);assert(f.source.repeats);
  if(mode=="smart_to_stock") {
   assert(std::find(smart.commands.begin(),smart.commands.end(),MediaSourceCommand::REPEAT_ONE)!=smart.commands.end());
   assert(smart.stops==1);
  }
  f.pcm(pcm);f.source.idle();f.speaker.drain();f.ticks();assert(f.source.starts==2);   // a file that played loops at once
 }else if(mode=="pending_smart_to_stock"||mode=="pending_stock_reselection"){
  SmartSource smart;f.player.add_media_source(0,&smart);
  smart.play_uri("sendspin://session");
  // A pending Sendspin start may request its own URI while it already owns playback.
  const bool self_start=mode=="pending_smart_to_stock";
  f.player.make_call().set_media_url(self_start?"sendspin://current":"hatch-library:///rain.wav").perform();
  f.ticks();assert(smart.stop_pending&&smart.stops==1);
  assert(smart.get_state()==MediaSourceState::PLAYING&&f.source.starts==0);
  // A stock selection disconnects Sendspin before submitting its replacement URI.
  // Do not give the orchestrator a loop between disconnect and replacement.
  smart.idle();
  const std::string selected="hatch-library:///ocean.wav";
  f.player.make_call().set_command(MEDIA_PLAYER_COMMAND_REPEAT_ONE).perform();
  f.player.make_call().set_media_url(selected).perform();
  f.ticks(100);
  assert(smart.starts==1); // The stale self-request must not reclaim playback.
  assert(f.source.starts==1&&f.source.uris.back()==selected); // No obsolete rain start either.
  assert(f.source.repeats);
  f.pcm(pcm);assert(f.speaker.accepted==pcm);
  f.command(MEDIA_PLAYER_COMMAND_PAUSE);
  assert(!f.source.commands.empty()&&f.source.commands.back()==MediaSourceCommand::PAUSE);
 }else if(mode=="stop_pending_smart"){
  SmartSource smart;f.player.add_media_source(0,&smart);
  smart.play_uri("sendspin://session");
  f.player.make_call().set_media_url("sendspin://current").perform();
  f.ticks();assert(smart.stop_pending&&smart.stops==1&&f.source.starts==0);
  // Stock None disconnects, then requests STOP rather than a replacement URI.
  smart.idle();
  f.command(MEDIA_PLAYER_COMMAND_STOP);f.ticks(100);
  assert(smart.starts==1&&f.source.starts==0);
  assert(f.player.state==MEDIA_PLAYER_STATE_IDLE);
 }else if(mode=="sendspin_restart_mid_stream"){
  // A stream that restarts while it is playing must not leave a start queued for after it has ended, and the
  // pipeline's repeat (REPEAT_ONE is the Hatch's normal state, so local files loop) must not replay an ended stream.
  SendspinLike smart;f.player.add_media_source(0,&smart);
  f.command(MEDIA_PLAYER_COMMAND_REPEAT_ONE);
  smart.stream_start();f.ticks();
  assert(smart.starts==1&&smart.get_state()==MediaSourceState::PLAYING&&f.player.state==MEDIA_PLAYER_STATE_PLAYING);
  smart.stream_start();f.ticks();
  assert(smart.stops==0&&!smart.pending&&smart.busy==1&&smart.starts==1); // handed back, not queued; nothing stopped
  assert(f.speaker.stops==0&&f.player.timers.count(speaker_source::STOP_TIMEOUT_IDS[0])==0);
  smart.stream_end();f.ticks(100);
  assert(smart.starts==1&&smart.get_state()==MediaSourceState::IDLE&&f.player.state==MEDIA_PLAYER_STATE_IDLE);
  f.play();assert(f.source.starts==1&&f.player.state==MEDIA_PLAYER_STATE_PLAYING); // a local sound starts at once
  f.pcm(pcm);f.source.idle();f.speaker.drain();f.ticks(100);assert(f.source.starts==2); // and a local file still loops
  // The next stream takes over from the local sound and ends cleanly as well.
  smart.stream_start();f.ticks();assert(f.source.stops==1);f.source.idle();f.ticks(100);
  assert(smart.starts==2&&f.source.starts==2&&f.player.state==MEDIA_PLAYER_STATE_PLAYING);
  smart.stream_end();f.ticks(100);assert(smart.starts==2&&f.source.starts==2&&f.player.state==MEDIA_PLAYER_STATE_IDLE);
 }else if(mode=="stuck_source_released"||mode=="stuck_source_stop"){
  // A source that will not stop cannot hold the speaker: after the timeout a local sound plays, or STOP ends IDLE.
  SendspinLike smart;f.player.add_media_source(0,&smart);
  smart.stream_start();f.ticks();assert(f.player.state==MEDIA_PLAYER_STATE_PLAYING);
  const auto id=speaker_source::STOP_TIMEOUT_IDS[0];
  if(mode=="stuck_source_stop"){
   f.command(MEDIA_PLAYER_COMMAND_STOP);f.ticks(100);
   assert(smart.stops==1&&f.player.state==MEDIA_PLAYER_STATE_PLAYING&&f.player.timers.count(id)==1); // still waiting
   auto fire=f.player.timers[id];f.player.timers.erase(id);fire();f.ticks();
   assert(f.player.state==MEDIA_PLAYER_STATE_IDLE&&smart.get_state()==MediaSourceState::PLAYING);
   f.play();assert(f.source.starts==1&&f.player.state==MEDIA_PLAYER_STATE_PLAYING); // and local sounds work
  }else{
   f.player.make_call().set_command(MEDIA_PLAYER_COMMAND_REPEAT_ONE).perform();
   f.player.make_call().set_media_url("hatch-library:///rain.wav").perform();f.ticks(100);
   assert(smart.stops==1&&f.source.starts==0&&f.player.timers.count(id)==1); // waiting for it to stop
   auto fire=f.player.timers[id];f.player.timers.erase(id);fire();f.ticks();
   assert(f.source.starts==1&&f.source.uris.back()=="hatch-library:///rain.wav"&&f.player.state==MEDIA_PLAYER_STATE_PLAYING);
   f.pcm(pcm);assert(f.speaker.accepted==pcm); // the local sound is what the speaker gets
   // The released source ending later changes nothing for the local sound.
   const int local=f.source.starts;smart.stream_end();f.ticks(100);
   assert(f.source.starts==local&&f.source.get_state()==MediaSourceState::PLAYING&&f.player.state==MEDIA_PLAYER_STATE_PLAYING);
  }
 }else if(mode=="released_source_new_stream"){
  // A released source that gets a new stream takes the pipeline back and ends cleanly.
  SendspinLike smart;f.player.add_media_source(0,&smart);
  smart.stream_start();f.ticks();
  f.command(MEDIA_PLAYER_COMMAND_STOP);
  const auto id=speaker_source::STOP_TIMEOUT_IDS[0];
  auto fire=f.player.timers[id];f.player.timers.erase(id);fire();f.ticks();
  assert(f.player.state==MEDIA_PLAYER_STATE_IDLE&&smart.get_state()==MediaSourceState::PLAYING);
  smart.stream_start();f.ticks(100);
  assert(!smart.pending&&smart.starts==1&&f.player.state==MEDIA_PLAYER_STATE_PLAYING);
  smart.stream_end();f.ticks(100);
  assert(f.player.state==MEDIA_PLAYER_STATE_IDLE&&smart.get_state()==MediaSourceState::IDLE);
  f.play();assert(f.source.starts==1);
 }else if(mode=="slow_simple_source"){
  // A plain file source that is slow to stop is never released early: the next file waits for it, as before.
  f.play("rain");assert(f.source.starts==1);
  f.player.make_call().set_media_url("hatch-library:///ocean.wav").perform();f.ticks(100);
  const auto id=speaker_source::STOP_TIMEOUT_IDS[0];
  assert(f.source.stops==1&&f.source.starts==1&&f.player.timers.count(id)==1);
  auto fire=f.player.timers[id];f.player.timers.erase(id);fire();f.ticks(100);
  assert(f.source.starts==1); // still waiting
  f.source.idle();f.ticks(100);assert(f.source.starts==2&&f.source.uris.back()=="hatch-library:///ocean.wav");
 }else if(mode=="loudness_trim"){
  // The original firmware's volume: each sample times the volume squared times a share for the file (0.50; 0.64 for a
  // stereo WAV; less again for four of its own files). The speaker is given that gain as 1 + dB/49. The volume shown
  // and stored does not change.
  auto url=[&](const char* u){f.player.make_call().set_media_url(u).perform();f.ticks();};
  auto close=[](float a,float b){return std::fabs(a-b)<1e-4f;};
  auto law=[](float v,float share){return v<=0?0.0f:std::min(1.0f,std::max(0.001f,1.0f+20.0f*std::log10(v*v*share)/49.0f));};
  // Full volume is 6 dB below full scale, half 18 dB, a tenth 46 dB.
  assert(close(law(1,.5f),1-6.0206f/49)&&close(law(.5f,.5f),1-18.0618f/49)&&close(law(.1f,.5f),1-46.0206f/49));
  f.player.make_call().set_volume(.5f).perform();f.ticks();assert(close(f.speaker.volume,law(.5f,.5f)));
  url("hatch-library:///Rest_Sounds/wav/007_rain16.wav");assert(close(f.speaker.volume,law(.5f,.5f))&&close(f.player.volume,.5f));
  f.source.idle();f.ticks();url("hatch-library:///Rest_Sounds/wav/003_pinknoise16.wav");
  assert(close(f.speaker.volume,law(.5f,.25f))&&close(f.player.volume,.5f));   // pink noise: half of the usual share
  f.player.make_call().set_volume(.8f).perform();f.ticks();assert(close(f.speaker.volume,law(.8f,.25f))&&close(f.player.volume,.8f));
  f.player.make_call().set_volume(.05f).perform();f.ticks();assert(close(f.speaker.volume,.001f)&&!f.speaker.muted); // very quiet, not off
  f.player.make_call().set_volume(0).perform();f.ticks();assert(f.speaker.volume==0&&f.speaker.muted);
  f.player.make_call().set_volume(.5f).perform();f.ticks();
  // The loudest setting: whatever asks for more gets that much (a call, the volume-up command, a source such as a
  // phone's volume through Spotify), a volume above a new limit comes down to it at once, levels below it are what
  // they were, and it is kept through a restart.
  assert(f.player.volume_limit()==1.0f);
  f.player.set_volume_limit(.4f);assert(close(f.player.volume,.4f)&&close(f.speaker.volume,law(.4f,.25f)));
  f.player.make_call().set_volume(.9f).perform();f.ticks();assert(close(f.player.volume,.4f)&&close(f.speaker.volume,law(.4f,.25f)));
  f.player.make_call().set_volume(.3f).perform();f.ticks();assert(close(f.player.volume,.3f)&&close(f.speaker.volume,law(.3f,.25f)));
  for(int i=0;i<10;i++)f.command(MEDIA_PLAYER_COMMAND_VOLUME_UP);assert(close(f.player.volume,.4f));
  f.player.set_volume_limit(.02f);assert(close(f.player.volume_limit(),.1f)&&close(f.player.volume,.1f));   // never so low that it cannot be heard
  f.player.set_volume_limit(7.0f);assert(f.player.volume_limit()==1.0f&&close(f.player.volume,.1f));        // lifting it changes nothing by itself
  f.player.set_volume_limit(.6f);
  {Fixture again;assert(close(again.player.volume_limit(),.6f));again.player.make_call().set_volume(1.0f).perform();again.ticks();assert(close(again.player.volume,.6f));}
  f.player.set_volume_limit(1.0f);
  {Fixture again;assert(again.player.volume_limit()==1.0f);}
  f.player.make_call().set_volume(.5f).perform();f.ticks();
  f.source.idle();f.ticks();url("hatch-library:///Rest_Sounds/wav/001_heartbeat.wav");assert(close(f.speaker.volume,law(.5f,.5f*.55f)));
  f.source.idle();f.ticks();url("hatch-library:///Rest_Sounds/wav/004_dryerclothes16.wav");assert(close(f.speaker.volume,law(.5f,.5f*.7f)));
  f.source.idle();f.ticks();url("hatch-library:///Sleep_Sounds/Thunderstorm_20210412.wav");assert(close(f.speaker.volume,law(.5f,.5f*.7f)));
  f.source.idle();f.ticks();url("hatch-library:///Sleep_Sounds/Thunderstorm_Wind_20210412.wav");assert(close(f.speaker.volume,law(.5f,.5f))); // a different file
  // A stereo WAV is played at the higher share once its first sound has left; a stereo MP3 is not.
  audio::AudioStreamInfo stereo;stereo.channels=2;
  f.speaker.capacity=640;std::vector<uint8_t> quiet(64,0);
  f.source.idle();f.ticks();url("hatch-library:///Sleep_Sounds/Crashing_Ocean_Waves_20210412.WAV");
  assert(close(f.speaker.volume,law(.5f,.5f)));
  f.source.write_output(quiet.data(),quiet.size(),1,stereo);f.ticks();assert(close(f.speaker.volume,law(.5f,.64f)));
  f.player.make_call().set_volume(.3f).perform();f.ticks();assert(close(f.speaker.volume,law(.3f,.64f)));
  f.player.make_call().set_volume(.5f).perform();f.ticks();
  f.speaker.drain();f.source.idle();f.ticks();url("hatch-library:///Downloaded/BeRIOTYukiTTR_20220608.mp3");
  assert(close(f.speaker.volume,law(.5f,.5f)));
  f.source.write_output(quiet.data(),quiet.size(),1,stereo);f.ticks();assert(close(f.speaker.volume,law(.5f,.5f)));
  f.speaker.drain();f.source.idle();f.ticks();url("hatch-library:///Sleep_Sounds/Thunderstorm_20210412.wav");
  f.source.write_output(quiet.data(),quiet.size(),1,stereo);f.ticks();assert(close(f.speaker.volume,law(.5f,.64f*.7f)));
  // A mono WAV after a stereo one is back at the usual share.
  f.speaker.drain();f.source.idle();f.ticks();url("hatch-library:///Rest_Sounds/wav/007_rain16.wav");
  assert(close(f.speaker.volume,law(.5f,.5f)));
  f.source.write_output(quiet.data(),quiet.size(),1,{});f.ticks();assert(close(f.speaker.volume,law(.5f,.5f)));
  f.speaker.drain();
  // Starting a trimmed file does not undo a mute.
  f.source.idle();f.ticks();f.command(MEDIA_PLAYER_COMMAND_MUTE);assert(f.speaker.muted);
  url("hatch-library:///Rest_Sounds/wav/003_pinknoise16.wav");assert(f.speaker.muted&&close(f.speaker.volume,law(.5f,.25f)));
  f.command(MEDIA_PLAYER_COMMAND_UNMUTE);assert(!f.speaker.muted);
  // A stream after a trimmed file is not trimmed.
  SendspinLike smart;f.player.add_media_source(0,&smart);
  smart.stream_start();f.ticks();f.source.idle();f.ticks(100);assert(smart.starts==1&&close(f.speaker.volume,law(.5f,.5f)));
 }else if(mode=="audio_level"){
  // The level follows what is leaving the speaker, not what was just handed to it: audio queued behind 100 ms of
  // silence shows up 100 ms later. Steady sound settles a little above mid-way (audio_level.h), silence returns to
  // zero, volume does not matter.
  f.speaker.capacity=640;f.play();
  auto block=[&](int16_t amplitude){std::vector<uint8_t> b;for(int i=0;i<320;i++){int16_t v=(i&1)?amplitude:-amplitude;b.push_back(uint8_t(v));b.push_back(uint8_t(uint16_t(v)>>8));}
   size_t n=0;while(n<b.size()){auto w=f.source.write_output(b.data()+n,b.size()-n,1,{});assert(w>0);n+=w;}};
  auto at=[&](uint32_t ms){test_ms=ms;f.ticks(2);return f.player.get_audio_level();};
  test_ms=1000;f.ticks(2);assert(f.player.get_audio_level()==0&&!f.player.audio_flowing());
  for(int i=0;i<5;i++)block(0);            // 100 ms of silence, still inside the speaker
  assert(!f.player.audio_flowing());       // handed over, not yet played out
  for(int i=0;i<5;i++)block(20000);        // then 100 ms of loud audio
  assert(at(1050)==0);                     // the loud part has been handed over, but is not audible yet
  assert(at(1130)>0.9f);                   // now it is: an accent after silence is a full swing
  assert(f.player.audio_flowing());
  const float volume_independent=at(1150);f.player.make_call().set_volume(.1f).perform();assert(at(1160)==volume_independent||at(1160)>0.5f);
  f.speaker.drain();
  for(uint32_t t=1200;t<6000;t+=20){f.speaker.drain();block(20000);at(t);}   // steady sound for a few seconds
  const float steady=f.player.get_audio_level();assert(steady>0.5f&&steady<0.8f);
  f.speaker.drain();
  at(6000);assert(f.player.audio_flowing());   // the last of it is still playing out
  for(uint32_t t=6000;t<6600;t+=20)at(t);  // nothing more arrives
  assert(f.player.get_audio_level()==0&&!f.player.audio_flowing());
  // About 49 days later the millisecond counter comes round to the same numbers: still nothing is playing.
  for(uint32_t t=5900;t<6600;t+=20){at(t);assert(!f.player.audio_flowing());}
  // An accent over the steady level swings up; a dip swings down.
  for(uint32_t t=7000;t<9000;t+=20){f.speaker.drain();block(8000);at(t);}
  assert(f.player.audio_flowing());
  const float base=f.player.get_audio_level();
  f.speaker.drain();block(24000);const float accent=at(9020);assert(accent>base+0.3f);
  for(uint32_t t=9040;t<9400;t+=20){f.speaker.drain();block(1500);at(t);}
  assert(f.player.get_audio_level()<base-0.2f);
 }else if(mode=="audio_level_pieces"){
  // Sound handed over 6 ms at a time (as an MP3 at 48 kHz is), 800 ms of it waiting in the speaker: there is still
  // one reading for every 20 ms, each when its sound is out, so the level is there all the way through. (A reading
  // for every piece filled the store, the oldest were lost, and the light was told nothing.)
  f.speaker.capacity=200;f.play();
  std::vector<uint8_t> b;for(int i=0;i<12800;i++){int16_t v=(i&1)?12000:-12000;b.push_back(uint8_t(v));b.push_back(uint8_t(uint16_t(v)>>8));}
  test_ms=1000;f.ticks(2);
  size_t n=0;while(n<b.size()){auto w=f.source.write_output(b.data()+n,b.size()-n,1,{});assert(w>0&&w<=200);n+=w;}
  int heard=0;
  for(uint32_t t=1040;t<=1800;t+=20){test_ms=t;f.ticks(2);if(f.player.audio_flowing()&&f.player.get_audio_level()>0)heard++;}
  assert(heard>=36);
  test_ms=2400;f.ticks(2);assert(!f.player.audio_flowing());
 }else if(mode=="replace_idle_before_loop"){
  f.command(MEDIA_PLAYER_COMMAND_REPEAT_OFF);f.play();f.pcm(pcm);
  f.player.make_call().set_media_url("hatch-library:///ocean.wav").perform();
  // A source task can complete STOP before the main loop handles PLAY_URI.
  assert(f.source.stop_pending&&f.source.stops==1);
  assert(f.speaker.stops==1&&f.speaker.queued.empty());
  f.source.idle();f.ticks(100);
  assert(f.source.starts==2&&f.source.uris.back()=="hatch-library:///ocean.wav");
  assert(f.source.stops==1&&f.speaker.stops==1); // Never send a second STOP.
  f.pcm({21,22,23,24});assert((f.speaker.queued==std::vector<uint8_t>{21,22,23,24}));
 }else if(mode=="replace_preserves_other_pipeline"){
  speaker::Speaker announcement_speaker;Source announcement;
  f.player.set_speaker(1,&announcement_speaker);f.player.add_media_source(1,&announcement);
  f.player.make_call().set_announcement(true).set_media_url("hatch-library:///announcement.wav").perform();
  f.player.make_call().set_announcement(true).set_command(MEDIA_PLAYER_COMMAND_REPEAT_ONE).perform();
  f.player.make_call().set_command(MEDIA_PLAYER_COMMAND_REPEAT_ONE).perform();
  f.player.make_call().set_media_url("hatch-library:///rain.wav").perform();
  // Only the media pipeline's pending selection is superseded.
  f.player.make_call().set_media_url("hatch-library:///ocean.wav").perform();
  f.ticks();
  assert(announcement.starts==1&&announcement.uris.back()=="hatch-library:///announcement.wav");
  assert(f.source.starts==1&&f.source.uris.back()=="hatch-library:///ocean.wav");
  assert(announcement.repeats&&f.source.repeats); // Queued SEND_COMMAND survives for both pipelines.
 }else if(mode=="stop"){
  f.command(MEDIA_PLAYER_COMMAND_REPEAT_ONE);f.play();f.pcm(pcm);f.command(MEDIA_PLAYER_COMMAND_STOP);
  assert(f.source.stop_pending);f.source.idle();f.speaker.drain();f.ticks(100);assert(f.source.starts==1);assert(f.player.state==MEDIA_PLAYER_STATE_IDLE);
 }else if(mode=="replace"){
  f.command(MEDIA_PLAYER_COMMAND_REPEAT_ONE);f.play();f.pcm(pcm);
  f.player.make_call().set_media_url("hatch-library:///ocean.wav").perform();f.ticks();
  assert(f.source.stops==1);assert(f.speaker.stops==1);assert(f.speaker.queued.empty());assert(f.source.starts==1);
  // Late writes from a stopping source cannot add PCM after the IDLE callback.
  f.source.idle();assert(f.source.write_output(pcm.data(),pcm.size(),1,{})==0);
  f.ticks();assert(f.source.starts==2);assert(f.source.uris.back()=="hatch-library:///ocean.wav");
  f.pcm({21,22,23,24});assert((f.speaker.queued==std::vector<uint8_t>{21,22,23,24}));
  f.speaker.drain();f.source.idle();f.ticks();assert(f.source.starts==3);assert(f.source.uris.back()=="hatch-library:///ocean.wav");
 }else if(mode=="volume"){
  f.command(MEDIA_PLAYER_COMMAND_REPEAT_ONE);f.play();f.pcm(pcm);auto queue=f.speaker.queued;
  f.player.make_call().set_volume(0).perform();assert(f.speaker.volume==0&&f.speaker.muted&&f.player.is_muted());
  // (What the speaker is given follows the original firmware's volume law: see the loudness_trim mode.)
  auto law=[](float v){return 1.0f+20.0f*std::log10(v*v*.5f)/49.0f;};
  f.player.make_call().set_volume(.7).perform();assert(std::abs(f.speaker.volume-law(.7f))<.0001f&&!f.speaker.muted);
  f.command(MEDIA_PLAYER_COMMAND_VOLUME_UP);assert(std::abs(f.speaker.volume-law(.75f))<.0001f&&std::abs(f.player.volume-.75f)<.00001f);
  f.command(MEDIA_PLAYER_COMMAND_MUTE);assert(f.speaker.muted);f.command(MEDIA_PLAYER_COMMAND_UNMUTE);assert(!f.speaker.muted);
  for(int i=0;i<20;i++)f.command(MEDIA_PLAYER_COMMAND_VOLUME_UP);assert(f.player.volume==1&&std::abs(f.speaker.volume-law(1.0f))<.0001f);
  for(int i=0;i<20;i++)f.command(MEDIA_PLAYER_COMMAND_VOLUME_DOWN);assert(f.speaker.volume==0&&f.speaker.muted);
  assert(f.source.starts==1&&f.source.repeats&&f.speaker.queued==queue&&f.source.stops==0);
  f.speaker.drain();f.source.idle();f.ticks();assert(f.source.starts==2&&f.source.repeats);
 }else if(mode=="repeat_all"){
  f.command(MEDIA_PLAYER_COMMAND_REPEAT_ALL);f.play();f.player.make_call().set_media_url("hatch-library:///ocean.wav").set_command(MEDIA_PLAYER_COMMAND_ENQUEUE).perform();f.ticks();
  f.source.idle();f.ticks();assert(f.source.uris.back()=="hatch-library:///ocean.wav");f.source.idle();f.ticks();assert(f.source.uris.back()=="hatch-library:///rain.wav");assert(f.source.starts==3);
 }else return 2;
 std::cout<<mode<<" passed\n";
}
