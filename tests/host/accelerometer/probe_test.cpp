#include "hatch_accelerometer.h"
#include <cassert>
using namespace esphome;
int main() {
 hatch_accelerometer::HatchAccelerometer probe;
 probe.update();
 hatch_expander::HatchExpander bus;
 probe.set_expander(&bus); probe.update(); assert(bus.writes.empty());
 using Row=std::tuple<int,int,int>;
 assert(bus.calls.size()==3);
 assert(bus.calls[0]==Row(0x27,1,1)); assert(bus.calls[1]==Row(0x26,-1,0)); assert(bus.calls[2]==Row(0x62,-1,0));
 bus.calls.clear(); bus.at62=true; probe.update();
 assert(bus.calls.size()==4); assert(bus.calls[3]==Row(0x62,0x11,1));
 // Initialization disabled by default; explicit opt-in still checks ID before writes.
 hatch_accelerometer::HatchAccelerometer sensor;
 sensor::Sensor x,y,z,angle; binary_sensor::BinarySensor upright,tilted;
 sensor.set_expander(&bus); sensor.set_allow_initialization(true);
 sensor.set_acceleration_x(&x); sensor.set_acceleration_y(&y); sensor.set_acceleration_z(&z);
 sensor.set_tilt_angle(&angle); sensor.set_upright(&upright); sensor.set_not_upright(&tilted);
 bus.id=0x12; sensor.update(); assert(bus.writes.empty()); assert(!sensor.valid());
 bus.id=0x13; sensor.update(); assert(bus.writes.size()==2); assert(!sensor.valid());
 using Write=std::tuple<int,int,std::vector<uint8_t>>;
 assert(bus.writes[0]==Write(0x27,0,{0x24}));
 assert(bus.writes[1]==Write(0x27,0xf,{0,3,6}));
 sensor.update(); assert(sensor.valid()); assert(z.state==-1.0f); assert(angle.state==0); assert(upright.state && !tilted.state);
 bus.raw={0,0x40,0,0,0,0}; sensor.update(); assert(angle.state==90); assert(!upright.state && tilted.state);
 bus.raw={0,0,0,0,0,0x40}; sensor.update(); assert(std::fabs(angle.state-180)<0.001f);
 bus.raw={0,0,0,0,0,0}; sensor.update(); assert(std::isnan(angle.state));
 bus.fail=true; sensor.update(); assert(!sensor.valid()); assert(std::isnan(z.state)); assert(!upright.valid && !tilted.valid);
 bus.fail=false;
 // Exact stock threshold and division rounding, including negative partial counts.
 uint8_t boundary[]={0,0,0,0,4,0xe0}; // -8188 /4 = -2047
 auto sample=hatch_accelerometer::decode_da213(boundary); assert(!sample.upright());
 boundary[4]=0; sample=hatch_accelerometer::decode_da213(boundary); assert(sample.upright());
 boundary[4]=0xff; boundary[5]=0xff; sample=hatch_accelerometer::decode_da213(boundary); assert(sample.counts[2]==0);
 bus.calls.clear(); probe.on_shutdown(); probe.update(); assert(bus.calls.empty());
 // Hardware 8.0.1: nothing at 0x27, an MSA311 with the same ID at 0x62. Configuration only, no reset, and
 // Z is positive sitting normally (bytes as read from a unit on its charging base).
 hatch_expander::HatchExpander second; second.at27=false; second.at62=true; second.raw={0xa0,0x00,0x60,0x02,0x00,0x43};
 hatch_accelerometer::HatchAccelerometer msa;
 sensor::Sensor mx,my,mz,mangle; binary_sensor::BinarySensor mup,mtilted;
 msa.set_expander(&second); msa.set_allow_initialization(true);
 msa.set_acceleration_x(&mx); msa.set_acceleration_y(&my); msa.set_acceleration_z(&mz);
 msa.set_tilt_angle(&mangle); msa.set_upright(&mup); msa.set_not_upright(&mtilted);
 msa.update(); assert(!msa.valid());
 assert(second.calls.size()==2); assert(second.calls[0]==Row(0x27,1,1)); assert(second.calls[1]==Row(0x62,1,1));
 assert(second.writes.size()==1); assert(second.writes[0]==Write(0x62,0xf,{0,3,0x14}));
 msa.update(); assert(msa.valid()); assert(second.calls.back()==Row(0x62,2,6)); assert(second.writes.size()==1);
 assert(mz.state==1.046875f); assert(mangle.state>0 && mangle.state<3); assert(mup.state && !mtilted.state); assert(msa.is_upright());
 second.raw={0,0x40,0,0,0,0}; msa.update(); assert(mangle.state==90); assert(!mup.state && mtilted.state);
 second.raw={0,0,0,0,0,0xc0}; msa.update(); assert(std::fabs(mangle.state-180)<0.001f); assert(!msa.is_upright());
 second.raw={0,0,0,0,0xfc,0x1f}; msa.update(); assert(!mup.state);  // 8188 / 4 = 2047: the threshold itself is not upright
 second.raw={0,0,0,0,0x00,0x20}; msa.update(); assert(mup.state);
 second.fail=true; msa.update(); assert(!msa.valid()); assert(std::isnan(mz.state)); assert(!mup.valid);
 // A wrong ID at 0x62, or nothing at either address: no writes at all.
 hatch_expander::HatchExpander wrong; wrong.at27=false; wrong.at62=true; wrong.id=0x12;
 hatch_accelerometer::HatchAccelerometer other; other.set_expander(&wrong); other.set_allow_initialization(true);
 other.update(); other.update(); assert(wrong.writes.empty()); assert(!other.valid()); assert(other.is_upright()==false);
 hatch_expander::HatchExpander nothing; nothing.at27=false;
 hatch_accelerometer::HatchAccelerometer none; none.set_expander(&nothing); none.set_allow_initialization(true);
 none.update(); assert(nothing.writes.empty()); assert(!none.valid()); assert(nothing.calls.size()==2);
 // A DA213 board never touches 0x62.
 for (const auto &call : bus.calls) assert(std::get<0>(call)!=0x62);
 // ---- A shake -------------------------------------------------------------------------------------------------
 using hatch_accelerometer::Acceleration; using hatch_accelerometer::ShakeDetector;
 const int G=4096;
 const Acceleration rest{{0,0,(int16_t)-G}};
 const auto at=[&](float x,float y,float z){ return Acceleration{{(int16_t)(x*G),(int16_t)(y*G),(int16_t)(z*G)}}; };
 {
  // At rest, tilted, lying on its side: never.
  ShakeDetector d; uint32_t now=0;
  for (int i=0;i<40;i++) assert(!d.feed(rest,now+=140));
  for (int i=0;i<40;i++) assert(!d.feed(at(0.5f,0,-0.87f),now+=140));
  assert(d.hard()==0);
  // Tipped over: the pull turns by a right angle between two readings, once.
  assert(!d.feed(at(1,0,0),now+=140)); assert(d.hard()==1);
  for (int i=0;i<20;i++) assert(!d.feed(at(1,0,0),now+=140));
  assert(d.hard()==0);
  // One knock, and a few in a row (set down hard, dropped on a bed): hard readings, not a shake.
  assert(!d.feed(at(0.3f,0,1.2f),now+=140)); assert(!d.feed(at(1,0,0),now+=140));
  for (int i=0;i<10;i++) assert(!d.feed(at(1,0,0),now+=140));
  for (int i=0;i<3;i++) assert(!d.feed(at(i%2?1.6f:-1.6f,0,-1),now+=140));   // three, and coming to rest is a fourth
  for (int i=0;i<10;i++) assert(!d.feed(at(0,0,-1),now+=140));
  // Carried about while walking: a quarter of a g this way and that.
  for (int i=0;i<60;i++) assert(!d.feed(at(i%2?0.2f:-0.2f,0.1f,i%3?-1.1f:-0.9f),now+=140));
  // Shaken side to side: the fifth hard reading of the last eight is the shake, and it is one shake however long
  // the shaking goes on within the next three seconds.
  int shakes=0, first=-1;
  for (int i=0;i<20;i++) if (d.feed(at(i%2?1.5f:-1.5f,0,-1),now+=140)) { shakes++; if (first<0) first=i; }
  assert(shakes==1 && first==4);
  // Still at it three seconds on: a second one.
  for (int i=0;i<12;i++) if (d.feed(at(i%2?1.5f:-1.5f,0,-1),now+=140)) shakes++;
  assert(shakes==2);
  // Up and down (the pull goes from nothing to twice itself), and with a still reading now and then.
  ShakeDetector v; now=0; shakes=0;
  for (int i=0;i<8;i++) if (v.feed(at(0,0,i%2?-1.9f:-0.1f),now+=140)) shakes++;
  assert(shakes==1);
  ShakeDetector w; now=0; shakes=0;
  const float mixed[]={1.5f,-1.5f,0,1.5f,-1.5f,0,1.5f,-1.5f};       // six hard of eight
  for (float x : mixed) if (w.feed(at(x,0,-1),now+=140)) shakes++;
  assert(shakes==1);
  // Readings that are far apart in time are not compared with each other.
  ShakeDetector g; now=0; shakes=0;
  for (int i=0;i<12;i++) if (g.feed(at(i%2?1.5f:-1.5f,0,-1),now+=700)) shakes++;
  assert(shakes==0 && g.hard()==0);
 }
 {
  // The component: nothing is read for this until it is switched on and somebody listens, then about seven times a
  // second, and a shake is told once.
  const auto put=[](hatch_expander::HatchExpander &b,float x,float y,float z){ const int16_t c[3]={(int16_t)(x*4096*4),(int16_t)(y*4096*4),(int16_t)(z*4096*4)}; for (int i=0;i<3;i++) { b.raw[2*i]=c[i]&0xff; b.raw[2*i+1]=(c[i]>>8)&0xff; } };
  hatch_expander::HatchExpander b; hatch_accelerometer::HatchAccelerometer a; int told=0;
  a.set_expander(&b); a.set_allow_initialization(true);
  clock_ms=1000; a.update(); a.update(); assert(a.valid());
  const auto reads=[&]{ return b.calls.size(); };
  auto before=reads();
  for (int i=0;i<20;i++) { clock_ms+=140; a.loop(); } assert(reads()==before);          // off: not a single read
  a.set_shake_enabled(true);
  for (int i=0;i<20;i++) { clock_ms+=140; a.loop(); } assert(reads()==before);          // on, but nobody listens
  a.add_on_shake_callback([&]{ told++; });
  put(b,0,0,-1);
  for (int i=0;i<10;i++) { clock_ms+=140; a.loop(); } assert(reads()==before+10 && told==0);
  before=reads(); for (int i=0;i<10;i++) { clock_ms+=20; a.loop(); } assert(reads()==before+1);   // not faster than the part has readings
  for (int i=0;i<12;i++) { put(b,i%2?1.5f:-1.5f,0,-1); clock_ms+=140; a.loop(); } assert(told==1);
  // A read that fails is no reading; the next ones start from nothing.
  b.fail=true; clock_ms+=140; a.loop(); b.fail=false;
  put(b,0,0,-1); for (int i=0;i<30;i++) { clock_ms+=140; a.loop(); } assert(told==1);
  // Switched off again, and at a shutdown: no reads.
  a.set_shake_enabled(false); before=reads(); for (int i=0;i<10;i++) { clock_ms+=140; a.loop(); } assert(reads()==before);
  a.set_shake_enabled(true); a.on_shutdown(); before=reads(); for (int i=0;i<10;i++) { clock_ms+=140; a.loop(); } assert(reads()==before);
  // Wrong readings are not a shake. All ones or all zeros from the bus decode to nothing on every axis, which is
  // no reading; any other wrong reading would be a hard one, so a hard one is read twice and must say the same.
  {
    hatch_expander::HatchExpander wb; hatch_accelerometer::HatchAccelerometer wa; int shaken=0;
    wa.set_expander(&wb); wa.set_allow_initialization(true); wa.update(); wa.update(); assert(wa.valid());
    wa.set_shake_enabled(true); wa.add_on_shake_callback([&]{ shaken++; });
    put(wb,0,0,-1);
    const std::vector<uint8_t> ones(6,0xff), zeros(6,0), junk{0x00,0x7f,0x00,0x7f,0x00,0x80};
    for (int i=0;i<40;i++) { if (i%2==0) wb.queued.push_back(i%4==0 ? ones : zeros); clock_ms+=140; wa.loop(); }
    assert(shaken==0);
    for (int i=0;i<40;i++) { if (i%2==0) wb.queued.push_back(junk); clock_ms+=140; wa.loop(); }   // junk, then the true reading when asked again
    assert(shaken==0);
    // A part that gives nothing but zeros (it has lost its set-up): never a shake, however long.
    wb.raw=zeros; for (int i=0;i<200;i++) { clock_ms+=140; wa.loop(); } assert(shaken==0);
    // A real shake still is one (both readings of each pair say the same).
    for (int i=0;i<12;i++) { put(wb,i%2?1.5f:-1.5f,0,-1); clock_ms+=140; wa.loop(); } assert(shaken==1);
    // A part that has stopped answering is asked once a second, not seven times.
    put(wb,0,0,-1); wb.fail=true; const auto asked=wb.calls.size();
    for (int i=0;i<50;i++) { clock_ms+=140; wa.loop(); }                                          // seven seconds
    assert(wb.calls.size()-asked>=6 && wb.calls.size()-asked<=8);
    wb.fail=false;
  }
  // Without initialization (read-only discovery) it never reads for this.
  hatch_expander::HatchExpander rb; hatch_accelerometer::HatchAccelerometer ro; ro.set_expander(&rb); ro.set_shake_enabled(true); ro.add_on_shake_callback([&]{ told++; });
  ro.update(); before=rb.calls.size(); for (int i=0;i<10;i++) { clock_ms+=140; ro.loop(); } assert(rb.calls.size()==before);
 }
}
