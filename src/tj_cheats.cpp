/* Give an item, spawn an animal, teleport, walk through walls: rows of the Cheats page (tj_menu.cpp).
 *
 * The first three use the game's own functions, found through its developers' debug menu ("AddItem",
 * "AddAnimalTest") and its script command WARP. All run on the guest's main thread, in play, just before the game's
 * own update. The addresses are the same in the European and the American release.
 *
 * The player's animal is at *0x3D0920: position +0x2F0 (vec4, about 100 units a metre), this frame's step +0x2A0.
 * The city is in blocks, and only the nine around the camera are loaded. So a teleport is a quick flight there that waits
 * at the edge of what is loaded, and neither it nor a walk through walls can leave that. */
#include "tj_cheats.h"
#include "recomp_bridge.h"

#include <atomic>
#include <initializer_list>
#include <math.h>
#include <stdio.h>
#include <string.h>

extern "C" uint64_t ppu_guest_call_ct(uint32_t code, uint32_t toc, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);

namespace {
enum : uint32_t {
    PLAYER = 0x3D0920, WORLD = 0xA6ED20, TOC = 0x3428F4, BAG = 0xB5D320, BAG_COUNT = 0xB6C8DC, BAG_SIZE = 0xB6C8E0,
    SHIFT = WORLD + 0x106B0,            /* the game moves the city to keep the player near its origin: by this much so far */
    BLOCKS = 0x3BEDC0 + 0xD620,         /* nine pointers, and at +0x24 whether each is loaded (2) */
    ADD_ANIMAL = 0xB7364, ADD_ITEM = 0x18F878, WARP = 0x58168,
};
std::atomic<int> s_deed{ -1 };          /* what << 16 | value */
std::atomic<const char*> s_answer;
std::atomic<bool> s_noclip;

float get(uint32_t ea) { const uint32_t v = vm_read32(ea); float f; memcpy(&f, &v, 4); return f; }
void put(uint32_t ea, float f) { uint32_t v; memcpy(&v, &f, 4); vm_write32(ea, v); }
struct vec { float x, y, z; };
vec place(uint32_t pc) { return { get(pc + 0x2F0), get(pc + 0x2F4), get(pc + 0x2F8) }; }
void set_place(uint32_t pc, vec v) { put(pc + 0x2F0, v.x); put(pc + 0x2F4, v.y); put(pc + 0x2F8, v.z); }
uint32_t call(uint32_t code, uint32_t a, uint32_t b, uint32_t c = 0, uint32_t d = 0, uint32_t e = 0, uint32_t f = 0)
{
    return (uint32_t)ppu_guest_call_ct(code, vm_read32(TOC), a, b, c, d, e, f, 0, 0);
}
bool loaded(float x, float z)
{
    for (uint32_t i = 0; i < 9; i++) {
        const uint32_t block = vm_read32(BLOCKS + 4 * i);
        if (block && vm_read32(BLOCKS + 0x24 + 4 * i) == 2 &&
            x >= get(block + 0x1168) && x <= get(block + 0x116C) && z >= get(block + 0x1170) && z <= get(block + 0x1174)) return true;
    }
    return false;
}

vec s_ahead = { 0, 0, -1 };             /* the way the player last walked */
vec s_spot; bool s_have_spot;           /* saved, without the city's shift */
struct { uint32_t pc; vec to, from; int waited; bool there; } s_trip;    /* pc 0: none */
float s_floor;                          /* the height where walking through walls began */

/* On the ground here, or as near as there is any. */
bool land(uint32_t pc, vec at)
{
    for (int ring = 0; ring <= 6; ring++)
        for (int k = 0; k < (ring ? 8 : 1); k++) {
            const vec v = { at.x + 100.f * (float)ring * cosf((float)k * .785398f), at.y + 100, at.z + 100.f * (float)ring * sinf((float)k * .785398f) };
            if (!loaded(v.x, v.z)) continue;
            set_place(pc, v);
            if (call(WARP, pc, pc + 0x2F0, 1) & 0xFF) {
                for (uint32_t speed : { 0x480u, 0x4D0u, 0x4E4u, 0x594u }) vm_write32(pc + speed, 0);
                return true;
            }
        }
    return false;
}

const char* spawn(uint32_t pc, int species)
{
    if (vm_read32(WORLD + 0x34)) return "Not now";      /* the area is changing */
    const vec at = place(pc);
    /* Behind the player as the camera (0x3CC480: +0x10 where it is, +0x20 what it looks at) sees it, so that it shows. */
    float dx = get(0x3CC4A0) - get(0x3CC490), dz = get(0x3CC4A8) - get(0x3CC498);
    const float d = sqrtf(dx * dx + dz * dz);
    if (d > 1 && d < 5000) { dx /= d; dz /= d; } else { dx = 0; dz = -1; }
    vec v = { at.x + dx * 300, at.y + 100, at.z + dz * 300 };
    if (!loaded(v.x, v.z)) v = { at.x, at.y + 100, at.z };
    set_place(pc, v);                   /* lent to the call as its position */
    const uint32_t made = call(ADD_ANIMAL, WORLD, pc + 0x2F0, (uint32_t)species, 0, 0, 0);
    set_place(pc, at);
    return made ? "Here it comes" : "No room for it here";
}
const char* give(int item)
{
    const uint32_t before = vm_read32(BAG_COUNT);
    if (before >= vm_read32(BAG_SIZE)) return "The bag is full";
    call(ADD_ITEM, BAG, (uint32_t)item);
    return vm_read32(BAG_COUNT) > before ? "It is in the bag" : "Not possible now";
}
const char* teleport(uint32_t pc, int where)
{
    const vec at = place(pc), shift = { get(SHIFT), 0, get(SHIFT + 8) };
    if (where == TJ_SAVE_SPOT) {
        s_spot = { at.x + shift.x, at.y, at.z + shift.z }; s_have_spot = true;
        return "Spot saved";
    }
    if (where == TJ_SAVED_SPOT && !s_have_spot) return "Save a spot first";
    const float far = where == TJ_AHEAD_10 ? 1000.f : 5000.f;
    s_trip = { pc, where == TJ_SAVED_SPOT ? s_spot : vec{ at.x + shift.x + s_ahead.x * far, at.y, at.z + shift.z + s_ahead.z * far }, at, 0, false };
    return "On the way";
}
}

void tj_cheat_do(tj_deed what, int value) { s_deed = (int)what << 16 | value; }
const char* tj_cheat_answer() { return s_answer.exchange(nullptr); }
void tj_cheat_noclip(bool on) { s_noclip = on; }

/* post_lift.py puts this at the start of func_00064B64, which moves an animal by its step and stops it at walls
 * and on the ground. True: already moved, skip that. */
bool tj_cheat_moves(uint32_t obj)
{
    static bool walking;
    const uint32_t pc = vm_read32(PLAYER);
    if (!pc || obj != pc) return false;
    const vec at = place(pc);
    if (s_trip.pc == pc) {
        const vec to = { s_trip.to.x - get(SHIFT), s_trip.to.y, s_trip.to.z - get(SHIFT + 8) };
        const float dx = to.x - at.x, dz = to.z - at.z, left = sqrtf(dx * dx + dz * dz), k = left > 150 ? 150 / left : 1;
        vec next = { at.x + dx * k, at.y, at.z + dz * k };
        if (loaded(next.x, next.z)) { set_place(pc, next); s_trip.waited = 0; }
        else if (++s_trip.waited > 300) s_trip.there = true;    /* the edge of the city */
        if (left <= 150) s_trip.there = true;
    } else if (s_noclip) {
        if (!walking) s_floor = at.y;
        const unsigned held = tj_menu_buttons();
        const float up = (held & 1u << 9 ? 12.f : 0.f) - (held & 1u << 8 ? 12.f : 0.f);      /* R2, L2 */
        vec next = { at.x + 2 * get(pc + 0x2A0), at.y + up, at.z + 2 * get(pc + 0x2A8) };
        if (!loaded(next.x, next.z)) { next.x = at.x; next.z = at.z; }
        next.y = next.y > s_floor + 3000 ? s_floor + 3000 : next.y < s_floor - 300 ? s_floor - 300 : next.y;
        set_place(pc, next);
    } else {
        walking = false;
        return false;
    }
    walking = s_noclip;
    for (uint32_t fall : { 0x4D0u, 0x4E4u, 0x594u }) vm_write32(pc + fall, 0);
    return true;
}

void tj_cheats_frame(uint32_t mode)
{
    static vec last; static uint32_t who; static bool through;
    const uint32_t pc = mode == 2 ? vm_read32(PLAYER) : 0;
    const int deed = s_deed.exchange(-1);
    if (!pc) {
        if (deed >= 0) s_answer = "Only in play";
        s_trip.pc = 0; who = 0; through = false;
        return;
    }
    if (who != pc) { who = pc; last = place(pc); s_trip.pc = 0; }
    const vec at = place(pc);
    const float dx = at.x - last.x, dz = at.z - last.z, moved = sqrtf(dx * dx + dz * dz);
    last = at;
    if (!s_trip.pc && moved > 2 && moved < 200) s_ahead = { dx / moved, 0, dz / moved };
    if (s_trip.pc && s_trip.there) {
        s_trip.pc = 0;
        if (!land(pc, at) && !land(pc, s_trip.from)) set_place(pc, at);
    }
    const bool now = s_noclip;
    if (through && !now && !land(pc, { at.x, s_floor, at.z })) set_place(pc, at);
    through = now;
    if (deed < 0) return;
    const int value = deed & 0xFFFF;
    const char* answer = deed >> 16 == TJ_GIVE_ITEM ? give(value) : deed >> 16 == TJ_SPAWN_ANIMAL ? spawn(pc, value) : teleport(pc, value);
    fprintf(stderr, "[TJ-CHEAT] %d %d: %s\n", deed >> 16, value, answer);
    s_answer = answer;
}
