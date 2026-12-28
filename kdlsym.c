#include <sys/types.h>
#include <ps5/kernel.h>

#include "util.h"
#include "kdlsym.h"

#include "offsets/11_40.h"
#include "offsets/10_40.h"

/*
 * Byepervisor-1140-extended: supports PS5 11.40 (full tiered strike) and
 * 10.40 (NP-only strike, regular retail only).  Firmware dispatch is at
 * runtime: 11.40 keeps the original offset table and tier tables, 10.40
 * uses its own table derived from the 10.40 byepervisor loader.
 */

uint64_t g_fw_version;
uint64_t g_kernel_base = 0;

/* Runtime direct-map base for 10.40 (pml4 - cr3), set before first use. */
static uint64_t g_dmap_1040;

void kdset_dmap_1040(uint64_t dmap)
{
  g_dmap_1040 = dmap;
}

static int fw_is_1040(void)
{
  return (kernel_get_fw_version() & 0xffff0000) == 0x10400000;
}

uint64_t ktext(uint64_t offset)
{
  return KERNEL_ADDRESS_TEXT_BASE + offset;
}

uint64_t kgadget(kgadget_t gadget)
{
  if (gadget >= KERNEL_GADGET_MAX)
    return 0;
  if ((kernel_get_fw_version() & 0xffff0000) == 0x11400000)
    return ktext(g_gadget_map_1140[gadget]);
  if (fw_is_1040())
    return g_gadget_map_1040[gadget] ? ktext(g_gadget_map_1040[gadget]) : 0;
  return 0;
}

uint64_t kdlsym(ksym_t sym)
{
  if (sym >= KERNEL_SYM_MAX)
    return 0;
  if ((kernel_get_fw_version() & 0xffff0000) == 0x11400000)
    return ktext(g_sym_map_1140[sym]);
  if (fw_is_1040())
    return g_sym_map_1040[sym] ? ktext(g_sym_map_1040[sym]) : 0;
  return 0;
}

uint64_t rawoff(ksym_t sym)
{
  if (sym >= KERNEL_SYM_MAX)
    return 0;
  if ((kernel_get_fw_version() & 0xffff0000) == 0x11400000)
    return g_sym_map_1140[sym];
  if (fw_is_1040())
    return g_sym_map_1040[sym];
  return 0;
}

uint64_t kdldmap(uint64_t pa)
{
  if (fw_is_1040() && g_dmap_1040)
    return g_dmap_1040 + pa;

  uint64_t dmpml4i = (uint64_t) kread32(kdlsym(KERNEL_SYM_DMPML4I));
  uint64_t dmpdpi  = (uint64_t) kread32(kdlsym(KERNEL_SYM_DMPDPI));

  return (0xFFFF800000000000 | (dmpml4i << 39) | (dmpdpi << 30)) + pa;
}
