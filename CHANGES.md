# Changes relative to byepervisor Reborn

This document records every intentional deviation this fork makes from
upstream byepervisor Reborn. Anything not listed here matches the
upstream behaviour.

## Scope

* Firmware support reduced from the Reborn multi firmware matrix
  (11.40, 12.00 through 13.60) to **11.40 only**.
* All non 11.40 offset tables (`include/offsets/12_*.h`,
  `include/offsets/13_*.h`) deleted.
* `kdlsym.c` rewritten to perform a single 11.40 check per symbol
  lookup and to return zero on any other firmware.
* `main.c` aborts with a notification if the detected firmware is not
  11.40, even when offsets happen to resolve to non zero.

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
