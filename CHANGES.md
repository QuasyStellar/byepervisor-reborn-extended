# Changes relative to byepervisor Reborn

This document records every intentional deviation this fork makes from
upstream byepervisor Reborn. Anything not listed here matches the
upstream behaviour.

## Scope

* Firmware support is **11.40 (tiered path)** plus **10.40 (raw
  0x10400007 regular retail, NP-only path)**; the old Reborn 12.00–13.60
  tables were deleted.
* All non 11.40/10.40 offset tables (`include/offsets/12_*.h`,
  `include/offsets/13_*.h`) deleted.
* `kdlsym.c` dispatches at runtime: 11.40 uses the original table,
  10.40 uses `include/offsets/10_40.h` and cached runtime dmap.
* `main.c` accepts 10.40 (raw `0x10400007`, regular SoC only) or
  11.40; every other firmware aborts with a notification.

## AP side strike (`break_hv_payload/break_hv.c`)

Upstream Reborn applies one write per VMCB: clear NP_ENABLE in
NESTED_CTRL, zero the clean bits. This fork keeps that baseline and
adds a tiered extension controlled by `BYPV_TIER`:

### TIER 1 (safe, high value)

* Intercept CR0 write (`VMCB_INTERCEPT_CR` bit 16) off.
* Intercept CR4 write (`VMCB_INTERCEPT_CR` bit 20) off.
* Intercept CR0_SEL_WRITE (`VMCB_INTERCEPT_V3` bit 5) off.
* Intercept INVD (`VMCB_INTERCEPT_V3` bit 22) off.
* Intercept PAUSE (`VMCB_INTERCEPT_V3` bit 23) off.
* Intercept HLT (`VMCB_INTERCEPT_V3` bit 24) off.
* Intercept INVLPG (`VMCB_INTERCEPT_V3` bit 25) off.
* Intercept WBINVD (`VMCB_INTERCEPT_V4` bit 9) off.
* TLB_CONTROL byte set to 1 (flush all on next VMRUN).

### TIER 2 (safe, medium value)

* Intercept RDTSC (`VMCB_INTERCEPT_V3` bit 14) off.
* TSC_OFFSET zeroed so RDTSC/RDTSCP return raw CPU time stamps.
* Intercept RDTSCP (`VMCB_INTERCEPT_V4` bit 7) off.
* Intercept MONITOR (`VMCB_INTERCEPT_V4` bit 10) off.
* Intercept MWAIT (`VMCB_INTERCEPT_V4` bit 11) off.
* Intercept MWAIT_CONDITIONAL (`VMCB_INTERCEPT_V4` bit 12) off.
* Intercept CR0 read (`VMCB_INTERCEPT_CR` bit 0) off.
* Intercept CR3 read (`VMCB_INTERCEPT_CR` bit 3) off.
* Intercept CR4 read (`VMCB_INTERCEPT_CR` bit 4) off.
* Intercept CR8 read (`VMCB_INTERCEPT_CR` bit 8) off.
* Intercept CR3 write (`VMCB_INTERCEPT_CR` bit 19) off. Can be opted
  out of with `BYPV_KEEP_CR3W=1` for bisecting.

### TIER 3 (full control)

* Intercept IOIO_PROT (`VMCB_INTERCEPT_V3` bit 27) off.
* Intercept MSR_PROT (`VMCB_INTERCEPT_V3` bit 28) off.
* `VMCB_IOPM_BASE_PA` bitmap zeroed (12 KiB).
* `VMCB_MSRPM_BASE_PA` bitmap zeroed (8 KiB).
* Exception intercepts cleared in `VMCB_INTERCEPT_EX` (0x08):
  * `#DF` (bit 8)
  * `#GP` (bit 13)
  * `#PF` (bit 14)
  * `#MC` (bit 18)
  Removes the host-side vector for page faults, general-protection
  faults, double faults and machine-check events taken during normal
  kernel-side operation (for example `kernel_copyin` to a cross-process
  DMAP alias).  With the baseline strike clearing `NESTED_CTRL.NP`,
  the host `#PF` handler is in degraded state and tends to panic if a
  guest fault is delivered to it; keeping these exceptions in the
  guest IDT routes them to the standard FreeBSD `vm_fault` path
  instead.  `#DB` (bit 1) is deliberately left set because the
  isolated resume hook arms a debug-register trap in the guest IDT.

### Intentionally kept intact

* VMMCALL intercept. The guest kernel contains 32 call sites that use
  VMMCALL as a host hypercall; disabling the intercept makes them
  panic.
* INTR, NMI, SMI, INIT, VINTR intercepts.
* CPUID intercept. Sony anti tamper validates CPUID output.
* EVENTINJ writes. Writing this field injects an event into the guest.
* SHUTDOWN intercept.
* VM_CR SVMDIS bit.
* NESTED_CTRL bit 3 (GMET, Guest Mode Execute Trap). Clearing it on
  11.40 crashes the Sony resume path; the bit does not affect the
  guest kernel patching work this payload enables, so it is always
  kept intact.

## Pass 3 strike change

Upstream wrote NESTED_CTRL as `old & ~1` and set CLEAN to zero. This
fork writes NESTED_CTRL to the constant 8 (NP cleared, GMET left
intact) and applies the tier bitmasks above before zeroing CLEAN so
that every change takes effect on the next VMRUN.

## Pass 4 verification change

Upstream accepted `NESTED_CTRL == 8` alone as evidence of a successful
strike. This fork additionally verifies that every TIER bit is clear
in the live VMCB intercept fields. `verify_tier_state()` repeats this
check from the loader side after resume, prints a per VMCB BAD line
for any mismatch, and prints an `ALL OK` or `NOT OK` verdict.

## Loader side additions

* `main.c` prints the built tier on startup.
* `main.c` aborts with a clear message on any firmware other than
  11.40.
* `main.c` runs `verify_tier_state()` after the AP payload reports
  completion and again on the "hypervisor already compromised" fast
  path, so a redeploy without a cold boot still reports the live
  strike state.
* `verify_tier.c` added.
* `include/verify_tier.h` added.
* `Makefile` exposes `BYPV_TIER` and `BYPV_KEEP_CR3W` and passes them
  through to both the loader and the AP payload.
* `break_hv_payload/build.sh` cleans intermediate artefacts before
  each build so tier changes always produce a fresh header.

## Empirical validation

All configurations were tested on PS5 FW 11.40, regular SoC, including
a full cold boot followed by rest mode entry and resume:

| Configuration                                | Boot | Rest cycle | Verify         |
|----------------------------------------------|------|------------|----------------|
| `BYPV_TIER=1`                                | OK   | OK         | 16/16 ALL OK   |
| `BYPV_TIER=2 BYPV_KEEP_CR3W=0 (GMET intact)` | OK   | OK         | 16/16 ALL OK   |
| `BYPV_TIER=3` (production default)           | OK   | OK         | 16/16 ALL OK   |

Clearing GMET in isolation crashed the Sony resume path across every
tier it was tested against, which is why the bit is no longer
configurable.

## 10.40 support (branch `1040-support`)

Adds PS5 10.40 (raw `0x10400007`, regular retail only) without changing
the 11.40 tiered strike path.

* `include/offsets/10_40.h` — 10.40 symbol/gadget table from the 10.40
  byepervisor loader/port sources. Gadgets `ST_RCX_RDX = 0x835357` and
  `MOV_RAX_RSI = 0x8E79F4` were byte-verified in
  `dumps/kernel_text_1040_w32.bin` (the 10.01-inherited values
  `0x8351D7`/`0x8E77D4` are not gadgets); `PMAP_STORE` left 0
  (unverified, unused — 10.40 derives pmap from proc 0).
* `kdlsym.c` — runtime firmware dispatch for 11.40 vs 10.40; 10.40
  direct-map base is cached at runtime (`kdset_dmap_1040`, pml4-cr3).
* `khook.c` — 10.40 has no `POP_R8`/`STORE_RCX_R8`; chain stores and
  the resume-rip store fall back to `POP_RDI(addr-8)+POP_RCX+STORE_RDI8_RCX`.
  `kh_chain_g` fails closed on a zero gadget. `kh_trigger` now saves
  r15..r12/rbx for the shared `DBREG_RESUME` context (they were zeroed
  by the gadget, which would corrupt the caller after `kh_trigger`).
* `break_hv_payload/break_hv.c` — AP payload dispatches on param[7]:
  11.40 (`BAP-1161`) keeps the tiered strike; 10.40 (`BAP-1041`) runs
  NP-only: identity via guest CR3+RIP, require untouched VMCBs
  (`NESTED_CTRL == 9`), 16 sharing ASID, write `NESTED_CTRL = nctl & ~1`
  (9 -> 8, GMET untouched) + `CLEAN = 0`, verify 16/16 and report the
  same result/stash layout. No TIER masks/bitmaps on 10.40.
* 10.40 VMCB intercept fields from local dump (`dumps/hv/hv1040.bin`,
  VMCB bank PA `0x62a57000+i*0x2000`, all 16 cores): `CR` (0x00) =
  `0x00100000` (only WRITE_CR4 bit 20 set; WRITE_CR0 bit 16 clear),
  `V3` (0x0C) = `0xdc480026` (bits 1,2,5,19,22,26,27,28,30,31),
  `V4` (0x10) = `0x0000417f` (WBINVD bit 9 already clear).  Therefore
  WBINVD needs no 10.40 tier clear; 10.40 stays NP-only default, and
  an optional T1 subset clearing only already-clear bits would be a
  no-op that grows the AP payload past the 0x800 staging slot, so it
  is not added.  Host `verify_1040_state` requires V4 bit 9 clear on
  every live VMCB and filters by the AP `asid_hint` (the window also
  contains a second 16-entry VMCB bank with ASID=2/nctl=9 at PA
  0x62a2e000..; without the filter live verify saw 16/32).
* `resume_hook_1040.c`/`.h` — 10.40 carrier (regular retail only):
  derives proc 0 pmap/cr3/dmap (`proc+0x200 -> vmspace+0x1D8 -> pmap`,
  `pmap+0x20/0x28`), validates TSS/IDT #DB gate, clears NX on the AP
  page path, clears XOTEXT/sets RW on leaf kernel-text PDE/PTE,
  installs the khook #DB hook on `HV_MP_STARTUP_CALL`, stages the AP
  payload in `DATA_CAVE`, enters rest mode, waits for the AP result,
  restores the gate/16 IST6 slots, and verifies 16/16 live VMCBs
  (`NESTED_CTRL == 8`) from the host. Rollback on `kh_install` failure.
  `STATE_ARMED_1040` is written only after gate/IST verification; the
  armed re-entry/AP wait paths are bounded (120 s) and request rest when
  a previous arm is pending. `kh_chain_store` sets `chain->err` on the
  fallback failure path and non-oneshot khook installs fail closed when
  `OR_RCX_EAX` is unavailable (10.40).
* `main.c` — firmware guard accepts 11.40 or 10.40 retail; 10.40 routes
  to `resume_hook_1040_run` and ignores `BYPV_TIER`; Pro refused on
  10.40. 11.40 flow unchanged.
* Build: `break_hv_payload/build.sh` accepts `LD`/`OBJCOPY` overrides and
  the Makefile passes SDK tools so ELF builds work on macOS/Linux.
  AP payload length at TIER=3 is 1980 bytes (< 0x800 staging slot).
* Status: live-verified on 2026-12-28 regular retail 10.40 (cold boot +
  rest/wake): strike applied and host verify printed 16/16 VMCBs
  NP-only with `V4.WBINVD` bit9=0.  Paired watchdog-killer 10.40 run
  also passed 7/7 tests. 10.40 Pro remains refused.
