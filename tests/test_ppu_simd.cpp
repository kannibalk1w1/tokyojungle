/* src/tj_ppu_simd.h against the lifter's per-element forms, bit for bit. */
#include "../src/tj_ppu_simd.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static uint32_t swap32(uint32_t v) { return v >> 24 | (v >> 8 & 0xFF00u) | (v << 8 & 0xFF0000u) | v << 24; }
static void ld(const void* v, float o[4]) { uint32_t w[4]; memcpy(w, v, 16); for (auto& x : w) x = swap32(x); memcpy(o, w, 16); }
static void st(void* v, const float in[4]) { uint32_t w[4]; memcpy(w, in, 16); for (auto& x : w) x = swap32(x); memcpy(v, w, 16); }
static uint32_t rnd() { static uint64_t s = 88172645463325252ull; s ^= s << 13; s ^= s >> 7; s ^= s << 17; return (uint32_t)(s >> 16); }
static uint32_t value()
{
    static const uint32_t edge[] = { 0, 0x80000000u, 0x7F800000u, 0xFF800000u, 1, 0x007FFFFFu, 0x3F800000u, 0xBF800000u, 0x7F7FFFFFu };
    const uint32_t r = rnd();
    if (r % 8 == 0) return edge[rnd() % 9];
    if (r % 8 < 5) return (rnd() & 0x807FFFFFu) | ((110u + rnd() % 35u) << 23);
    uint32_t v = rnd();
    return (v & 0x7F800000u) == 0x7F800000u ? v & 0xFF800000u : v;     /* infinities, no NaN operands */
}
static int same(const uint8_t* x, const uint8_t* y, bool real)
{
    if (!memcmp(x, y, 16)) return 1;
    if (!real) return 0;
    float a[4], b[4]; ld(x, a); ld(y, b);
    for (int i = 0; i < 4; i++) if (memcmp(&a[i], &b[i], 4) && !(a[i] != a[i] && b[i] != b[i])) return 0;
    return 1;
}
#define REAL(name, call, expr) { float d[4]; for (int i = 0; i < 4; i++) d[i] = expr; st(want, d); call; \
    if (!same(got, want, true)) { printf("%s differs\n", name); return 1; } }
#define MASK(name, call, op) { uint32_t d[4]; for (int i = 0; i < 4; i++) d[i] = a[i] op b[i] ? ~0u : 0u; memcpy(want, d, 16); call; \
    if (!same(got, want, false)) { printf("%s differs\n", name); return 1; } }
#define SHIFT(n) { uint8_t t[32]; memcpy(t, A, 16); memcpy(t + 16, B, 16); tj_vsldoi(got, A, B, n); \
    if (memcmp(got, t + n, 16)) { printf("vsldoi %d differs\n", n); return 1; } }

int main()
{
    alignas(16) uint8_t mem[64];
    for (int n = 0; n < 2000000; n++) {
        uint8_t A[16], B[16], C[16], got[16], want[16];
        for (int i = 0; i < 4; i++) {
            uint32_t x = swap32(value()), y = swap32(value()), z = swap32(value());
            if (rnd() % 8 == 0) y = x;
            memcpy(A + 4 * i, &x, 4); memcpy(B + 4 * i, &y, 4); memcpy(C + 4 * i, &z, 4);
        }
        float a[4], b[4], c[4]; ld(A, a); ld(B, b); ld(C, c);
        REAL("vmadd", tj_vmadd(got, A, B, C), a[i] * c[i] + b[i])
        REAL("vnmsub", tj_vnmsub(got, A, B, C), b[i] - a[i] * c[i])
        REAL("vadd", tj_vadd(got, A, B), a[i] + b[i])
        REAL("vsub", tj_vsub(got, A, B), a[i] - b[i])
        REAL("vmin", tj_vmin(got, A, B), a[i] < b[i] ? a[i] : b[i])
        REAL("vmax", tj_vmax(got, A, B), a[i] > b[i] ? a[i] : b[i])
        REAL("vrsqrt", tj_vrsqrt(got, B), 1.0f / sqrtf(b[i]))
        REAL("vrecip", tj_vrecip(got, B), 1.0f / b[i])
        MASK("vcmpeq", tj_vcmpeq(got, A, B), ==)
        MASK("vcmpgt", tj_vcmpgt(got, A, B), >)
        MASK("vcmpge", tj_vcmpge(got, A, B), >=)
        SHIFT(0) SHIFT(4) SHIFT(8) SHIFT(12)
        for (auto& m : mem) m = (uint8_t)rnd();
        const uint32_t ea = rnd() % 48, sh = ea & 15;
        for (uint32_t i = 0; i < 16; i++) want[i] = sh + i < 16 ? mem[(ea & ~15u) + sh + i] : 0;
        tj_lvlx(got, mem, ea);
        if (memcmp(got, want, 16)) { printf("lvlx differs\n"); return 1; }
        memcpy(got, A, 16); tj_vmadd(got, got, B, got);            /* destination is also a source */
        float d[4]; for (int i = 0; i < 4; i++) d[i] = a[i] * a[i] + b[i];
        st(want, d); if (!same(got, want, true)) { printf("aliased vmadd differs\n"); return 1; }
    }
    puts("ppu simd: ok");
    return 0;
}
