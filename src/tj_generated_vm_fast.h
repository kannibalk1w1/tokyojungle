/*
 * Inline guest-memory accessors for the generated PPU chunks
 * (TJ_ENABLE_GENERATED_VM_FAST_ACCESS). The generated code issues millions of
 * plain scalar guest loads and stores a frame; the runtime's out-of-line
 * vm_read and vm_write functions (ppu_loader.cpp) carry many env-gated diagnostics on
 * every call. This header replaces them with direct big-endian accesses for
 * the translation units that include it. YDKJ_WWATCH stores (ppu_wwatch_word)
 * and the GCM ref-poll read (0x03002008) still go to the runtime.
 *
 * Self-contained so it can be force-included after the lifter's own
 * ppu_recomp.h (which declares the runtime accessors and its own ppu_context):
 * include it AFTER the vm_* declarations, since it turns them into macros.
 */
#pragma once
#include <stdint.h>
#include "tj_ppu_simd.h"
#if defined(_MSC_VER) && !defined(__clang__)
#include "ps3emu/endian.h"
#define tj_bswap16 ps3_bswap16
#define tj_bswap32 ps3_bswap32
#define tj_bswap64 ps3_bswap64
#else
#define tj_bswap16 __builtin_bswap16
#define tj_bswap32 __builtin_bswap32
#define tj_bswap64 __builtin_bswap64
#endif

#ifdef __cplusplus
extern "C" {
#endif
extern uint8_t* vm_base;
/* Initialized before a PPU context runs. UINT64_MAX disables the opt-in watch. */
extern uint64_t ppu_wwatch_word;
uint8_t  vm_read8 (uint64_t addr);
uint16_t vm_read16(uint64_t addr);
uint32_t vm_read32(uint64_t addr);
uint64_t vm_read64(uint64_t addr);
void     vm_write8 (uint64_t addr, uint8_t  val);
void     vm_write16(uint64_t addr, uint16_t val);
void     vm_write32(uint64_t addr, uint32_t val);
void     vm_write64(uint64_t addr, uint64_t val);
#ifdef __cplusplus
}
#endif
#ifdef TJ_VM_BASE_CONST
/* Same storage as vm_base (linker --defsym). It is set once before any guest
 * code runs, so generated code may read it as a constant and keep it in a
 * register across guest stores. */
extern "C" uint8_t* const tj_vm_base_const;
#define vm_base tj_vm_base_const
#endif
#if defined(__GNUC__) || defined(__clang__)
#define TJ_VM_INLINE static inline __attribute__((always_inline))
#else
#define TJ_VM_INLINE static __forceinline
#endif
/* x86 and AArch64 load and store any alignment in one instruction, so the
 * byte-by-byte paths below are only for other hosts and compilers. */
#if (defined(__GNUC__) || defined(__clang__)) && \
    (defined(__x86_64__) || defined(__aarch64__))
#define TJ_VM_UNALIGNED_OK 1
typedef uint16_t __attribute__((aligned(1))) tj_vm_u16;
typedef uint32_t __attribute__((aligned(1))) tj_vm_u32;
typedef uint64_t __attribute__((aligned(1))) tj_vm_u64;
#else
#define TJ_VM_UNALIGNED_OK 0
typedef uint16_t tj_vm_u16;
typedef uint32_t tj_vm_u32;
typedef uint64_t tj_vm_u64;
#endif

/* The YDKJ_WWATCH store watch costs a load and two compares per guest store.
 * Build with TJ_GENERATED_VM_WWATCH to have it in generated code. */
TJ_VM_INLINE bool tj_generated_vm_store_is_watched(uint32_t ea, uint32_t width)
{
#if !defined(TJ_GENERATED_VM_WWATCH) && TJ_VM_UNALIGNED_OK
    (void)ea; (void)width;
    return false;
#else
    /* The first comparison also excludes the disabled UINT64_MAX sentinel.
     * Use wide range arithmetic so a high guest address cannot wrap to zero. */
    const uint64_t watched_word = ppu_wwatch_word;
    return watched_word < (uint64_t)ea + width &&
           (uint64_t)ea < watched_word + 4u;
#endif
}

static inline uint8_t tj_generated_vm_volatile_load8(const uint8_t* address)
{
#if defined(_MSC_VER)
    return (uint8_t)__iso_volatile_load8(
        reinterpret_cast<const volatile __int8*>(address));
#else
    return *(volatile const uint8_t*)address;
#endif
}

static inline uint16_t tj_generated_vm_volatile_load16(const uint8_t* address)
{
#if defined(_MSC_VER)
    return (uint16_t)__iso_volatile_load16(
        reinterpret_cast<const volatile __int16*>(address));
#else
    return *(volatile const tj_vm_u16*)address;
#endif
}

static inline uint32_t tj_generated_vm_volatile_load32(const uint8_t* address)
{
#if defined(_MSC_VER)
    return (uint32_t)__iso_volatile_load32(
        reinterpret_cast<const volatile __int32*>(address));
#else
    return *(volatile const tj_vm_u32*)address;
#endif
}

static inline uint64_t tj_generated_vm_volatile_load64(const uint8_t* address)
{
#if defined(_MSC_VER)
    return (uint64_t)__iso_volatile_load64(
        reinterpret_cast<const volatile __int64*>(address));
#else
    return *(volatile const tj_vm_u64*)address;
#endif
}

static inline void tj_generated_vm_volatile_store8(uint8_t* address, uint8_t value)
{
#if defined(_MSC_VER)
    __iso_volatile_store8(reinterpret_cast<volatile __int8*>(address), (__int8)value);
#else
    *(volatile uint8_t*)address = value;
#endif
}

static inline void tj_generated_vm_volatile_store16(uint8_t* address, uint16_t value)
{
#if defined(_MSC_VER)
    __iso_volatile_store16(reinterpret_cast<volatile __int16*>(address), (__int16)value);
#else
    *(volatile tj_vm_u16*)address = value;
#endif
}

static inline void tj_generated_vm_volatile_store32(uint8_t* address, uint32_t value)
{
#if defined(_MSC_VER)
    __iso_volatile_store32(reinterpret_cast<volatile __int32*>(address), (__int32)value);
#else
    *(volatile tj_vm_u32*)address = value;
#endif
}

static inline void tj_generated_vm_volatile_store64(uint8_t* address, uint64_t value)
{
#if defined(_MSC_VER)
    __iso_volatile_store64(reinterpret_cast<volatile __int64*>(address), (__int64)value);
#else
    *(volatile tj_vm_u64*)address = value;
#endif
}

TJ_VM_INLINE uint8_t tj_generated_vm_read8(uint64_t addr)
{
    const uint32_t ea = (uint32_t)addr;
    return tj_generated_vm_volatile_load8(vm_base + ea);
}

TJ_VM_INLINE uint16_t tj_generated_vm_read16(uint64_t addr)
{
    const uint32_t ea = (uint32_t)addr;
    if (TJ_VM_UNALIGNED_OK || (ea & 1u) == 0)
        return tj_bswap16(tj_generated_vm_volatile_load16(vm_base + ea));
    volatile const uint8_t* bytes = vm_base + ea;
    return ((uint16_t)bytes[0] << 8) | bytes[1];
}

TJ_VM_INLINE uint32_t tj_generated_vm_read32(uint64_t addr)
{
    const uint32_t ea = (uint32_t)addr;
    /* cellGcmFinish relies on the runtime's paced ref publication on poll. */
    if (ea == 0x03002008u) [[unlikely]]
        return vm_read32(addr);
    if (TJ_VM_UNALIGNED_OK || (ea & 3u) == 0)
        return tj_bswap32(tj_generated_vm_volatile_load32(vm_base + ea));
    volatile const uint8_t* bytes = vm_base + ea;
    return ((uint32_t)bytes[0] << 24) |
           ((uint32_t)bytes[1] << 16) |
           ((uint32_t)bytes[2] << 8) |
           bytes[3];
}

TJ_VM_INLINE uint64_t tj_generated_vm_read64(uint64_t addr)
{
    const uint32_t ea = (uint32_t)addr;
    if (TJ_VM_UNALIGNED_OK || (ea & 7u) == 0)
        return tj_bswap64(tj_generated_vm_volatile_load64(vm_base + ea));
    volatile const uint8_t* bytes = vm_base + ea;
    return ((uint64_t)bytes[0] << 56) |
           ((uint64_t)bytes[1] << 48) |
           ((uint64_t)bytes[2] << 40) |
           ((uint64_t)bytes[3] << 32) |
           ((uint64_t)bytes[4] << 24) |
           ((uint64_t)bytes[5] << 16) |
           ((uint64_t)bytes[6] << 8) |
           bytes[7];
}

TJ_VM_INLINE void tj_generated_vm_write8(uint64_t addr, uint8_t value)
{
    const uint32_t ea = (uint32_t)addr;
    if (tj_generated_vm_store_is_watched(ea, 1)) [[unlikely]] {
        vm_write8(ea, value);
        return;
    }
    tj_generated_vm_volatile_store8(vm_base + ea, value);
}

TJ_VM_INLINE void tj_generated_vm_write16(uint64_t addr, uint16_t value)
{
    const uint32_t ea = (uint32_t)addr;
    if (tj_generated_vm_store_is_watched(ea, 2)) [[unlikely]] {
        vm_write16(ea, value);
        return;
    }
    if (TJ_VM_UNALIGNED_OK || (ea & 1u) == 0) {
        tj_generated_vm_volatile_store16(vm_base + ea, tj_bswap16(value));
        return;
    }
    volatile uint8_t* bytes = vm_base + ea;
    bytes[0] = (uint8_t)(value >> 8);
    bytes[1] = (uint8_t)value;
}

TJ_VM_INLINE void tj_generated_vm_write32(uint64_t addr, uint32_t value)
{
    const uint32_t ea = (uint32_t)addr;
    if (tj_generated_vm_store_is_watched(ea, 4)) [[unlikely]] {
        vm_write32(ea, value);
        return;
    }
    if (TJ_VM_UNALIGNED_OK || (ea & 3u) == 0) {
        tj_generated_vm_volatile_store32(vm_base + ea, tj_bswap32(value));
        return;
    }
    volatile uint8_t* bytes = vm_base + ea;
    bytes[0] = (uint8_t)(value >> 24);
    bytes[1] = (uint8_t)(value >> 16);
    bytes[2] = (uint8_t)(value >> 8);
    bytes[3] = (uint8_t)value;
}

TJ_VM_INLINE void tj_generated_vm_write64(uint64_t addr, uint64_t value)
{
    const uint32_t ea = (uint32_t)addr;
    if (tj_generated_vm_store_is_watched(ea, 8)) [[unlikely]] {
        vm_write64(ea, value);
        return;
    }
    if (TJ_VM_UNALIGNED_OK || (ea & 7u) == 0) {
        tj_generated_vm_volatile_store64(vm_base + ea, tj_bswap64(value));
        return;
    }
    volatile uint8_t* bytes = vm_base + ea;
    bytes[0] = (uint8_t)(value >> 56);
    bytes[1] = (uint8_t)(value >> 48);
    bytes[2] = (uint8_t)(value >> 40);
    bytes[3] = (uint8_t)(value >> 32);
    bytes[4] = (uint8_t)(value >> 24);
    bytes[5] = (uint8_t)(value >> 16);
    bytes[6] = (uint8_t)(value >> 8);
    bytes[7] = (uint8_t)value;
}

#define vm_read8(addr)       tj_generated_vm_read8((uint64_t)(addr))
#define vm_read16(addr)      tj_generated_vm_read16((uint64_t)(addr))
#define vm_read32(addr)      tj_generated_vm_read32((uint64_t)(addr))
#define vm_read64(addr)      tj_generated_vm_read64((uint64_t)(addr))
#define vm_write8(addr, v)   tj_generated_vm_write8((uint64_t)(addr), (v))
#define vm_write16(addr, v)  tj_generated_vm_write16((uint64_t)(addr), (v))
#define vm_write32(addr, v)  tj_generated_vm_write32((uint64_t)(addr), (v))
#define vm_write64(addr, v)  tj_generated_vm_write64((uint64_t)(addr), (v))
