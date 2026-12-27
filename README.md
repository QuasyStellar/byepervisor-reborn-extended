# Byepervisor Reborn Extended

**PlayStation 5 firmware 11.40 only.** Fork of Byepervisor Reborn
with a widely extended VMCB strike pass that removes almost every
AMD-SVM intercept the Sony hypervisor normally keeps armed. After
loading this payload the guest kernel runs with near-direct access to
caches, control registers, model-specific registers and I/O ports.

## Firmware support

This build is **PlayStation 5 firmware 11.40 only**. The offset
tables, symbol lookup, resume hook layout, VMCB scan window and
TIER bitmasks were all derived from a single firmware. The loader
explicitly refuses to start if `kernel_get_fw_version()` reports
anything else, and prints a user visible notification before
returning. Attempting to run it on a different firmware will not
corrupt anything, it will simply abort at startup.

Target hardware verified: regular and pro SoCs (SoC id 0x840fd0
routes to the pro HV loader PA, everything else uses the regular PA).

## Status

Production. Empirically validated on PS5 FW 11.40 hardware: boot,
rest mode cycle, strike apply, resume, verify all 16 of 16 VMCBs.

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

The default build matches the production configuration:
`BYPV_TIER=3`, `BYPV_KEEP_CR3W=0`. This is the configuration validated
on hardware; change the tier or the keep flag only to bisect new
behaviour.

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

## Repository layout

```
break_hv_payload/   AP side strike payload: entry.S + break_hv.c
include/            headers plus the single remaining offset table
kdlsym.c            11.40 only offset table lookup
khook.c             IST6 gate hooking primitives
main.c              loader: FW guard, cave install, resume hook, strike
paging.c            guest page table walker
resume_hook_1140.c  11.40 only isolated resume hook
util.c              kernel RW wrappers
verify_tier.c       post strike per VMCB readback and verdict
dump.c              optional HV / kernel text dump helpers
```

## Upstream chain

This repository is a fork of EchoStretch/Byepervisor-Reborn, which is
itself a fork of PS5Dev/Byepervisor-Reborn (originally authored by
John Törnblom). The 11.40 offset table was contributed through
tidewell/Byepervisor-Reborn (branch `fw-1140-support`) and later
absorbed into the EchoStretch tree alongside the 12.x and 13.x
offsets and the HV / kernel dump support. The fork here strips the
tree back to 11.40 only and layers the tiered VMCB strike extension
on top.

```
PS5Dev/Byepervisor-Reborn            (upstream)
    |-- tidewell/Byepervisor-Reborn  (branch fw-1140-support)
    |       `-- 11.40 offsets
    `-- EchoStretch/Byepervisor-Reborn
            |-- multi firmware (12.x, 13.x)
            |-- HV / kernel dump
            `-- byepervisor-reborn-extended (this repo)
                    |-- stripped to 11.40 only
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
