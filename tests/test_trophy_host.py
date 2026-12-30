#!/usr/bin/env python3
"""sceNpTrophy.c: trophies earned before this start are known to the menu and RecompLauncher, whichever slot the game's set is in."""
import os, subprocess, sys, tempfile
here = os.path.dirname(os.path.abspath(__file__))
lib = os.path.join(here, "../../ps3recomp")
C = r'''
#include "sceNpTrophy.c"
#include <assert.h>
uint8_t* vm_base;                          /* the rest of the runtime, not reached here */
unsigned long long ppu_guest_call_ct(u32 c, u32 t, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6, u64 a7) { return 0; }
int main(void)
{
    for (int slot = 0; slot < SCE_NP_TROPHY_MAX_CONTEXTS; slot++) {
        memset(s_contexts, 0, sizeof s_contexts);
        assert(!sceNpTrophyHostReady() && !sceNpTrophyHostUnlockTime(9));
        s_contexts[slot].in_use = s_contexts[slot].registered = 1;
        s_contexts[slot].unlocked[9] = s_contexts[slot].unlocked[12] = 1;
        s_contexts[slot].unlock_time[9] = 1797625117;
        assert(sceNpTrophyHostReady());
        assert(sceNpTrophyHostUnlockTime(9) == 1797625117);
        assert(sceNpTrophyHostUnlockTime(12) == 1);
        assert(!sceNpTrophyHostUnlockTime(0) && !sceNpTrophyHostUnlockTime(-1) && !sceNpTrophyHostUnlockTime(SCE_NP_TROPHY_MAX_NUM_TROPHIES));
    }
    return 0;
}
'''
with tempfile.TemporaryDirectory() as d:
    open(d + "/t.c", "w").write(C)
    subprocess.run([os.environ.get("CC", "cc"), "-O1", "-w", "-fsanitize=address", "-I" + lib + "/libs/network", "-I" + lib + "/include", "-I" + lib,
                    d + "/t.c", "-o", d + "/t"], check=True)
    r = subprocess.run([d + "/t"])
print("FAILED" if r.returncode else "ok"); sys.exit(1 if r.returncode else 0)
