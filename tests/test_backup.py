#!/usr/bin/env python3
"""tj_backup.cpp: copies, what is kept, bringing one back, and stopping halfway."""
import os,subprocess,tempfile,shutil,datetime
here=os.path.dirname(os.path.abspath(__file__)); tmp=tempfile.TemporaryDirectory(); d=tmp.name+"/my data"; os.makedirs(d)
open(tmp.name+"/t.cpp","w").write('''#include "tj_backup.h"
#include <stdio.h>
#include <string.h>
int main(int c,char** v){ bool b=tj_backup_start(v[1],v[2]); if(b) puts("back");
 for(int i=3;i<c;i++){ if(!strcmp(v[i],"list")) for(auto& x:tj_backup_list()) printf("%s|%s\\n",x.name.c_str(),x.label.c_str());
  else if(!strncmp(v[i],"ask=",4)) puts(tj_backup_ask(v[i]+4)?"asked":"not asked");
  else if(!strncmp(v[i],"save=",5)){ char p[900]; snprintf(p,sizeof p,"%s/NPEA00275-AUTO-/SYS-DATA",v[1]); FILE* f=fopen(p,"w"); fputs(v[i]+5,f); fclose(f); }
  else if(!strcmp(v[i],"poll")) tj_backup_poll(false); else if(!strcmp(v[i],"busy")) tj_backup_poll(true); } }''')
subprocess.run(["g++","-std=c++20","-Wall","-Wextra","-Werror","-I",here+"/../src",tmp.name+"/t.cpp",here+"/../src/tj_backup.cpp","-o",tmp.name+"/t"],check=True)
S=d+"/savedata"; G=S+"/NPEA00275-AUTO-"; B=S+"-backups"; M=d+"/mark"
def run(*a): return subprocess.run([tmp.name+"/t",S,M,*a],capture_output=True,text=True).stdout.split("\n")[:-1]
def save(t): os.makedirs(G,exist_ok=True); open(G+"/SYS-DATA","w").write(t); open(G+"/PARAM.SFO","w").write("p")
def now(): return open(G+"/SYS-DATA").read()
def have(): return sorted(x for x in os.listdir(B) if x[0]=="2") if os.path.isdir(B) else []
bad=0
def ck(n,got,want):
    global bad; ok=got==want; bad+=not ok; print("ok  " if ok else "FAIL",n,"" if ok else (got,want))
run(); ck("no save yet: nothing",have(),[])
save(""); run(); ck("empty save not copied",have(),[])
save("one"); run(); ck("first copy",len(have()),1); run(); ck("same save: no second copy",len(have()),1)
one=have()[0]
run("save=two","busy","busy","poll"); ck("not while saving, not at once",len(have()),1)
run(); ck("copied at the next start",len(have()),2)
run("save=three","poll","poll"); ck("copied after a save",len(have()),3)
ck("ask",run("ask="+one),["asked"]); ck("game running: untouched",now(),"three")
ck("brought back",run(),["back"]); ck("... it is the first",now(),"one"); ck("... with its other file",os.path.exists(G+"/PARAM.SFO"),True)
ck("... a continued run does not count",os.path.exists(M),True); ck("... only once",run(),[]); ck("... nothing left behind",[x for x in os.listdir(S) if x[0]=="."],[])
run("save=four"); ck("ask twice: not",run("ask="+one,"ask="+one),["asked","not asked"]); ck("... kept",now(),"four")
save("five"); run("ask="+one); save("six"); run(); L=have(); ck("the replaced save was copied first","six" in [open(B+"/"+x+"/NPEA00275-AUTO-/SYS-DATA").read() for x in L],True)
open(B+"/bring-back.txt","w").write("../../x\n"); run(); ck("a strange name is ignored",now(),"one")
save("seven"); run("ask="+one); shutil.rmtree(B+"/"+one); ck("copy gone: not brought back",run(),[]); ck("... save kept",now(),"seven")
os.makedirs(S+"/.restore-old"); os.rename(G,S+"/.restore-old/NPEA00275-AUTO-"); run(); ck("stopped halfway: save is back",now(),"seven")
if os.getuid():
    keep=have(); two=keep[0]; run("ask="+two); save("eight"); os.chmod(B,0o555); ck("no room for a copy: not brought back",run(),[]); ck("... save kept",now(),"eight"); os.chmod(B,0o755)
    if os.path.exists(B+"/bring-back.txt"): os.remove(B+"/bring-back.txt")
shutil.rmtree(B); T=datetime.datetime(2025,1,1)
for day in range(12):
    for h in range(3):
        p=B+"/"+(T+datetime.timedelta(days=day,hours=h)).strftime("%Y-%m-%d_%H-%M-%S")+"/NPEA00275-AUTO-"; os.makedirs(p); open(p+"/SYS-DATA","w").write("%d %d"%(day,h))
os.makedirs(B+"/my own copy"); save("nine"); run(); L=have()
ck("kept: ten newest and one a day",(len(L),len({x[:10] for x in L})),(13,7)); ck("... a folder of the user's stays",os.path.isdir(B+"/my own copy"),True)
r=run("list"); ck("list: newest first",[x.split("|")[0] for x in r],L[::-1]); print("    ",r[1])
print("ALL OK" if not bad else "%d FAILED"%bad); raise SystemExit(bad>0)
