#ifndef RESUME_HOOK_1040_H
#define RESUME_HOOK_1040_H

#include <stddef.h>
#include <stdint.h>

/*
 * PS5 10.40 (raw 0x10400007, regular retail only) carrier.
 *
 * Uses the VMCB scan/identity/readback semantics of the proven 10.40
 * byepervisor loader: the AP payload clears NP_ENABLE only (NESTED_CTRL
 * 9 -> 8, GMET kept), sets CLEAN = 0 and verifies 16/16 VMCBs.  TIER
 * 1/2/3 intercepts are NOT applied on 10.40.
 *
 * Returns 0 when the strike is confirmed (16/16 VMCBs), negative on
 * error.  The console is put into rest mode automatically once armed.
 */
int resume_hook_1040_run(uint64_t cave, uint64_t hv_base_pa,
                         const uint8_t *payload, size_t payload_len);

#endif
