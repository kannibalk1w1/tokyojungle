/* The map's names (post_lift hook in func_001FC4EC, the game's cellGcmSetTransferImage).
 *
 * The map draws its texts in groups into one half of a small sheet, has the
 * RSX copy that half to the map's own sheet, and two groups later draws over
 * it. It never asks whether the copy is done: a PS3 always was. Here the RSX
 * side can be a frame later, and then the copy takes the next group's texts or
 * none at all: areas called "Player" or "Lair", an empty key, no LOC or NAME.
 * So the bytes are kept when the game asks for the copy, and the copy uses
 * those (cellGcmHostKeepCopySource). Only copies out of a sheet that texts
 * were drawn into: other pictures there are the GPU's own.
 */
#include "recomp_bridge.h"

#include <mutex>
#include <stdint.h>

extern "C" void cellGcmHostKeepCopySource(uint32_t src_ea, uint32_t pitch, uint32_t height, uint32_t out_y);

namespace {
struct Sheet { uint32_t base, end; };
Sheet s_sheets[16];
std::mutex s_lock;
const uint32_t kLocal = 0xC0000000u;
}

/* A text goes into a sheet: job +8 y, +0x10 height, +0x1C sheet; sheet +4 width, +0x14 pixels (four bytes each). */
void tj_text_sheet_drawn(uint32_t job)
{
    const uint32_t sheet = vm_read32(job + 0x1C);
    if (!sheet) return;
    const uint32_t base = vm_read32(sheet + 0x14);
    const uint32_t end = base + vm_read32(sheet + 4) * 4u * (vm_read32(job + 8) + vm_read32(job + 0x10));
    if (base < kLocal || end <= base) return;
    std::lock_guard<std::mutex> g(s_lock);
    for (Sheet& s : s_sheets) {
        if (s.base && s.base != base) continue;
        if (!s.base || s.end < end) s = { base, end };
        return;
    }
}

/* mode 2 = local to main memory; the stack holds source x, y, width, height and bytes per pixel. */
void tj_text_sheet_copied(uint32_t mode, uint32_t dst_y, uint32_t src_offset, uint32_t pitch, uint32_t args)
{
    if (mode != 2 || vm_read32(args) != 0 || vm_read32(args + 0x20) != 4) return;
    const uint32_t src = kLocal + src_offset + vm_read32(args + 8) * pitch, height = vm_read32(args + 0x18);
    {
        std::lock_guard<std::mutex> g(s_lock);
        bool text = false;
        for (const Sheet& s : s_sheets) text |= s.base && src >= s.base && src < s.end;
        if (!text) return;
    }
    cellGcmHostKeepCopySource(src, pitch, height, dst_y);
}
