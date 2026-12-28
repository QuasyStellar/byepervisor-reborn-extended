# Byepervisor Reborn Extended

**PlayStation 5 firmware 11.40 and 10.40 (regular retail).** Fork of
Byepervisor Reborn with a widely extended VMCB strike pass that removes
almost every AMD-SVM intercept the Sony hypervisor normally keeps armed
on 11.40. On 10.40 the payload runs the proven loader's NP-only strike
(GMET kept, no TIER intercept changes).

## Firmware support

The loader dispatches at runtime on `kernel_get_fw_version()`:

* **11.40 (`0x1140xxxx`)** — full tiered strike (TIER 1-3), unchanged.
  Offset table/symbol lookup/resume hook/TIER bitmasks are 11.40-only.
* **10.40 (`0x10400007` retail, regular SoC only)** — NP-only strike:
  AP payload scans the VMCB window `0x62a00000..0x63800000`, requires
  identity via guest CR3+RIP, exactly 16 VMCB candidates sharing ASID,
  writes `NESTED_CTRL = nctl & ~1` (9 -> 8: NP cleared, GMET untouched)
  and `CLEAN = 0`, then verifies 16/16 readback and the loader verifies
  the live VMCBs again (`NESTED_CTRL == 8`).
  TIER 1/2/3 intercept and IOPM/MSRPM changes are **not applied on
  10.40**; `BYPV_TIER` is ignored for 10.40. 10.40 Pro is refused.
  The 10.40 offset table lives in `include/offsets/10_40.h`; the 10.40
  carrier is `resume_hook_1040.c` (derived from the 10.40 byepervisor
  loader / 10.40 port offsets).
  Local 10.40 VMCB dump (`dumps/hv/hv1040.bin`, `0x62a57000+i*0x2000`,
  16/16): `CR=0x00100000` (WRITE_CR0 bit16 clear, WRITE_CR4 bit20 set),
  `V3=0xdc480026` (INVD bit22/IOIO bit27/MSR bit28 set),
  `V4=0x0000417f` (WBINVD bit9 **already clear**).  Thus no 10.40 tier
  clear is needed for WBINVD/T7; the host `verify_1040_state` checks
  `V4 & (1<<9) == 0` on all 16 VMCBs.  The 10.40 window also contains a
  second 16-entry VMCB bank with a different ASID (live: ASID=2, nctl=9
  at PA `0x62a2e000..`); host verify filters by the AP `asid_hint`, so
  live verification reports 16/16 (not 16/32).

Any other firmware aborts at startup with a notification.

Target hardware verified on 11.40: regular and pro SoCs (SoC id
0x840fd0 routes to the pro HV loader PA, everything else uses the
regular PA). 10.40 regular retail has now been live-verified
(2026-12-28): cold boot + rest/wake, 16/16 live VMCBs NP-only and
`V4.WBINVD` bit9=0. 10.40 Pro is refused (untested).

## Status

11.40: production. Empirically validated on PS5 FW 11.40 hardware:
boot, rest mode cycle, strike apply, resume, verify all 16 of 16 VMCBs.

10.40: NP-only support live-verified on 2026-12-28 regular retail
(branch `1040-support`): rest/wake strike 16/16 (`NESTED_CTRL=8`,
`V4 bit9=0`), host verify filtered by `asid_hint`. No TIER changes.

## What it does

The original Reborn strike cleared NESTED_CTRL bit 0 (nested paging
enable) on each of the 16 live VMCBs and zeroed the clean bits so the
host would reload the VMCB on the next VMRUN. This build keeps that
behaviour as the baseline and layers three tiers of additional
intercept defeats on top:

### TIER 1 (safe, high value)

* CR0 write intercept off. Guest ring 0 can flip CR0.WP freely so
  normal `copyin` calls write to kdata pages that are otherwise marked
  read only by the guest page tables.
* CR4 write intercept off. Allows direct toggle of SMEP, SMAP, UMIP,
  CET, PKE.
* CR0_SEL_WRITE off (paired with CR0 write).
* WBINVD and INVD intercepts off. Guest can issue a single cache
  invalidate instead of running a CLFLUSH loop per line.
* PAUSE, HLT, INVLPG intercepts off.
* TLB_CONTROL set to 1 (flush all on next VMRUN) as a defensive reload.

### TIER 2 (safe, medium value)

* RDTSC, RDTSCP intercepts off and TSC_OFFSET set to 0. Guest reads
  the raw CPU time stamp counter.
* MONITOR, MWAIT, MWAIT_CONDITIONAL intercepts off. Direct spinlock
  primitives.
* CR0, CR3, CR4, CR8 read intercepts off.
* CR3 write intercept off. Kernel code may swap address spaces
  directly, which is the primitive required for cross-process syscalls
  routed through the kernel.

### TIER 3 (full control)

* IOIO_PROT intercept off and the IOPM bitmap zeroed. All 65536 I/O
  ports are directly accessible to the guest without a VMEXIT.
* MSR_PROT intercept off and the MSRPM bitmap zeroed. All model
  specific registers are directly readable and writable, including
  EFER, LSTAR, STAR, CSTAR, SFMASK, FS_BASE, GS_BASE and LBR control.

### Intercepts left intact

The following bits are deliberately not touched because clearing them
destabilises the hypervisor or the Sony resume path:

* VMMCALL. The guest kernel contains 32 call sites that issue a host
  hypercall; disabling the intercept makes them trap as #UD and panic.
* INTR, NMI, SMI, INIT, VINTR. Needed for IRQ delivery and host
  scheduling.
* CPUID. Sony anti tamper validates CPUID output.
* EVENTINJ writes. Writing this field injects a fault into the guest.
* SHUTDOWN. Would convert a hypervisor stop into a triple fault reset.
* VM_CR SVMDIS. Could lock SVM off entirely.
* NESTED_CTRL bit 3 (GMET, Guest Mode Execute Trap). Clearing it
  alongside the NP bit crashes the Sony resume path. The bit has no
  observable impact on the guest kernel patching work this project
  enables, so production builds leave it set.

## Build

A PS5 payload SDK checkout is required. Point `PS5_PAYLOAD_SDK` at it
before invoking `make`:

```
make PS5_PAYLOAD_SDK=/path/to/ps5-payload-sdk
```

One ELF supports both firmwares (runtime dispatch). The default build
matches the production 11.40 configuration: `BYPV_TIER=3`,
`BYPV_KEEP_CR3W=0`. On 10.40 `BYPV_TIER` is not applied (NP-only path).
The AP payload must fit the 0x800-byte staging slot (the loaders refuse
a larger blob at arm time). Current build is 1980 bytes at TIER 3
(`break_hv_len`).

### Build flags

| Flag              | Default | Effect                                                              |
|-------------------|---------|---------------------------------------------------------------------|
| `BYPV_TIER=0`     |         | Original Reborn behaviour (NP_ENABLE clear only).                   |
| `BYPV_TIER=1`     |         | + TIER 1 intercepts.                                                |
| `BYPV_TIER=2`     |         | + TIER 2 intercepts.                                                |
| `BYPV_TIER=3`     | yes     | + TIER 3 (MSRPM and IOPM cleared, MSR_PROT and IOIO_PROT off).      |
| `BYPV_KEEP_CR3W=1`|         | Drops CR3 write intercept off from tier 2+ CR_CLR.                  |
| `DUMP_HV=1`       |         | Writes the live hypervisor image to `/data` after strike.           |
| `DUMP_KERNEL=1`   |         | Writes the kernel .text image to `/data` after strike.              |

NESTED_CTRL is always written as 8 (NP cleared, GMET intact).
Clearing GMET on 11.40 crashes the Sony resume path, and the bit has
no observable impact on the guest kernel patching work this payload
enables, so there is no option to clear it.

## Deploy

```
nc <ps5-ip> 9021 < byepervisor_reborn.elf
```

The payload opens with a diagnostic banner, pins to core 0, installs
the resume hook, enters rest mode and then applies the extended strike
when the system resumes. After the strike completes the payload prints
the AP counters (`error`, `written`, `verified`), reads back every
live VMCB and prints an independent `ALL OK` or `NOT OK` summary.

A subsequent deploy on the same boot (without a cold reset) detects
that the hypervisor is already compromised, dumps kernel .text and HV
strings as a sanity check, and runs the same VMCB verification pass
against the currently live state. This is the fastest way to confirm
the build is still active after other payloads have run.

## Verification output

Successful strike on production build:

```
=== VMCB verify (BYPV_TIER=3) ===
[v] expected: NESTED_CTRL=0x8 VEC3_clr=0x1bc04020 VEC4_clr=0x1e80 CR_clr=0x190119
[v] scan PA 0x62a00000..0x63800000 via dmap 0xffff...
[v] live VMCBs: 16    matching TIER 3: 16
[v] ==== ALL OK (16/16 VMCBs match expected TIER 3) ====
```

`BAD` lines print the offending VMCB with its full state so a
mismatched bit is easy to identify. The TLB_CONTROL and CLEAN fields
are shown as informational context only; both are per VMRUN
hypervisor managed state and reset themselves after the first run.

## Operational notes

* A cold boot is required before a first deploy. Partial boots and
  mid rest cycles can leave the IST6 gate in a state that fails the
  resume hook install with `-2`; a second deploy or a cold boot clears
  that. See `resume_hook_1140.c` for the exact gate layout checks.
* The payload modifies hypervisor managed structures. If the console
  crashes during resume for any reason, a cold boot returns the
  console to a clean state and the payload can be reapplied.
* 10.40: regular retail only (Pro refused), raw firmware `0x10400007`
  only. The 10.40 carrier installs a temporary #DB/IST6 hook on
  `HV_MP_STARTUP_CALL`, stages the AP payload in `DATA_CAVE`, enters
  rest mode automatically and restores the gate/IST slots on completion
  (or on rollback if `kh_install` fails). It verifies 16/16 VMCBs
  independently from the host side after the AP reports `DONE-AP1`.

## Repository layout

```
break_hv_payload/   AP side strike payload: entry.S + break_hv.c
include/            headers (offsets/11_40.h + offsets/10_40.h tables)
kdlsym.c            firmware dispatch (11.40 / 10.40 offset tables)
include/resume_hook_1040.h  10.40 carrier API
khook.c             IST6 gate hooking primitives (10.40-compatible chain)
main.c              loader: FW guard, cave install, resume hook, strike
paging.c            guest page table walker
resume_hook_1140.c  11.40 isolated resume hook (TIER strike)
resume_hook_1040.c  10.40 carrier (NP-only strike, 16/16 verify)
util.c              kernel RW wrappers
verify_tier.c       11.40 post strike per VMCB readback and verdict
dump.c              optional HV / kernel text dump helpers
```

## Upstream chain

This repository is a fork of EchoStretch/Byepervisor-Reborn, which is
itself a fork of PS5Dev/Byepervisor-Reborn (originally authored by
John Törnblom). The 11.40 offset table was contributed through
tidewell/Byepervisor-Reborn (branch `fw-1140-support`) and later
absorbed into the EchoStretch tree alongside the 12.x and 13.x
offsets and the HV / kernel dump support. The fork here supports
only 11.40 (tiered strike) and 10.40 (NP-only strike) and layers the
extended VMCB strike work on top.

```
PS5Dev/Byepervisor-Reborn            (upstream)
    |-- tidewell/Byepervisor-Reborn  (branch fw-1140-support)
    |       `-- 11.40 offsets
    `-- EchoStretch/Byepervisor-Reborn
            |-- multi firmware (12.x, 13.x)
            |-- HV / kernel dump
            `-- byepervisor-reborn-extended (this repo)
                    |-- 11.40 tiered + 10.40 NP-only
                    `-- extended VMCB strike (TIER 1-3)
```

## License

GPLv3. This repository keeps the upstream copyright headers.
Additions and modifications remain under the same license.

## Credits

* John Törnblom for the original byepervisor Reborn.
* psdevwiki.com/ps5, fail0verflow and the PS5 scene for prior reverse
  engineering work that made the 11.40 offset table possible.
* AMD64 Architecture Programmer's Manual Volume 2 (rev 3.21) for the
  VMCB layout and intercept bit assignments.
