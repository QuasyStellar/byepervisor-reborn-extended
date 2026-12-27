#include <sys/types.h>
#include <ps5/kernel.h>

#include "util.h"
#include "kdlsym.h"

#include "offsets/11_40.h"

/*
 * Byepervisor-1140-extended: stripped to the single supported firmware
 * (11.40).  Any other version-dependent code paths from the original
 * multi-FW Reborn tree were removed so this build is a focused base
 * for extending the strike pass with WBINVD / CR0 / GMET / etc. toggles.
 */

uint64_t g_fw_version;
uint64_t g_kernel_base = 0;

uint64_t ktext(uint64_t offset)
{
  return KERNEL_ADDRESS_TEXT_BASE + offset;
}

uint64_t kgadget(kgadget_t gadget)
{
  if (gadget >= KERNEL_GADGET_MAX)
    return 0;
  if ((kernel_get_fw_version() & 0xffff0000) != 0x11400000)
    return 0;
  return ktext(g_gadget_map_1140[gadget]);
}

uint64_t kdlsym(ksym_t sym)
{
  if (sym >= KERNEL_SYM_MAX)
    return 0;
  if ((kernel_get_fw_version() & 0xffff0000) != 0x11400000)
    return 0;
  return ktext(g_sym_map_1140[sym]);
}

uint64_t rawoff(ksym_t sym)
{
  if (sym >= KERNEL_SYM_MAX)
    return 0;
  if ((kernel_get_fw_version() & 0xffff0000) != 0x11400000)
    return 0;
  return g_sym_map_1140[sym];
}

uint64_t kdldmap(uint64_t pa)
{
  uint64_t dmpml4i = (uint64_t) kread32(kdlsym(KERNEL_SYM_DMPML4I));
  uint64_t dmpdpi  = (uint64_t) kread32(kdlsym(KERNEL_SYM_DMPDPI));

  return (0xFFFF800000000000 | (dmpml4i << 39) | (dmpdpi << 30)) + pa;
}
