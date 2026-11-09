#!/usr/bin/env python3
# usage: cop2_check.py <gen dir> <out.cpp>
#   then: clang++ -std=c++20 -O1 -frounding-math -ffp-contract=off -I. -Ibuild/_deps/sse2neon-src <out.cpp> build/librac2_runtime.a
#         build/librac2_platform.a build/librac2_formats.a build/third_party/989snd/libopengoal_989snd.a -o cop2_check && ./cop2_check
#
# The proof of recomp.py's inline COP2 macro operations (cop2_inline): every distinct one in the generated code of a
# RAC2_RECOMP_COP2_CALLS=1 generation (all COP2 ops through rc::cop2, the words visible), run on random VU0 states
# (special floats included) both ways -- the inline C++ and the VU interpreter -- and compared (vf, ACC, the flags).
import sys,os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
os.environ.pop('RAC2_RECOMP_COP2_CALLS',None)
import recomp
import glob, re
ws = sorted({int(m, 16) for f in glob.glob(os.path.join(sys.argv[1], '*', 'fn_*.cpp')) for m in re.findall(r'rc::cop2\(c, 0x([0-9a-f]+)u\)', open(f).read())})
o=['#include <runtime/vu/vu_interpreter.h>','#include <runtime/vu/vu_native.h>','#include <runtime/vu/vu_native_fast.h>','#include <runtime/vu/vu0.h>','#include <runtime/recomp/rc_runtime.h>','#include <cstdio>','#include <random>','#include <cstring>','using namespace rac2;',
'namespace rac2::rc { VUState* g_t; }']
fns=[]
for w in ws:
    c=recomp.cop2_inline(w)
    if c is None or ('vu0_sync' not in c and 'vu0_xfer' not in c): continue
    c=c.replace('VUState& s = rc::vu0_sync();','VUState& s = *rc::g_t;')
    c=re.sub(r'rc::vu0_xfer\((true|false)\)','*rc::g_t',c)
    if c.startswith('(void)'): continue
    if c=='rc::vu0_sync();': continue
    o.append('static void t_%08x(EeCpu& c) { (void)c; %s }'%(w,c)); fns.append(w)
o.append('struct T{uint32_t w; void(*f)(EeCpu&);}; static const T tests[]={'+','.join('{0x%08xu,t_%08x}'%(w,w) for w in fns)+'};')
o.append(r'''
int main(){
  std::mt19937 rng(1);
  const uint32_t specials[]={0,0x80000000u,0x7f800000u,0xff800000u,0x7fc00000u,0x00000001u,0x80400000u,0x7f7fffffu,0xff7fffffu,0x3f800000u,0xbf800000u,0x00800000u,0x7f000000u,0x4f000000u,0xcf000000u};
  int bad=0;
  for(const T& t: tests){
    int nb=0;
    for(int it=0; it<3000; ++it){
      static VUState a, b;
      for(int r=0;r<32;++r) for(int l=0;l<4;++l){ uint32_t v = (rng()%4==0)? specials[rng()%15] : (rng()%2? rng() : ((rng()%64+96)<<23 | (rng()&0x807fffff))); a.vf[r].u[l]=v; }
      a.vf[0].u[0]=a.vf[0].u[1]=a.vf[0].u[2]=0; a.vf[0].f[3]=1.0f;
      for(int l=0;l<4;++l) a.acc.u[l]= rng()%4==0? specials[rng()%15] : rng();
      uint32_t qi=rng(), ii=rng(); std::memcpy(&a.q,&qi,4); std::memcpy(&a.i,&ii,4);
      a.macflag=rng()&0xffff; a.statusflag=rng()&0xfff; a.clipflag=rng()&0xffffff;
      b.vf=a.vf; b.acc=a.acc; b.q=a.q; b.i=a.i; b.macflag=a.macflag; b.statusflag=a.statusflag; b.clipflag=a.clipflag;
      static EeCpu c; u128 g[32];
      for(int r=0;r<32;++r){ g[r].lo=(uint64_t)rng()<<32|rng(); g[r].hi=(uint64_t)rng()<<32|rng(); } g[0]=u128{0,0};
      for(int r=0;r<32;++r) c.gpr[r]=g[r];
      execute_cop2_instruction(a, t.w, g, true);
      rc::g_t=&b; t.f(c);
      bool same = std::memcmp(g, c.gpr, sizeof g)==0 && std::memcmp(a.vf.data(), b.vf.data(), sizeof a.vf)==0 && std::memcmp(&a.acc,&b.acc,16)==0 && a.macflag==b.macflag && a.statusflag==b.statusflag && a.clipflag==b.clipflag && std::memcmp(&a.q,&b.q,4)==0;
      if(!same){ if(nb++==0){ std::printf("%08x differs:", t.w);
          for(int r=0;r<32;++r) for(int l=0;l<4;++l) if(a.vf[r].u[l]!=b.vf[r].u[l]) std::printf(" vf%d.%d %08x/%08x", r,l,a.vf[r].u[l],b.vf[r].u[l]);
          for(int l=0;l<4;++l) if(a.acc.u[l]!=b.acc.u[l]) std::printf(" acc.%d %08x/%08x",l,a.acc.u[l],b.acc.u[l]);
          if(a.macflag!=b.macflag) std::printf(" mac %x/%x",a.macflag,b.macflag);
          if(a.statusflag!=b.statusflag) std::printf(" st %x/%x",a.statusflag,b.statusflag);
          if(a.clipflag!=b.clipflag) std::printf(" clip %x/%x",a.clipflag,b.clipflag);
          if(std::memcmp(&a.q,&b.q,4)!=0) std::printf(" q %08x/%08x",*(const uint32_t*)&a.q,*(const uint32_t*)&b.q);
          std::printf("\n"); } }
    }
    if(nb) ++bad;
  }
  std::printf("%zu ops tested, %d differ\n", sizeof tests/sizeof tests[0], bad);
}''')
open(sys.argv[2],'w').write('\n'.join(o))
