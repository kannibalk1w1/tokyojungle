#!/usr/bin/env python3
"""The menu's frame rate: 60 -> 30 -> 60 must really return to 60; the title's own 30 FPS mode is left alone."""
import os, subprocess, tempfile
from pathlib import Path
src = (Path(__file__).resolve().parents[2] / "ps3recomp/libs/video/cellGcmSys.c").read_text()
begin = src.index("static int s_tj_flip_fps;"); end = src.index("/* Only the selected interrupt owner may consume", begin)
code = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
typedef uint32_t u32;
#define GCM_CONTROL_GUEST_ADDR 0x1000u
static uint8_t mem[0x1000000];
static u32 vm_read32(u32 a) { u32 v; memcpy(&v, mem + a, 4); return v; }
static void vm_write32(u32 a, u32 v) { memcpy(mem + a, &v, 4); }
static unsigned vm_read8(u32 a) { return mem[a]; }
static unsigned long long get_timestamp_ns(void) { return 1000000000ull; }
static atomic_ullong s_tj_flip_wait_poll_qpc;
''' + src[begin:end] + r'''
enum { MODE = 0xC0410C, GOVERNOR = 0xBCB2A0 };
static void vblank(void) { tj_flip_promote_vblank(); tj_flip_hold30_vblank(); }
static int bad;
static void is(const char* what, u32 want) { u32 got = vm_read32(MODE); printf("%s %s (%u)\n", got == want ? "ok  " : "FAIL", what, got); bad |= got != want; }
int main(void)
{
    vm_write32(0xC04150, GOVERNOR); vm_write32(MODE, 1);
    cellGcmSetHostFrameRate(60); vblank(); is("60", 1);
    cellGcmSetHostFrameRate(30); vblank(); is("menu: 30", 2);
    cellGcmSetHostFrameRate(60); vblank(); is("menu: back to 60", 1);
    mem[GOVERNOR + 0x49C] = 1; vm_write32(MODE, 2); vblank(); is("the title's own 30 mode is kept", 2);
    return bad;
}
'''
with tempfile.TemporaryDirectory() as d:
    c = os.path.join(d, "t.c"); open(c, "w").write(code)
    subprocess.check_call(["clang", "-std=gnu11", "-Wno-unused-function", c, "-o", c[:-2]])
    raise SystemExit(subprocess.call([c[:-2]]))
