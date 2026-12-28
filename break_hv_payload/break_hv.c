#include <stdint.h>

/*
 * Extended VMCB strike for Byepervisor-1140-extended.
 *
 * Original Reborn strike only cleared NESTED_CTRL bit 0 (NP_ENABLE).
 * This extended version applies tiered intercept defeats.  BYPV_TIER
 * at build time picks how much to defeat (bisecting bad tiers):
 *
 *   BYPV_TIER=0  original behaviour (NP_ENABLE clear, nothing else)
 *   BYPV_TIER=1  + TIER 1 intercept bits
 *   BYPV_TIER=2  + TIER 2 intercept bits
 *   BYPV_TIER=3  + TIER 3 bits + MSRPM/IOPM bitmap clear
 *
 * NESTED_CTRL is always written as 8 (NP cleared, GMET left intact).
 * Clearing GMET on 11.40 crashes the Sony resume path, so the bit is
 * never touched here regardless of tier.
 *
 * 10.40 (AP_MODE_1040) uses the NP-only path proven by the 10.40
 * byepervisor loader: same VMCB scan/identity/cardinality/readback,
 * write NESTED_CTRL = nctl & ~1 (9 -> 8, GMET untouched), CLEAN = 0,
 * and NO TIER 1/2/3 intercept or bitmap changes (those are 11.40-only
 * until separately proven on 10.40).  This AP payload is shared by both
 * firmwares; the loader passes the mode tag in param[7].
 *
 * Production default: BYPV_TIER=3.
 *
 * Source: empirical research report byepervisor_full_options.md
 * (AMD APM Vol 2 rev 3.21 + kernel_1140 opcode scan + x86_vcpu crate
 * 0.5.9 cross-reference).
 *
 *  TIER 1 (safe, high value):
 *    - CR0 WRITE intercept off (lets ring 0 toggle CR0.WP freely)
 *    - CR4 WRITE intercept off (SMEP/SMAP toggle)
 *    - CR0_SEL_WRITE off (paired with CR0 WRITE)
 *    - INVD / WBINVD intercepts off (direct cache control)
 *    - PAUSE / HLT / INVLPG intercepts off
 *    - NESTED_CTRL fully zeroed (also kills GMET bit 3)
 *    - TLB_CONTROL = 1 (defensive flush-all on VMRUN)
 *
 *  TIER 2 (safe, medium value):
 *    - RDTSC / RDTSCP intercepts off + TSC_OFFSET = 0
 *    - MONITOR / MWAIT / MWAIT_CONDITIONAL off
 *    - CR0/CR3/CR4/CR8 READ intercepts off
 *    - CR3 WRITE off (allows kernel-side CR3 swap for cross-proc)
 *
 *  TIER 3 (powerful, enabled unconditionally here because the user
 *  asked for full control):
 *    - MSRPM bitmap cleared (all MSR reads/writes direct)
 *    - IOPM bitmap cleared (all I/O port access direct)
 *    - IOIO_PROT intercept off
 *    - MSR_PROT intercept off
 *
 *  TIER 4 (DO NOT TOUCH - would panic or kill HV):
 *    - VMMCALL (guest kernel uses hv_hcall wrappers, 32 call sites)
 *    - INTR / NMI / SMI / INIT
 *    - CPUID (anti-tamper hash risk)
 *    - EVENTINJ writes
 *    - SHUTDOWN
 *    - VM_CR SVMDIS bit
 */

/* VMCB structural fields (AMD SVM, PS5 11.40 layout). */
#define VMCB_INTERCEPT_CR  0x00
#define VMCB_INTERCEPT_DR  0x04
#define VMCB_INTERCEPT_EX  0x08
#define VMCB_INTERCEPT_V3  0x0C
#define VMCB_INTERCEPT_V4  0x10
#define VMCB_IOPM_BASE_PA  0x40
#define VMCB_MSRPM_BASE_PA 0x48
#define VMCB_TSC_OFFSET    0x50
#define VMCB_ASID          0x58
#define VMCB_TLB_CONTROL   0x5C
#define VMCB_NESTED_CTRL   0x90
#define VMCB_NESTED_CR3    0xB0
#define VMCB_CLEAN         0xC0
#define VMCB_GUEST_CR3     0x550
#define VMCB_GUEST_RIP     0x578

/* IOPM = 12 KiB (3 pages), MSRPM = 8 KiB (2 pages) per AMD APM. */
#define IOPM_SIZE   (12u * 1024u)
#define MSRPM_SIZE  ( 8u * 1024u)

/* AP payload mode tag and result markers (contract with resume hooks). */
#define AP_MODE_1160 0x313631312D504142ULL /* "BAP-1161" (11.40 tiered) */
#define AP_MODE_1040 0x313430312d504142ULL /* "BAP-1041" (10.40 NP-only) */
#define MARK_ENTERED 0x454E544552454431ULL /* "ENTERED1" */
#define MARK_DONE    0x444F4E452D415031ULL /* "DONE-AP1" */
#define MODE_STRIKE  0x31454B4952545356ULL /* "VSTRIKE1" */

/* ---- TIER 1 masks (bits to CLEAR; 0 = no intercept) ---- */
#define VEC3_CLR_T1 ( (1u <<  5)   /* CR0_SEL_WRITE */ \
                    | (1u << 22)   /* INVD          */ \
                    | (1u << 23)   /* PAUSE         */ \
                    | (1u << 24)   /* HLT           */ \
                    | (1u << 25) ) /* INVLPG        */
#define VEC4_CLR_T1 ( (1u <<  9) ) /* WBINVD        */
#define CR_CLR_T1   ( (1u << 16)   /* WRITE_CR0     */ \
                    | (1u << 20) ) /* WRITE_CR4     */

/* ---- TIER 2 masks ---- */
#define VEC3_CLR_T2 ( (1u << 14) ) /* RDTSC         */
#define VEC4_CLR_T2 ( (1u <<  7)   /* RDTSCP        */ \
                    | (1u << 10)   /* MONITOR       */ \
                    | (1u << 11)   /* MWAIT         */ \
                    | (1u << 12) ) /* MWAIT_COND    */
#if BYPV_KEEP_CR3W
#  define CR_CLR_T2 ( (1u <<  0)   /* READ_CR0      */ \
                    | (1u <<  3)   /* READ_CR3      */ \
                    | (1u <<  4)   /* READ_CR4      */ \
                    | (1u <<  8) ) /* READ_CR8      */
#else
#  define CR_CLR_T2 ( (1u <<  0)   /* READ_CR0      */ \
                    | (1u <<  3)   /* READ_CR3      */ \
                    | (1u <<  4)   /* READ_CR4      */ \
                    | (1u <<  8)   /* READ_CR8      */ \
                    | (1u << 19) ) /* WRITE_CR3     */
#endif

/* ---- TIER 3 masks (full-control additions) ---- */
#define VEC3_CLR_T3 ( (1u << 27)   /* IOIO_PROT     */ \
                    | (1u << 28) ) /* MSR_PROT      */
#define VEC4_CLR_T3 0u             /* nothing extra */
#define CR_CLR_T3   0u             /* nothing extra */

#ifndef BYPV_TIER
#define BYPV_TIER 1
#endif

#if BYPV_TIER >= 3
#  define VEC3_CLR_ALL (VEC3_CLR_T1 | VEC3_CLR_T2 | VEC3_CLR_T3)
#  define VEC4_CLR_ALL (VEC4_CLR_T1 | VEC4_CLR_T2 | VEC4_CLR_T3)
#  define CR_CLR_ALL   (CR_CLR_T1   | CR_CLR_T2   | CR_CLR_T3)
#elif BYPV_TIER == 2
#  define VEC3_CLR_ALL (VEC3_CLR_T1 | VEC3_CLR_T2)
#  define VEC4_CLR_ALL (VEC4_CLR_T1 | VEC4_CLR_T2)
#  define CR_CLR_ALL   (CR_CLR_T1   | CR_CLR_T2)
#elif BYPV_TIER == 1
#  define VEC3_CLR_ALL (VEC3_CLR_T1)
#  define VEC4_CLR_ALL (VEC4_CLR_T1)
#  define CR_CLR_ALL   (CR_CLR_T1)
#else
#  define VEC3_CLR_ALL 0u
#  define VEC4_CLR_ALL 0u
#  define CR_CLR_ALL   0u
#endif

/* NESTED_CTRL target: always 8 (NP cleared, GMET bit 3 left intact).
 * Clearing GMET on PS5 11.40 crashes the Sony resume path; since the
 * guest kernel patching work this project enables does not depend on
 * GMET being disabled, the bit is kept. */
#define NESTED_CTRL_TARGET 8ULL

/* BYPV_KEEP_CR3W=1 drops the CR3 WRITE intercept off bit from CR_CLR
 * (TIER 2+).  Use to bisect whether CR3 WRITE direct-exec is breaking
 * resume path address-space tracking. */
#ifndef BYPV_KEEP_CR3W
#define BYPV_KEEP_CR3W 0
#endif

#define read64(p)           (*(volatile uint64_t *)(uintptr_t)(p))
#define read32(p)           (*(volatile uint32_t *)(uintptr_t)(p))
#define write64(p, v)       (*(volatile uint64_t *)(uintptr_t)(p) = (uint64_t)(v))
#define write32(p, v)       (*(volatile uint32_t *)(uintptr_t)(p) = (uint32_t)(v))
#define write8(p, v)        (*(volatile uint8_t  *)(uintptr_t)(p) = (uint8_t)(v))

static __attribute__((noinline)) void vmcb_write64(uint64_t p, uint64_t v)
{
  write64(p, v);
}

static __attribute__((noinline)) void vmcb_write32(uint64_t p, uint32_t v)
{
  write32(p, v);
}

/* Zero a region of memory (used for IOPM / MSRPM clear). Each page is
 * written byte-by-byte to avoid any assumption about alignment or
 * memset availability in the payload-local libc. */
static __attribute__((noinline)) void zero_region(uint64_t start, uint32_t len)
{
  for (uint32_t i = 0; i < len; i++)
    write8(start + i, 0);
}

#define SCAN_LO 0x62A00000ULL
#define SCAN_HI 0x63800000ULL
#define SCAN_STEP 0x1000ULL

/*
 * vmcb_profile_ok identifies a live VMCB among the scanned PA range.
 * Original Reborn test required nctl == 9 (NP_ENABLE | GMET_ENABLE on
 * PS5 11.40).  Any VMCB that has already been struck by a prior pass
 * will show nctl == 0 and must NOT be rejected: it is still a live,
 * valid VMCB, just one we already extended.  So we accept either the
 * unstruck value (9) or the fully-struck value (0) and defer the
 * strictness to the per-pass logic.
 */
static int vmcb_profile_ok(uint64_t p, uint64_t asid, int np_only)
{
  uint64_t nctl = read64(p + VMCB_NESTED_CTRL);
  uint64_t ncr3 = read64(p + VMCB_NESTED_CR3);
  uint64_t iopm = read64(p + VMCB_IOPM_BASE_PA);

  /* 11.40 accepts original (9), legacy-struck (8), or extended-struck
   * (0) so re-apply is safe.  10.40 NP-only follows the proven loader
   * strictly: only untouched VMCBs (9) are candidates. */
  if (np_only) {
    if (nctl != 9)
      return 0;
  } else if (!(nctl == 9 || nctl == 8 || nctl == 0)) {
    return 0;
  }
  return read32(p + VMCB_ASID) == asid &&
         (ncr3 & 0xfff) == 0 && ncr3 >= SCAN_LO && ncr3 < SCAN_HI &&
         (iopm & 0xfff) == 0 && iopm >= SCAN_LO && iopm < SCAN_HI;
}

/*
 * Apply the full TIER 1+2+3 strike to one VMCB.  dmap is the kernel's
 * direct-map base, needed to reach the IOPM and MSRPM bitmaps that
 * live in separate pages pointed at by VMCB_IOPM_BASE_PA / _MSRPM.
 */
static void vmcb_apply_extended(uint64_t p, uint64_t dmap)
{
  /* Intercept bitmask writes. */
  uint32_t cr   = read32(p + VMCB_INTERCEPT_CR);
  uint32_t vec3 = read32(p + VMCB_INTERCEPT_V3);
  uint32_t vec4 = read32(p + VMCB_INTERCEPT_V4);

  cr   &= ~CR_CLR_ALL;
  vec3 &= ~VEC3_CLR_ALL;
  vec4 &= ~VEC4_CLR_ALL;

  vmcb_write32(p + VMCB_INTERCEPT_CR, cr);
  vmcb_write32(p + VMCB_INTERCEPT_V3, vec3);
  vmcb_write32(p + VMCB_INTERCEPT_V4, vec4);

  /* TIER 2: raw TSC. */
  vmcb_write64(p + VMCB_TSC_OFFSET, 0);

  /* Defensive full-TLB flush on every VMRUN (byte field, bits 7:0). */
  write8(p + VMCB_TLB_CONTROL, 1);

#if BYPV_TIER >= 3
  /* TIER 3: clear the IOPM and MSRPM bitmaps so every I/O and every
   * MSR is exercised directly by the guest without an intercept.  The
   * bitmaps live in separate pages, each pointed at by a PA in VMCB. */
  uint64_t iopm_pa  = read64(p + VMCB_IOPM_BASE_PA);
  uint64_t msrpm_pa = read64(p + VMCB_MSRPM_BASE_PA);
  if (iopm_pa && (iopm_pa & 0xFFF) == 0)
    zero_region(dmap + iopm_pa, IOPM_SIZE);
  if (msrpm_pa && (msrpm_pa & 0xFFF) == 0)
    zero_region(dmap + msrpm_pa, MSRPM_SIZE);
#else
  (void)dmap;
#endif

  /* NESTED_CTRL: write NESTED_CTRL_TARGET (0 for TIER>=2 to also kill
   * GMET bit 3, or 8 to leave GMET alone so result matches legacy). */
  vmcb_write64(p + VMCB_NESTED_CTRL, NESTED_CTRL_TARGET);

  /* TIER 3+: clear host-side kernel-fault exception intercepts so a
   * #PF taken on a cross-process DMAP write (proc_phys_copyin against
   * a live SceShellCore GOT page, etc.) stays in the guest IDT and
   * is handled by the standard FreeBSD vm_fault path instead of
   * being delivered as VMEXIT_EXCP_* to a Sony HV handler that was
   * written for NP_ENABLE=1 - that handler dereferences stale state
   * now that the baseline strike cleared NP and tends to panic.
   * Cleared: #DF (8), #GP (13), #PF (14), #MC (18).  Deliberately
   * NOT cleared: #DB (1), which khook uses in the guest IDT for the
   * resume hook path. */
  uint32_t ex = read32(p + VMCB_INTERCEPT_EX);
  vmcb_write32(p + VMCB_INTERCEPT_EX,
               ex & ~((1u<<8)|(1u<<13)|(1u<<14)|(1u<<18)));

  /* Force full VMCB reload on the next VMRUN so every change above
   * takes effect even if the clean bits would otherwise shortcut it. */
  vmcb_write32(p + VMCB_CLEAN, 0);
}

static void vmcb_disable_np_1160(uint64_t *param)
{
  const uint64_t dmap = param[1];
  const uint64_t needle_rip = param[5];
  const uint64_t needle_cr3 = param[6];
  const int np_only = (param[7] == AP_MODE_1040);
  volatile uint64_t *result = (volatile uint64_t *)(uintptr_t)param[2];
  volatile uint64_t *ext = (volatile uint64_t *)(uintptr_t)param[4];

  uint64_t self_pa = 0, self_count = 0;
  uint64_t self_nctl = 0, self_ncr3 = 0, self_iopm = 0, self_msrpm = 0;
  uint64_t self_asid = 0;
  uint64_t targets = 0, self_selected = 0, written = 0, verified = 0;
  uint64_t error = 0;

  result[0] = MARK_ENTERED;
  result[1] = MODE_STRIKE;

  /* Pass 1: this AP's own VMCB, by its injected guest state. */
  for (uint64_t pa = SCAN_LO; pa < SCAN_HI; pa += SCAN_STEP) {
    uint64_t p = dmap + pa;
    if (read64(p + VMCB_GUEST_CR3) == needle_cr3 &&
        read64(p + VMCB_GUEST_RIP) == needle_rip) {
      if (self_count++ == 0) {
        self_pa = pa;
        self_nctl = read64(p + VMCB_NESTED_CTRL);
        self_ncr3 = read64(p + VMCB_NESTED_CR3);
        self_asid = read32(p + VMCB_ASID);
        self_iopm = read64(p + VMCB_IOPM_BASE_PA);
        self_msrpm = read64(p + VMCB_MSRPM_BASE_PA);
      }
    }
  }

  if (self_count != 1) {
    error = 1;
  } else if ((np_only ? self_nctl != 9
                      : (self_nctl != 9 && self_nctl != 8 && self_nctl != 0)) ||
             self_asid == 0 || self_asid >= 16 ||
             (self_ncr3 & 0xfff) != 0 || self_ncr3 < SCAN_LO ||
             self_ncr3 >= SCAN_HI || (self_iopm & 0xfff) != 0 ||
             self_iopm < SCAN_LO || self_iopm >= SCAN_HI) {
    error = 2;
  }

  /* Pass 2: exactly sixteen structurally valid VMCBs sharing ASID. */
  if (error == 0) {
    for (uint64_t pa = SCAN_LO; pa < SCAN_HI; pa += SCAN_STEP) {
      if (vmcb_profile_ok(dmap + pa, self_asid, np_only)) {
        targets++;
        if (pa == self_pa)
          self_selected = 1;
      }
    }
    if (targets != 16)
      error = 3;
    else if (!self_selected)
      error = 4;
  }

  /* Pass 3: strike. Pass 4: readback verification.
   * 10.40 NP-only: NESTED_CTRL 9 -> 8 (clear NP, keep GMET), CLEAN = 0,
   * and no TIER masks/bitmaps.  11.40: unchanged tiered extended strike. */
  if (error == 0) {
    for (uint64_t pa = SCAN_LO; pa < SCAN_HI; pa += SCAN_STEP) {
      uint64_t p = dmap + pa;
      if (vmcb_profile_ok(p, self_asid, np_only)) {
        if (np_only) {
          uint64_t nctl = read64(p + VMCB_NESTED_CTRL);
          vmcb_write64(p + VMCB_NESTED_CTRL, nctl & ~1ULL);
          vmcb_write32(p + VMCB_CLEAN, 0);
        } else {
          vmcb_apply_extended(p, dmap);
        }
        written++;
      }
    }
    for (uint64_t pa = SCAN_LO; pa < SCAN_HI; pa += SCAN_STEP) {
      uint64_t p = dmap + pa;
      if (read64(p + VMCB_NESTED_CTRL) == NESTED_CTRL_TARGET &&
          read32(p + VMCB_ASID) == self_asid &&
          (read64(p + VMCB_NESTED_CR3) & 0xfff) == 0 &&
          read64(p + VMCB_NESTED_CR3) >= SCAN_LO &&
          read64(p + VMCB_NESTED_CR3) < SCAN_HI &&
          (read64(p + VMCB_IOPM_BASE_PA) & 0xfff) == 0 &&
          read64(p + VMCB_IOPM_BASE_PA) >= SCAN_LO &&
          read64(p + VMCB_IOPM_BASE_PA) < SCAN_HI &&
          read32(p + VMCB_CLEAN) == 0 &&
          (np_only ||
           ((read32(p + VMCB_INTERCEPT_V3) & VEC3_CLR_ALL) == 0 &&
            (read32(p + VMCB_INTERCEPT_V4) & VEC4_CLR_ALL) == 0 &&
            (read32(p + VMCB_INTERCEPT_CR) & CR_CLR_ALL)   == 0)))
        verified++;
    }
    if (written != 16 || verified != 16)
      error = 5;
  }

  ext[0] = error;
  ext[1] = self_pa;
  ext[2] = self_count;
  ext[3] = targets;
  ext[4] = self_ncr3;
  ext[5] = self_asid;
  ext[6] = self_iopm;
  ext[7] = self_msrpm;
  ext[8] = written;
  ext[9] = verified;
  result[2] = self_pa;
  result[5] = error;
  result[6] = written;
  result[7] = verified;
  result[3] = MARK_DONE;
}

/* ------------------------------------------------------------------ */
/* 13.x legacy path: fixed heap/pcpu globals, pcpu - heap + 0xA8.      */
/* Kept for API parity with Reborn even though this build targets      */
/* only 11.40.                                                          */
/* ------------------------------------------------------------------ */

static void vmcb_disable_np_legacy(uint64_t *param)
{
  uint64_t dmap        = param[1];
  uint64_t hv_heap_off = param[4];
  uint64_t pcpus       = param[5];

  write64(param[2], 0xcafedead00001337ULL);

  uint64_t heap = read64(dmap + hv_heap_off);

  for (int core = 0; core < 16; core++) {
    uint64_t pcpu = read64(dmap + pcpus + (uint64_t)core * sizeof(uint64_t));
    if (!pcpu)
      continue;
    uint64_t vmcb = read64(dmap + (pcpu - heap) + 0xa8);
    if (!vmcb)
      continue;

    uint64_t vpa = vmcb - heap;
    /* Legacy path still only disables NPT; the extended strike is 11.40-only. */
    uint64_t old = read64(dmap + vpa + VMCB_NESTED_CTRL);
    write64(dmap + vpa + VMCB_NESTED_CTRL, old & ~1);
    write32(dmap + vpa + VMCB_CLEAN, 0);
  }
}

void vmcb_disable_np(uint64_t *param)
{
  if (param[7] == AP_MODE_1160 || param[7] == AP_MODE_1040)
    vmcb_disable_np_1160(param);
  else
    vmcb_disable_np_legacy(param);
}
