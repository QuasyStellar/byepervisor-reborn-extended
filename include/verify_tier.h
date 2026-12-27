#ifndef BYPV_VERIFY_TIER_H
#define BYPV_VERIFY_TIER_H

#include <stdint.h>

/*
 * Scan the VMCB pool and print, per VMCB and overall, whether the
 * extended TIER strike state is live in kernel memory.
 *
 * Writes the entire report to stdout (visible in nc).  Returns 0 if
 * every VMCB matches the expected state for the built BYPV_TIER
 * level, non-zero if any mismatch is found.
 *
 * Safe to call on both paths:
 *   - "Hypervisor already compromised" (strike already landed)
 *   - after AP payload completes (fresh strike)
 */
int verify_tier_state(void);

#endif
