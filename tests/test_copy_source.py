#!/usr/bin/env python3
"""cellGcmSys.c: a copy uses its source as it was when the guest asked, not what was written over it since (the map's names)."""
import os, re, subprocess, sys, tempfile
here = os.path.dirname(os.path.abspath(__file__))
s = open(os.path.join(here, "../../ps3recomp/libs/video/cellGcmSys.c")).read()
code = s[s.index("static struct { u32 src, pitch, height, out_y; u8* data; } s_copy_sources"):s.index("/* Default-off aggregate timing for the CPU NV3089 path.")]
assert re.search(r"kept = .*gcm_take_copy_source.*?desc\.src = kept;\s*result = rsx_scaled_blit\(&desc\);\s*free\(kept\);", s, re.S), "the copy does not use the kept source"
C = r'''
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef uint32_t u32; typedef uint64_t u64;
typedef int SRWLOCK;
#define SRWLOCK_INIT 0
#define AcquireSRWLockExclusive(l) assert(!(*(l))++)
#define ReleaseSRWLockExclusive(l) assert(!--(*(l)))
static u8 mem[65536]; u32 ppu_vm_size = sizeof mem;
static u8* vm_ptr8(u32 a) { return mem + a; }
''' + code + r'''
int main(void)
{
    memset(mem, 1, 256); cellGcmHostKeepCopySource(0, 64, 4, 0);        /* group 1, upper half */
    memset(mem + 256, 2, 256); cellGcmHostKeepCopySource(256, 64, 4, 4); /* group 2, lower half */
    memset(mem, 3, 256); cellGcmHostKeepCopySource(0, 64, 4, 8);        /* group 3 over group 1 */
    memset(mem, 0, 512);
    u8* a = gcm_take_copy_source(0, 64, 4, 0); assert(a && a[0] == 1 && a[255] == 1); free(a);
    a = gcm_take_copy_source(256, 64, 4, 4); assert(a && a[0] == 2 && a[255] == 2); free(a);
    a = gcm_take_copy_source(0, 64, 4, 8); assert(a && a[0] == 3 && a[255] == 3); free(a);
    assert(!gcm_take_copy_source(0, 64, 4, 0));                         /* once each */
    assert(!gcm_take_copy_source(0, 64, 8, 0));
    memset(mem, 5, 256); cellGcmHostKeepCopySource(0, 64, 4, 0);
    memset(mem, 6, 256); cellGcmHostKeepCopySource(0, 64, 4, 0);        /* asked again: the newer one */
    a = gcm_take_copy_source(0, 64, 4, 0); assert(a && a[0] == 6); free(a);
    cellGcmHostKeepCopySource(65000, 64, 100, 0);                       /* past the end of memory */
    assert(!gcm_take_copy_source(65000, 64, 100, 0));
    for (u32 i = 0; i < 40; i++) cellGcmHostKeepCopySource(i, 64, 4, i); /* never taken: bounded */
    for (u32 i = 0; i < 40; i++) free(gcm_take_copy_source(i, 64, 4, i));
    return 0;
}
'''
with tempfile.TemporaryDirectory() as d:
    open(d + "/t.c", "w").write(C)
    subprocess.run([os.environ.get("CC", "cc"), "-O1", "-w", "-fsanitize=address", d + "/t.c", "-o", d + "/t"], check=True)
    r = subprocess.run([d + "/t"])
print("FAILED" if r.returncode else "ok"); sys.exit(1 if r.returncode else 0)
