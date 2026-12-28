#ifndef OFFSETS_10_40_H
#define OFFSETS_10_40_H

#include <stdint.h>

/*
 * PS5 10.40 (raw 0x10400007), regular retail only.
 *
 * Source: research/byepervisor-reborn-loader/src/offsets.c (off_1040,
 * 10.40-validated on hardware) and the 10.40 port table in
 * research/upstream/hv-bypass/Byepervisor-Reborn-1040/include/offsets/10_40.h.
 *
 * Confirmed by disassembly of dumps/kernel_text_1040_w32.bin:
 *   - GAD_ST_RCX_RDX = 0x835357 (48 89 11 c3: mov [rcx], rdx; ret)
 *   - GAD_MOV_RAX_RSI = 0x8E79F4 (48 89 f0 c3: mov rax, rsi; ret)
 *   The 10.01-inherited values 0x8351D7 / 0x8E77D4 in off_1040 are not
 *   gadgets on 10.40 and must not be used.
 *
 * KERNEL_SYM_PMAP_STORE is left 0: the 10.40 port table marks 0x39B0EF8
 * unverified and the 10.40 path derives the kernel pmap from proc 0
 * (proc+0x200 -> vmspace, vmspace+0x1D8 -> pmap) instead.
 */
static const uint64_t g_sym_map_1040[] = {
  0x39B1194,  // KERNEL_SYM_DMPML4I        (validated: dmap formula resolves image)
  0x39B1198,  // KERNEL_SYM_DMPDPI
  0x39AFD4C,  // KERNEL_SYM_PML4PML4I      (unused by 10.40 path)
  0x2F3CB0,   // KERNEL_SYM_SYS_GETUID     (unused)
  0x4D5F50,   // KERNEL_SYM_PRINTF
  0x3D1630,   // KERNEL_SYM_ACPI_SLEEP_MACHDEP_HOOK (unused)
  0xC12FF0,   // KERNEL_SYM_HV_MP_STARTUP_CALL
  0x2B3AC0,   // KERNEL_SYM_MP_STARTUP_INIT_VECTOR
  0x0,        // KERNEL_SYM_PMAP_STORE     (unverified; unused, fail-closed)
  0x2AE3000,  // KERNEL_SYM_DATA_CAVE
  0x3A1C300,  // KERNEL_SYM_IDT_ARRAY
  0x3A1EFE0,  // KERNEL_SYM_COMMON_TSS
  0x83028,    // HV_SYM_HEAP_BASE
  0x82A60,    // HV_SYM_PCPUS
};

static const uint64_t g_gadget_map_1040[] = {
  0x24619E,   // KERNEL_GADGET_PIVOT_ADD_RSP28_RET
  0x2514ED,   // KERNEL_GADGET_IRETQ
  0x20C910,   // KERNEL_GADGET_POP_RAX
  0x2DDC81,   // KERNEL_GADGET_POP_RCX
  0x1EFCB8,   // KERNEL_GADGET_POP_RDI
  0x1B07F0,   // KERNEL_GADGET_POP_RSI
  0x459DFF,   // KERNEL_GADGET_POP_RDX
  0,          // KERNEL_GADGET_POP_R8 (unavailable)
  0x254350,   // KERNEL_GADGET_POP_RSP
  0,          // KERNEL_GADGET_STORE_RCX_R8 (unavailable)
  0x36E9CB,   // KERNEL_GADGET_STORE_RDI8_RCX
  0,          // KERNEL_GADGET_OR_RCX_EAX (unavailable)
  0xA07FA6,   // KERNEL_GADGET_SET_DR7
  0x835357,   // KERNEL_GADGET_ST_RCX_RDX   (verified in 10.40 text)
  0x3067AF,   // KERNEL_GADGET_ST_RCX_RAX
  0x8E79F4,   // KERNEL_GADGET_MOV_RAX_RSI  (verified in 10.40 text)
  0x257DD1,   // KERNEL_GADGET_MOV_RAX_RDI
  0x2A9627,   // KERNEL_GADGET_REP_MOVSB
  0x409EC0,   // KERNEL_GADGET_CLD
  0x20C911,   // KERNEL_GADGET_RET_TRAMP
  0x24AA38,   // KERNEL_GADGET_DBREG_RESUME
};

#endif // OFFSETS_10_40_H
