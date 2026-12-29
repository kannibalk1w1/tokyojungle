/* The lifter's VMX operations as 128-bit SIMD, for the generated PPU chunks.
 *
 * scripts/vector_simd.py replaces the lifter's own per-element forms with these
 * calls. Registers keep the PS3 byte order in memory, so each float operation
 * swaps bytes on the way in and out; the compiler cancels the pairs between
 * consecutive operations. Every result is bit-identical to the scalar form
 * (tests/test_ppu_simd.cpp): a multiply-add stays a multiply and an add. */
#pragma once
#include <stdint.h>
#include <string.h>
#if (defined(__x86_64__) || defined(_M_X64)) && (defined(__SSSE3__) || defined(_MSC_VER))
#include <tmmintrin.h>
typedef __m128 tj_v4f;
typedef __m128i tj_v16;
static inline tj_v16 tj_vraw(const void* p) { return _mm_loadu_si128((const __m128i*)p); }
static inline void tj_vput(void* p, tj_v16 v) { _mm_storeu_si128((__m128i*)p, v); }
static inline tj_v16 tj_vswap(tj_v16 v)
{ return _mm_shuffle_epi8(v, _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12)); }
static inline tj_v4f tj_vf(const void* p) { return _mm_castsi128_ps(tj_vswap(tj_vraw(p))); }
static inline void tj_vfput(void* p, tj_v4f v) { tj_vput(p, tj_vswap(_mm_castps_si128(v))); }
static inline void tj_vmadd(void* d, const void* a, const void* b, const void* c)
{ tj_vfput(d, _mm_add_ps(_mm_mul_ps(tj_vf(a), tj_vf(c)), tj_vf(b))); }
static inline void tj_vnmsub(void* d, const void* a, const void* b, const void* c)
{ tj_vfput(d, _mm_sub_ps(tj_vf(b), _mm_mul_ps(tj_vf(a), tj_vf(c)))); }
static inline void tj_vadd(void* d, const void* a, const void* b) { tj_vfput(d, _mm_add_ps(tj_vf(a), tj_vf(b))); }
static inline void tj_vsub(void* d, const void* a, const void* b) { tj_vfput(d, _mm_sub_ps(tj_vf(a), tj_vf(b))); }
static inline void tj_vmin(void* d, const void* a, const void* b) { tj_vfput(d, _mm_min_ps(tj_vf(a), tj_vf(b))); }
static inline void tj_vmax(void* d, const void* a, const void* b) { tj_vfput(d, _mm_max_ps(tj_vf(a), tj_vf(b))); }
static inline void tj_vrsqrt(void* d, const void* b)
{ tj_vfput(d, _mm_div_ps(_mm_set1_ps(1.0f), _mm_sqrt_ps(tj_vf(b)))); }
static inline void tj_vrecip(void* d, const void* b) { tj_vfput(d, _mm_div_ps(_mm_set1_ps(1.0f), tj_vf(b))); }
/* Masks are all ones or all zeros: no byte order. */
static inline void tj_vcmpeq(void* d, const void* a, const void* b)
{ tj_vput(d, _mm_castps_si128(_mm_cmpeq_ps(tj_vf(a), tj_vf(b)))); }
static inline void tj_vcmpgt(void* d, const void* a, const void* b)
{ tj_vput(d, _mm_castps_si128(_mm_cmpgt_ps(tj_vf(a), tj_vf(b)))); }
static inline void tj_vcmpge(void* d, const void* a, const void* b)
{ tj_vput(d, _mm_castps_si128(_mm_cmpge_ps(tj_vf(a), tj_vf(b)))); }
#define tj_vsldoi(d, a, b, sh) tj_vput(d, _mm_alignr_epi8(tj_vraw(b), tj_vraw(a), sh))
/* lvlx: the bytes from ea to the end of its quadword, then zeros. */
static inline void tj_lvlx(void* d, const uint8_t* base, uint64_t ea)
{
    const tj_v16 k = _mm_add_epi8(_mm_setr_epi8(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15),
                                  _mm_set1_epi8((char)((ea & 15u) + 0x70)));   /* past 15: top bit set, a zero */
    tj_vput(d, _mm_shuffle_epi8(tj_vraw(base + (uint32_t)(ea & ~0xFULL)), k));
}
#else
#include <math.h>
static inline uint32_t tj_vswap32(uint32_t v)
{ return v >> 24 | (v >> 8 & 0xFF00u) | (v << 8 & 0xFF0000u) | v << 24; }
static inline void tj_vf4(const void* p, float o[4])
{ uint32_t w[4]; memcpy(w, p, 16); for (int i = 0; i < 4; i++) w[i] = tj_vswap32(w[i]); memcpy(o, w, 16); }
static inline void tj_vfput4(void* p, const float o[4])
{ uint32_t w[4]; memcpy(w, o, 16); for (int i = 0; i < 4; i++) w[i] = tj_vswap32(w[i]); memcpy(p, w, 16); }
#define TJ_VOP(name, expr) static inline void name(void* d_, const void* a_, const void* b_, const void* c_) \
    { float a[4], b[4], c[4], d[4]; tj_vf4(a_, a); tj_vf4(b_, b); tj_vf4(c_, c); (void)a; (void)c; \
      for (int i = 0; i < 4; i++) d[i] = expr; tj_vfput4(d_, d); }
TJ_VOP(tj_vmadd, a[i] * c[i] + b[i])
TJ_VOP(tj_vnmsub, b[i] - a[i] * c[i])
TJ_VOP(tj_vadd3, a[i] + b[i])
TJ_VOP(tj_vsub3, a[i] - b[i])
TJ_VOP(tj_vmin3, a[i] < b[i] ? a[i] : b[i])
TJ_VOP(tj_vmax3, a[i] > b[i] ? a[i] : b[i])
TJ_VOP(tj_vrsqrt3, 1.0f / sqrtf(b[i]))
TJ_VOP(tj_vrecip3, 1.0f / b[i])
#undef TJ_VOP
#define tj_vadd(d, a, b) tj_vadd3(d, a, b, b)
#define tj_vsub(d, a, b) tj_vsub3(d, a, b, b)
#define tj_vmin(d, a, b) tj_vmin3(d, a, b, b)
#define tj_vmax(d, a, b) tj_vmax3(d, a, b, b)
#define tj_vrsqrt(d, b) tj_vrsqrt3(d, b, b, b)
#define tj_vrecip(d, b) tj_vrecip3(d, b, b, b)
#define TJ_VCMP(name, op) static inline void name(void* d_, const void* a_, const void* b_) \
    { float a[4], b[4]; uint32_t d[4]; tj_vf4(a_, a); tj_vf4(b_, b); \
      for (int i = 0; i < 4; i++) d[i] = a[i] op b[i] ? ~0u : 0u; memcpy(d_, d, 16); }
TJ_VCMP(tj_vcmpeq, ==)
TJ_VCMP(tj_vcmpgt, >)
TJ_VCMP(tj_vcmpge, >=)
#undef TJ_VCMP
static inline void tj_vsldoi(void* d, const void* a, const void* b, int sh)
{ uint8_t t[32]; memcpy(t, a, 16); memcpy(t + 16, b, 16); memcpy(d, t + sh, 16); }
static inline void tj_lvlx(void* d, const uint8_t* base, uint64_t ea)
{ const uint32_t sh = (uint32_t)(ea & 15u); uint8_t o[16] = {0};
  memcpy(o, base + (uint32_t)ea, 16u - sh); memcpy(d, o, 16); }
#endif
