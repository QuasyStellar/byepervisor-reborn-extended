#include <stdio.h>
#include <stdint.h>

#include <ps5/kernel.h>

#include "util.h"
#include "verify_tier.h"

/*
 * BYPV_TIER-aware verification of the live VMCB strike state.
 * See break_hv_payload/break_hv.c for the matching constants; we keep
 * this file in sync manually so main.c doesn't need to include the
 * payload sources.
 */

#ifndef BYPV_TIER
#define BYPV_TIER 1
#endif

/* VMCB field offsets */
#define VMCB_INTERCEPT_CR  0x00
#define VMCB_INTERCEPT_EX  0x08
#define VMCB_INTERCEPT_V3  0x0C
#define VMCB_INTERCEPT_V4  0x10

/* TIER 3+ expected clears in the EX intercept dword. */
#if BYPV_TIER >= 3
#  define EX_CLR ( (1u<<8) | (1u<<13) | (1u<<14) | (1u<<18) )
#else
#  define EX_CLR 0u
#endif
#define VMCB_IOPM_BASE_PA  0x40
#define VMCB_MSRPM_BASE_PA 0x48
#define VMCB_ASID          0x58
#define VMCB_TLB_CONTROL   0x5C
#define VMCB_NESTED_CTRL   0x90
#define VMCB_NESTED_CR3    0xB0
#define VMCB_CLEAN         0xC0

/* TIER masks (must match break_hv.c) */
#define VEC3_T1 ( (1u<<5)|(1u<<22)|(1u<<23)|(1u<<24)|(1u<<25) )
#define VEC4_T1 ( (1u<<9) )
#define CR_T1   ( (1u<<16)|(1u<<20) )

#define VEC3_T2 ( (1u<<14) )
#define VEC4_T2 ( (1u<<7)|(1u<<10)|(1u<<11)|(1u<<12) )
#ifndef BYPV_KEEP_CR3W
#define BYPV_KEEP_CR3W 0
#endif
#if BYPV_KEEP_CR3W
#  define CR_T2 ( (1u<<0)|(1u<<3)|(1u<<4)|(1u<<8) )
#else
#  define CR_T2 ( (1u<<0)|(1u<<3)|(1u<<4)|(1u<<8)|(1u<<19) )
#endif

#define VEC3_T3 ( (1u<<27)|(1u<<28) )

#if BYPV_TIER >= 3
#  define VEC3_CLR (VEC3_T1 | VEC3_T2 | VEC3_T3)
#  define VEC4_CLR (VEC4_T1 | VEC4_T2)
#  define CR_CLR   (CR_T1   | CR_T2)
#elif BYPV_TIER == 2
#  define VEC3_CLR (VEC3_T1 | VEC3_T2)
#  define VEC4_CLR (VEC4_T1 | VEC4_T2)
#  define CR_CLR   (CR_T1   | CR_T2)
#elif BYPV_TIER == 1
#  define VEC3_CLR (VEC3_T1)
#  define VEC4_CLR (VEC4_T1)
#  define CR_CLR   (CR_T1)
#else
#  define VEC3_CLR 0u
#  define VEC4_CLR 0u
#  define CR_CLR   0u
#endif

/* Always expect NESTED_CTRL == 8 after a strike.  See break_hv.c for
 * why GMET (bit 3) is never cleared on this firmware. */
#define NCTL_TARGET 8ULL

#define SCAN_LO   0x62A00000ULL
#define SCAN_HI   0x63800000ULL
#define SCAN_STEP 0x1000ULL

/* dmap base helper: same recursive mapping used in kdlsym.c / verify.c */
static uint64_t vt_dmap(void)
{
  extern unsigned long KERNEL_ADDRESS_DMAP_BASE;
  return KERNEL_ADDRESS_DMAP_BASE;
}

static int bitmap_is_zero_sample(uint64_t dmap_va, uint32_t len)
{
  /* Sample several offsets rather than scan whole page via kread. */
  const uint32_t off_set[] = { 0, 0x100, 0x400, 0x800, 0x1000, 0x1800 };
  for (unsigned i = 0; i < sizeof(off_set)/sizeof(off_set[0]); i++) {
    if (off_set[i] >= len) break;
    uint64_t v = kread64(dmap_va + off_set[i]);
    if (v != 0) return 0;
  }
  return 1;
}

int verify_tier_state(void)
{
  uint64_t dmap = vt_dmap();
  uint32_t live_count = 0;
  uint32_t good_count = 0;
  uint32_t first_bad = 0;

  printf("\n=== VMCB verify (BYPV_TIER=%d) ===\n", BYPV_TIER);
  printf("[v] expected: NESTED_CTRL=0x%lx VEC3_clr=0x%x VEC4_clr=0x%x CR_clr=0x%x EX_clr=0x%x\n",
         (unsigned long)NCTL_TARGET, VEC3_CLR, VEC4_CLR, CR_CLR, EX_CLR);
  printf("[v] scan PA 0x%lx..0x%lx via dmap 0x%lx\n",
         (unsigned long)SCAN_LO, (unsigned long)SCAN_HI,
         (unsigned long)dmap);

  for (uint64_t pa = SCAN_LO; pa < SCAN_HI; pa += SCAN_STEP) {
    uint64_t p = dmap + pa;
    uint64_t nctl = kread64(p + VMCB_NESTED_CTRL);
    uint64_t ncr3 = kread64(p + VMCB_NESTED_CR3);
    uint64_t iopm = kread64(p + VMCB_IOPM_BASE_PA);
    uint32_t asid = kread32(p + VMCB_ASID);

    /* "live VMCB" shape: ncr3 and iopm page-aligned in SCAN range,
     * asid 1..15, nctl in {9, 8, 0}. */
    if (!(nctl == 9 || nctl == 8 || nctl == 0)) continue;
    if (asid == 0 || asid >= 16) continue;
    if ((ncr3 & 0xfff) != 0 || ncr3 < SCAN_LO || ncr3 >= SCAN_HI) continue;
    if ((iopm & 0xfff) != 0 || iopm < SCAN_LO || iopm >= SCAN_HI) continue;

    live_count++;

    uint32_t vec3 = kread32(p + VMCB_INTERCEPT_V3);
    uint32_t vec4 = kread32(p + VMCB_INTERCEPT_V4);
    uint32_t cr   = kread32(p + VMCB_INTERCEPT_CR);
    uint32_t ex   = kread32(p + VMCB_INTERCEPT_EX);
    uint8_t  tlbc = (uint8_t)(kread32(p + VMCB_TLB_CONTROL) & 0xff);
    uint32_t clean = kread32(p + VMCB_CLEAN);

    /* Note: CLEAN and TLB_CONTROL are HV-managed per-VMRUN fields.
     * CLEAN is reset to 0xffffffff by HV after a successful run
     * ("all state cached"), and TLB_CONTROL is single-shot - HV
     * resets it after honouring the request.  So neither is a real
     * failure signal here; we log them for context only. */
    int ok = 1;
    if (nctl != NCTL_TARGET) ok = 0;
    if ((vec3 & VEC3_CLR) != 0) ok = 0;
    if ((vec4 & VEC4_CLR) != 0) ok = 0;
    if ((cr   & CR_CLR)   != 0) ok = 0;
    if ((ex   & EX_CLR)   != 0) ok = 0;

#if BYPV_TIER >= 3
    int iopm_zero  = bitmap_is_zero_sample(dmap + iopm, 0x3000);
    uint64_t msrpm = kread64(p + VMCB_MSRPM_BASE_PA);
    int msrpm_zero = bitmap_is_zero_sample(dmap + msrpm, 0x2000);
    if (!iopm_zero || !msrpm_zero) ok = 0;
#endif

    if (ok) {
      good_count++;
    } else if (first_bad == 0) {
      first_bad = (uint32_t)pa;
      printf("[v] BAD @ pa=0x%08x asid=%u nctl=0x%lx vec3=0x%08x vec4=0x%08x cr=0x%08x ex=0x%08x (tlbc=0x%02x clean=0x%x - informational)\n",
             (uint32_t)pa, asid, (unsigned long)nctl, vec3, vec4, cr, ex, tlbc, clean);
#if BYPV_TIER >= 3
      printf("[v]     iopm_zero_sample=%d msrpm_zero_sample=%d\n",
             iopm_zero, msrpm_zero);
#endif
    }
  }

  printf("[v] live VMCBs: %u    matching TIER %d: %u\n",
         live_count, BYPV_TIER, good_count);

  if (live_count == good_count && live_count > 0) {
    printf("[v] ==== ALL OK (%u/%u VMCBs match expected TIER %d) ====\n",
           good_count, live_count, BYPV_TIER);
    return 0;
  }

  printf("[v] ==== NOT OK  %u/%u VMCBs match expected TIER %d (first bad @ 0x%x) ====\n",
         good_count, live_count, BYPV_TIER, first_bad);
  return 1;
}
