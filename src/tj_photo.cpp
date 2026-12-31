/* Photo mode: the world stands still and the camera is yours. Also the switch for the blurred background.
 *
 * The game still has its developers' free camera: state 14 of the play object (0xA6ED20) draws the scene but does not
 * run the simulation. Its own steering moves the players along and starts animation tests, so post_lift.py replaces
 * that function (func_000CF218) by tj_photo_frame. The camera is at *0xBCBA44: +0x00 kind (1 = looks at a point),
 * +0x10 position, +0x20 the point. Play has its own at 0x3CC480, laid out the same: the first photo starts there.
 * The game's usual camera is computed first, so what is written here counts. */
#include "tj_photo.h"
#include "tj_cheats.h"
#include "recomp_bridge.h"
#ifdef TJ_ENABLE_VULKAN_BRIDGE
#include "rsx_vk_bridge.h"
#endif

#include <atomic>
#include <math.h>
#include <string.h>

extern "C" uint32_t cellPadHostSticks(void);        /* lx, ly, rx, ry from the highest byte down; 128 = centre */

namespace {
enum : uint32_t { WORLD = 0xA6ED20, CAMERA = 0xBCBA44, PLAYER = 0x3D0920, PLAY_CAMERA = 0x3CC480 };
enum { FREE = 14 };
std::atomic<bool> s_want, s_on, s_soft{ true };
std::atomic<float> s_zoom{ 1 };
float s_place[3], s_yaw, s_pitch;
uint32_t s_before[16];

float get(uint32_t ea) { const uint32_t v = vm_read32(ea); float f; memcpy(&f, &v, 4); return f; }
void put(uint32_t ea, float f) { uint32_t v; memcpy(&v, &f, 4); vm_write32(ea, v); }
float axis(uint32_t v) { const float a = ((float)(v & 0xFF) - 128) / 127; return fabsf(a) < 0.12f ? 0 : a * fabsf(a); }

void hud(bool hidden)
{
#ifdef TJ_ENABLE_VULKAN_BRIDGE
    rsx_vkb_request_ui_hidden(hidden);
#else
    (void)hidden;
#endif
}
}

bool tj_photo_on() { return s_on || s_want; }
void tj_photo_ask(bool on) { s_want = on; }
float tj_photo_zoom() { return s_on ? s_zoom.load() : 1; }
void tj_photo_blur(bool on) { s_soft = on; }
/* post_lift.py asks in func_00018C2C, the picture's last touches: nonzero leaves the blurred background out. */
bool tj_photo_sharp() { return !s_soft; }

/* Guest main thread, once a frame, in every state: enters and leaves. */
void tj_photo_update(uint32_t mode)
{
    const uint32_t state = vm_read32(WORLD), camera = vm_read32(CAMERA);
    if (s_on && (state != FREE || !s_want)) {
        if (state == FREE) {
            for (uint32_t i = 0; i < 16; i++) vm_write32(camera + 4 * i, s_before[i]);
            vm_write32(WORLD, 0);
        }
        s_on = false; s_want = false;
        hud(false);
        return;
    }
    if (s_on || !s_want) return;
    /* Only from plain play: not while the area changes, in a pause screen or with nobody alive. */
    if (mode != 2 || state || !camera || !vm_read32(PLAYER) || vm_read32(WORLD + 0x34) || vm_read32(0xBB2164) == 3) { s_want = false; return; }
    for (uint32_t i = 0; i < 16; i++) s_before[i] = vm_read32(camera + 4 * i);
    float off = 0;
    for (uint32_t i = 0; i < 3; i++) { const float d = get(PLAY_CAMERA + 0x10 + 4 * i) - get(vm_read32(PLAYER) + 0x2F0 + 4 * i); off += d * d; }
    const uint32_t from = off < 3000.f * 3000.f ? PLAY_CAMERA : camera;
    float d[3];
    for (uint32_t i = 0; i < 3; i++) { s_place[i] = get(from + 0x10 + 4 * i); d[i] = get(from + 0x20 + 4 * i) - s_place[i]; }
    s_yaw = atan2f(d[0], d[2]); s_pitch = atan2f(d[1], sqrtf(d[0] * d[0] + d[2] * d[2]));
    s_zoom = 1;
    vm_write32(WORLD, FREE);
    s_on = true;
    hud(true);
}

/* In place of the developers' steering, in state 14 only. */
void tj_photo_frame()
{
    if (!s_on) return;
    const uint32_t camera = vm_read32(CAMERA), sticks = cellPadHostSticks(), pc = vm_read32(PLAYER);
    const unsigned held = tj_menu_held();
    const float side = axis(sticks >> 24), ahead = -axis(sticks >> 16), turn = axis(sticks >> 8), tilt = -axis(sticks);
    float zoom = s_zoom * (held & 1u << 11 ? 1.015f : 1) / (held & 1u << 10 ? 1.015f : 1);          /* R1, L1 */
    s_zoom = zoom = zoom < 0.6f ? 0.6f : zoom > 5 ? 5 : zoom;
    s_yaw -= turn * 0.028f / zoom; s_pitch += tilt * 0.02f / zoom;
    s_pitch = s_pitch > 1.45f ? 1.45f : s_pitch < -1.45f ? -1.45f : s_pitch;
    const float look[3] = { sinf(s_yaw) * cosf(s_pitch), sinf(s_pitch), cosf(s_yaw) * cosf(s_pitch) };
    const float speed = held & 1u << 15 ? 40.f : 12.f, up = (held & 1u << 9 ? 1.f : 0.f) - (held & 1u << 8 ? 1.f : 0.f);   /* square: fast; R2, L2 */
    float to[3] = { s_place[0] + speed * (look[0] * ahead - cosf(s_yaw) * side), s_place[1] + speed * (look[1] * ahead + up),
                    s_place[2] + speed * (look[2] * ahead + sinf(s_yaw) * side) };
    /* Further away the city is not loaded, or is taken away. */
    float far = 0;
    for (uint32_t i = 0; i < 3; i++) { const float d = to[i] - get(pc + 0x2F0 + 4 * i); far += d * d; }
    if (far < 3000.f * 3000.f && to[1] > get(pc + 0x2F4) + 15) memcpy(s_place, to, sizeof to);
    vm_write32(camera, 1);
    for (uint32_t i = 0; i < 3; i++) { put(camera + 0x10 + 4 * i, s_place[i]); put(camera + 0x20 + 4 * i, s_place[i] + 1000 * look[i]); }
}
