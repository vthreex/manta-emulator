// EXPLORATORY audio DSP core + output gain stage (src/audio/mstar_dsp.hpp, src/audio/output_gain.hpp). No firmware needed.
#include "audio/mstar_dsp.hpp"
#include "audio/output_gain.hpp"
#include <cmath>
void audioDspTests(){
  using manta::OutputGain;
  require(OutputGain::linear(0x0c,0,false)==1.f,"output gain: nothing written yet is unity (no claim)");
  require(std::fabs(OutputGain::linear(0x0c,0,true)-1.f)<1e-6f,"output gain: vol1 0x0C is 0 dB");
  require(std::fabs(OutputGain::linear(0x0d,0,true)-std::pow(10.f,-1.f/20))<1e-5f,"output gain: 1 dB per vol1 step");
  require(std::fabs(OutputGain::linear(0x00,0,true)-std::pow(10.f,12.f/20))<1e-4f,"output gain: vol1 0 is +12 dB");
  require(std::fabs(OutputGain::linear(0x0c,0x40,true)-std::pow(10.f,-0.5f/20))<1e-5f,"output gain: vol2 bits 6:4 are 1/8 dB");
  require(OutputGain::linear(0x8c,0,true)==0.f && OutputGain::linear(0x7f,0,true)==0.f,"output gain: mute bit and 0x7F are silent");
  {
    OutputGain g;std::vector<int16_t> pcm(2*480,10000);
    g.apply(pcm.data(),480,1.f,48000);require(pcm.front()==10000 && pcm.back()==10000,"output gain: first block primes without a ramp");
    std::fill(pcm.begin(),pcm.end(),int16_t(10000));
    g.apply(pcm.data(),480,0.f,48000);
    require(pcm[0]>9000 && pcm[2*119]>0 && pcm[2*240]==0 && pcm.back()==0,"output gain: a change ramps over 5 ms (240 frames at 48 kHz)");
    std::vector<int16_t> loud(2,30000);OutputGain up;up.apply(loud.data(),1,4.f,48000);
    require(loud[0]==32767,"output gain: clamps instead of wrapping");
  }
  {
    manta::MstarDsp d;d.reset();
    std::map<unsigned,uint32_t> mailbox;
    d.dmWriteHook=[&](unsigned a,uint32_t v){if(a<0x7000)return false;mailbox[a]=v;return true;};
    d.dmReadHook=[&](unsigned a,uint32_t& v){if(a!=0x700c)return false;v=0x00f300;return true;};
    const uint32_t prog[]={
      0x4e300a,   // AR = 0xE300 (unprefixed: zero-extended)
      0x9701da,   // DM(0x701D) = AR (the SE DSP's load ack)
      0x0780ff,   // prefix: bits 23:16 of the next immediate
      0x40000a,   // AR = 0xFF0000
      0x9701ea,   // DM(0x701E) = AR
      0x8700ca,   // AR = DM(0x700C)
      0x18000f,   // JUMP . (PC-relative offset 0)
    };
    for(size_t k=0;k<std::size(prog);++k)d.pm[k]=prog[k];
    d.run(50);
    require(!d.stopped,"DSP core runs the test program without stopping");
    require(mailbox[0x701d]==0x00e300 && mailbox[0x701e]==0xff0000,"DSP core: zero-extended immediate and 0x0780XX prefix");
    require(d.core.ar==0x00f300 && d.pc()==6,"DSP core: DM direct read hook and relative jump to self");
    manta::MstarDsp bad;bad.reset();bad.pm[0]=0x07ffff;bad.run(4);
    require(bad.stopped && !bad.stopReason.empty(),"DSP core: an unknown 0x07 form stops with a reason");
  }
}
