#!/usr/bin/env python3
"""tj_gpu_clock.cpp: the guard script against a pretend graphics device, and when the clock is asked for."""
import re,subprocess,time,os,signal,sys,tempfile
tmp=tempfile.TemporaryDirectory(); d=tmp.name; os.makedirs(d+"/my gpu",exist_ok=True); g=d+"/my gpu"; mark=d+"/a mark"; log=d+"/log"
src=open(os.path.join(os.path.dirname(os.path.abspath(__file__)),"../src/tj_gpu_clock.cpp")).read(); guard=re.search(r'GUARD\[\] = R"sh\((.*?)\)sh";',src,re.S)[1]
helper=d+"/helper"
open(helper,"w").write('''#!/bin/bash
echo "$(basename "$1") <- $2" >> "%s"
case "$1" in *level) printf "%%s\\n" "$2" > "$1";; *voltage) case "$2" in
 "s 0 "*) echo "${2#s 0 }" > "%s/a";; "s 1 "*) echo "${2#s 1 }" > "%s/b";; r) echo 200 > "%s/a"; echo 1600 > "%s/b";; esac
 printf "OD_SCLK:\\n0: %%8sMhz\\n1: %%8sMhz\\nOD_RANGE:\\nSCLK:     200Mhz       1600Mhz\\n" "$(cat "%s/a")" "$(cat "%s/b")" > "$1";; esac
''' % ((log,)+(d,)*6)); os.chmod(helper,0o755)
def reset(level="auto",a=200,b=1600,m=False):
    open(g+"/power_dpm_force_performance_level","w").write(level+"\n"); open(d+"/a","w").write(str(a)); open(d+"/b","w").write(str(b))
    open(g+"/pp_od_clk_voltage","w").write("OD_SCLK:\n0: %8dMhz\n1: %8dMhz\nOD_RANGE:\nSCLK:     200Mhz       1600Mhz\n"%(a,b)); open(log,"w").close()
    if m: open(mark,"w").close()
    elif os.path.exists(mark): os.remove(mark)
def st(): return open(g+"/power_dpm_force_performance_level").read().strip(),open(d+"/a").read().strip(),os.path.exists(mark)
def go(): return subprocess.Popen(["bash","-c",guard,"x",helper,g,mark],stdin=subprocess.PIPE,text=True,env={"PATH":"/usr/bin:/bin"},process_group=0)
def say(p,w): p.stdin.write(w+"\n"); p.stdin.flush(); time.sleep(.4)
bad=0
def ck(name,got,want):
    global bad; ok=got==want; bad+=not ok; print("ok  " if ok else "FAIL",name,got)
reset(); p=go(); say(p,"up"); ck("up",st(),("manual","1600",True)); say(p,"auto"); ck("back to automatic",st(),("auto","200",False))
say(p,"up"); os.kill(p.pid,signal.SIGTERM); os.kill(p.pid,signal.SIGINT); time.sleep(.2); ck("survives signals",p.poll(),None)
p.stdin.close(); p.wait(5); ck("game gone: restored",st(),("auto","200",False))
reset("manual",800,800); p=go(); say(p,"up"); ck("user's own clock kept",st(),("manual","800",False)); p.stdin.close(); p.wait(5); ck("... also at the end",st(),("manual","800",False))
reset("manual",1600,1600); p=go(); say(p,"up"); p.stdin.close(); p.wait(5); ck("user's own 1600 kept",st(),("manual","1600",False))
reset("manual",1600,1600,True); p=go(); time.sleep(.4); ck("left up by a killed guard: restored",st(),("auto","200",False)); p.stdin.close(); p.wait(5)
reset(); p=go(); say(p,"up"); reset_a=open(d+"/a","w"); reset_a.write("900"); reset_a.close(); open(g+"/pp_od_clk_voltage","w").write("OD_SCLK:\n0: 900Mhz\n1: 900Mhz\nOD_RANGE:\n"); say(p,"auto"); ck("user changed it meanwhile: kept",st(),("manual","900",False)); p.stdin.close(); p.wait(5)
GOVERNOR=r"""#include <stdio.h>
#define TJ_GPU_CLOCK_DRAWS 300
@GOVERNOR@
int bad; void ck(const char*n,bool ok){printf("%s %s\n",ok?"ok  ":"FAIL",n);bad+=!ok;}
/* fps as measured: auto and full, per scene */
struct run{governor g;int ups=0,flips=0,at_up=-1,t=0,full=0;void go(int n,float load,float a,float f,float swing=0,bool on=true){for(int i=0;i<n;i++,t++){float v=(g.up?f:a)+((i&1)?swing:-swing);if(v>1)v=1;if(g.step(on,load,v)){flips++;if(g.up){ups++;if(at_up<0)at_up=t;}}full+=g.up;}}};
int main(){
 {run r;r.go(200,280,1,1);r.go(20,450,1,1);ck("easy scenes never ask",r.ups==0);}
 {run r;r.go(100,20,.5f,.5f);ck("30 fps film never asks",r.ups==0);}
 {run r;r.go(40,450,1,1);r.go(1,450,.6f,.6f);r.go(40,450,1,1);ck("a single hitch is ignored",r.ups==0);}
 {run r;r.go(20,450,1,1);r.go(240,750,.83f,.975f);printf("  up after %.1f s\n",(r.at_up-20)*.5);ck("busy scene: up once and stays",r.ups==1&&r.flips==1&&r.at_up<26);r.go(60,450,1,1);ck("... and given back",!r.g.up&&r.flips==2);}
 {run r;r.go(200,560,.94f,.985f,.05f);ck("dips that come and go",r.ups<=2&&r.full>150);printf("  %d ups, full %d of 200\n",r.ups,r.full);}
 {run r;r.go(400,325,.86f,.88f);printf("  %d ups, %.0f%% of the time full\n",r.ups,r.full/4.0);ck("clock does not help: mostly left alone",r.full<60);}
 {run r;r.go(20,450,1,1);r.go(240,760,.78f,.86f);ck("very busy, 47 to 52 fps: kept",r.ups==1&&r.flips==1);}
 {run r;r.go(20,450,1,1);r.go(240,1100,.40f,.46f);ck("far too busy, 24 to 28 fps: kept",r.ups==1&&r.flips==1);}
 {run r;r.go(20,450,1,1);r.go(10,600,.80f,.95f);r.go(100,900,.66f,.80f);ck("walking into a busier place: kept",r.ups==1&&r.flips==1);}
 {run r;r.go(20,325,.86f,.88f);r.go(60,750,.83f,.97f);ck("... but a busier scene still asks",r.g.up);}
 {run r;r.go(30,750,.83f,.97f);r.go(1,750,.83f,.97f,0,false);ck("switched off in the menu",!r.g.up);r.go(50,750,.83f,.97f,0,false);ck("... stays off",r.ups==1);}
 {run r;for(int k=0;k<20;k++){r.go(20,750,.83f,.97f);r.go(20,450,1,1);}printf("  %d flips in 400 s\n",r.flips);ck("walking in and out does not flap",r.flips<14);}
 puts(bad?"FAILED":"ALL OK");return bad;}
"""
open(d+"/g.cpp","w").write(GOVERNOR.replace("@GOVERNOR@",re.search(r"struct governor \{.*?\n\};",src,re.S)[0]))
subprocess.run([os.environ.get("CXX","c++"),"-O1","-o",d+"/g",d+"/g.cpp"],check=True); bad+=subprocess.run([d+"/g"]).returncode
sys.exit(1 if bad else 0)
