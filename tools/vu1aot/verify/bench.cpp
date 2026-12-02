#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>
#include <string>
#include <glob.h>
#define private public
#define protected public
#include "runtime/ps2_vu1.h"
#include "runtime/gs/gs_frontend.h"
#include "runtime/ps2_memory.h"
#undef private
#undef protected
FILE *g_jrLog = nullptr;
void GS::processGIFPacket(const uint8_t *, uint32_t) {}
void PS2Memory::submitGifPacket(GifPathId, const uint8_t *, uint32_t, bool, bool) {}
bool ps2xVu1AotRun(VU1Interpreter &vu, uint8_t *code, uint32_t codeSize, uint8_t *data, uint32_t dataSize,
                   uint64_t generation, uint32_t pc, bool *ranNative);
static std::vector<uint8_t> readFile(const std::string &p){FILE*f=fopen(p.c_str(),"rb");std::vector<uint8_t>v;fseek(f,0,SEEK_END);v.resize(ftell(f));fseek(f,0,SEEK_SET);if(fread(v.data(),1,v.size(),f)){}fclose(f);return v;}
int main(){
  alignas(64) static unsigned char gsbuf[sizeof(GS)]; GS &gs=*reinterpret_cast<GS*>(gsbuf);
  glob_t g; glob("dump/ctx_*_0[0-9a-f][1-9a-f]?_*.bin",0,nullptr,&g);
  double ta=0,tb=0; uint64_t cyc=0;
  for(size_t i=0;i<g.gl_pathc;++i){
    std::string path=g.gl_pathv[i]; std::string base=path.substr(path.find("ctx_")+4); std::string hash=base.substr(0,16);
    uint32_t pc=std::stoul(base.substr(17,4),nullptr,16);
    auto ctx=readFile(path); auto img=readFile("dump/img_"+hash+".bin"); uint32_t hdr[4]; memcpy(hdr,ctx.data(),16);
    VU1State st; memcpy(&st,ctx.data()+16,sizeof st); std::vector<uint8_t> d0(ctx.begin()+16+sizeof st,ctx.end());
    for(int rep=0;rep<50;++rep){
      std::vector<uint8_t> d=d0; VU1Interpreter A; A.m_state=st; A.m_workingClip=hdr[3];
      auto t0=std::chrono::steady_clock::now();
      A.execute(img.data(),16384,d.data(),d.size(),gs,nullptr,pc,st.top,st.itop,1u<<24);
      ta+=std::chrono::duration<double>(std::chrono::steady_clock::now()-t0).count(); cyc+=A.m_state.cycles;
      d=d0; VU1Interpreter B; B.m_state=st; B.m_workingClip=hdr[3]; B.m_activeVuData=d.data(); B.m_activeVuDataSize=d.size(); B.m_activeGs=&gs;
      B.m_state.pc=pc; bool ran=false;
      t0=std::chrono::steady_clock::now();
      bool done=ps2xVu1AotRun(B,img.data(),16384,d.data(),d.size(),5000+i,pc,&ran);
      if(!done) B.run(img.data(),16384,d.data(),d.size(),gs,nullptr,1u<<24);
      tb+=std::chrono::duration<double>(std::chrono::steady_clock::now()-t0).count();
    }
  }
  printf("contexts=%zu interpreter %.3fs (%.1f Mcycles/s)  native %.3fs  speedup %.1fx\n", g.gl_pathc, ta, cyc/ta/1e6, tb, ta/tb);
}
