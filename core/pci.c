/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * pci.c - the adapter's PCI power state (core/design.md section 2, "PCI
 * power state"): the function into D0 before its registers are touched,
 * and a function reset by D3hot -> D0 for a controller that its own reset
 * cannot bring back. Both save the configuration header first and restore
 * it when the transition reset it (PMCSR.No_Soft_Reset clear). Our own
 * code after the PCI Power Management Interface Specification 1.2; the
 * PCI cores of Linux and FreeBSD do the same before a driver's
 * probe and after a resume (Linux's pci_enable_device and
 * pci_restore_state, FreeBSD's pci_set_powerstate and pci_cfg_restore). And the check that no other
 * device decodes inside our memory BARs (e1k_pci_bar_check). Our own
 * code. MiniportInitialize only: the driver's os_pci_* make NDIS calls.
 */
#include "e1k.h"
#include "os.h"

#define CFG_DWORDS 16   /* the type 0 header */

static u32 rd32(struct e1k_hw *hw, unsigned off)
{
    u32 v = 0xFFFFFFFFu;

    if (os_pci_read(hw, off, &v, 4) != 4)
        return 0xFFFFFFFFu;
    return v;
}

static u16 rd16(struct e1k_hw *hw, unsigned off)
{
    u16 v = 0xFFFF;

    if (os_pci_read(hw, off, &v, 2) != 2)
        return 0xFFFF;
    return v;
}

static u8 rd8(struct e1k_hw *hw, unsigned off)
{
    u8 v = 0xFF;

    if (os_pci_read(hw, off, &v, 1) != 1)
        return 0xFF;
    return v;
}

static void wr32(struct e1k_hw *hw, unsigned off, u32 v)
{
    (void)os_pci_write(hw, off, &v, 4);
}

static void wr16(struct e1k_hw *hw, unsigned off, u16 v)
{
    (void)os_pci_write(hw, off, &v, 2);
}

static void wr8(struct e1k_hw *hw, unsigned off, u8 v)
{
    (void)os_pci_write(hw, off, &v, 1);
}

/* the power management capability's offset, 0 if there is none; at most
 * 48 entries (a looped list ends the walk) */
static unsigned find_pm(struct e1k_hw *hw)
{
    unsigned ptr, i;

    if (rd16(hw, E1K_PCI_STATUS) == 0xFFFF ||
        !(rd16(hw, E1K_PCI_STATUS) & E1K_PCI_STATUS_CAP_LIST))
        return 0;
    ptr = rd8(hw, E1K_PCI_CAP_PTR) & ~3u;
    for (i = 0; i < 48 && ptr >= 0x40 && ptr < 0x100; i++) {
        if (rd8(hw, ptr) == E1K_PCI_CAP_ID_PM)
            return ptr;
        ptr = rd8(hw, ptr + 1) & ~3u;
    }
    return 0;
}

static void save_header(struct e1k_hw *hw, u32 *cfg)
{
    unsigned i;

    for (i = 0; i < CFG_DWORDS; i++)
        cfg[i] = rd32(hw, 4 * i);
}

/* after a transition with No_Soft_Reset clear the header is at its reset
 * values (BARs 0, decoding off): what Windows assigned is written back,
 * the command register last. Returns 1 if it was restored. */
static int restore_header(struct e1k_hw *hw, const u32 *cfg)
{
    u32 bar0 = rd32(hw, E1K_PCI_BAR0);
    u16 cmd = rd16(hw, E1K_PCI_COMMAND);
    unsigned i;

    if (bar0 == cfg[E1K_PCI_BAR0 / 4] && (cmd & 7) == (cfg[E1K_PCI_COMMAND / 4] & 7))
        return 0;
    wr16(hw, E1K_PCI_CACHE_LINE, (u16)cfg[E1K_PCI_CACHE_LINE / 4]);
    for (i = 0; i < 6; i++)
        wr32(hw, E1K_PCI_BAR0 + 4 * i, cfg[E1K_PCI_BAR0 / 4 + i]);
    wr32(hw, E1K_PCI_ROM, cfg[E1K_PCI_ROM / 4]);
    wr8(hw, E1K_PCI_INT_LINE, (u8)cfg[E1K_PCI_INT_LINE / 4]);
    wr16(hw, E1K_PCI_COMMAND, (u16)cfg[E1K_PCI_COMMAND / 4]);
    os_log('W', "PCI: the configuration header was reset by the transition (BAR0 %08x, "
           "command %04x); restored: BAR0 %08x, command %04x", bar0, cmd,
           rd32(hw, E1K_PCI_BAR0), rd16(hw, E1K_PCI_COMMAND));
    return 1;
}

/* a power state, wake-up off and PME_Status cleared (write 1), then the
 * transition's recovery time */
static u16 set_state(struct e1k_hw *hw, unsigned pm, u16 pmcsr, unsigned state)
{
    pmcsr &= (u16)~(E1K_PCI_PMCSR_STATE_MASK | E1K_PCI_PMCSR_PME_EN);
    pmcsr |= (u16)(E1K_PCI_PMCSR_PME_STATUS | state);
    wr16(hw, pm + E1K_PCI_PM_PMCSR, pmcsr);
    os_msleep(E1K_PCI_PM_D3HOT_MS);
    return rd16(hw, pm + E1K_PCI_PM_PMCSR);
}

int e1k_pci_power_up(struct e1k_hw *hw)
{
    unsigned pm = find_pm(hw), state;
    u32 cfg[CFG_DWORDS];
    u16 pmcsr, after;

    if (!pm) {
        os_log('I', "PCI: no power management capability; the function is taken to be in D0");
        return E1K_OK;
    }
    pmcsr = rd16(hw, pm + E1K_PCI_PM_PMCSR);
    state = pmcsr & E1K_PCI_PMCSR_STATE_MASK;
    os_log('I', "PCI power management at %02x: PMC %04x PMCSR %04x (D%u)", pm,
           rd16(hw, pm + E1K_PCI_PM_PMC), pmcsr, state);
    if (pmcsr == 0xFFFF) {
        os_log('E', "PCI: PMCSR reads ffff: the configuration space does not answer");
        return E1K_ERR_TIMEOUT;
    }
    if (state == 0)
        return E1K_OK;
    save_header(hw, cfg);
    os_log('W', "PCI: the function is in D%u, not D0, at MiniportInitialize; putting it into D0",
           state);
    after = set_state(hw, pm, pmcsr, 0);
    (void)restore_header(hw, cfg);
    os_log('I', "PCI: D%u -> D0, PMCSR %04x after %u ms", state, after, E1K_PCI_PM_D3HOT_MS);
    if (after & E1K_PCI_PMCSR_STATE_MASK) {
        os_log('E', "PCI: the function stays in D%u: PMCSR %04x",
               after & E1K_PCI_PMCSR_STATE_MASK, after);
        return E1K_ERR_TIMEOUT;
    }
    return E1K_OK;
}

int e1k_pci_pm_reset(struct e1k_hw *hw)
{
    unsigned pm = find_pm(hw);
    u32 cfg[CFG_DWORDS];
    u16 pmcsr, d3, d0;

    if (!pm) {
        os_log('W', "PCI: no power management capability: no function reset");
        return E1K_ERR_UNSUPPORTED;
    }
    pmcsr = rd16(hw, pm + E1K_PCI_PM_PMCSR);
    if (pmcsr == 0xFFFF || (pmcsr & E1K_PCI_PMCSR_NO_SOFT_RESET)) {
        os_log('W', "PCI: PMCSR %04x (No_Soft_Reset): D3hot -> D0 does not reset the "
               "function; no function reset", pmcsr);
        return E1K_ERR_UNSUPPORTED;
    }
    save_header(hw, cfg);
    d3 = set_state(hw, pm, pmcsr, 3);
    d0 = set_state(hw, pm, d3, 0);
    (void)restore_header(hw, cfg);
    os_log('W', "PCI: function reset by D3hot -> D0: PMCSR %04x in D3hot, %04x after", d3, d0);
    if (d0 & E1K_PCI_PMCSR_STATE_MASK) {
        os_log('E', "PCI: the function stays in D%u after the function reset: PMCSR %04x",
               d0 & E1K_PCI_PMCSR_STATE_MASK, d0);
        return E1K_ERR_TIMEOUT;
    }
    return E1K_OK;
}

int e1k_pci_bar_check(struct e1k_hw *hw, unsigned bar, unsigned len)
{
    u32 base = rd32(hw, E1K_PCI_BAR0 + 4 * bar) & ~0xFu, v, first_v = 0;
    u16 cmd = rd16(hw, E1K_PCI_COMMAND);
    unsigned pages = len ? (len + 4095) / 4096 : 1, i, hits = 0, first = 0;

    wr16(hw, E1K_PCI_COMMAND, (u16)(cmd & ~E1K_PCI_COMMAND_MEMORY));
    for (i = 0; i < pages; i++) {
        v = bar ? os_flash_rd32(hw, 4096 * i) : os_rd32(hw, 4096 * i);
        if (v != 0xFFFFFFFFu && v != 0) {
            if (!hits++) {
                first = i;
                first_v = v;
            }
        }
    }
    wr16(hw, E1K_PCI_COMMAND, cmd);
    if (!hits) {
        os_log('D', "PCI: nothing else answers in BAR%u %08x (%u pages) with our memory "
               "decoding off", bar, base, pages);
        return E1K_OK;
    }
    os_log('E', "PCI: BAR%u %08x overlaps another device: with our decoding off %08x "
           "reads %08x (%u of %u pages answer)", bar, base, base + 4096 * first, first_v, hits,
           pages);
    os_log('E', "PCI: Windows put the adapter over memory in use (docs/windows98-ndis.md); "
           "not started. A reboot or a reserved range helps");
    return E1K_ERR_CONFLICT;
}
