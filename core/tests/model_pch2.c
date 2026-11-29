/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/* model_pch2.c - see model_pch2.h; also the host's os_flash_* of core/os.h */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "e1k.h"
#include "os.h"
#include "model.h"
#include "model_pch2.h"
#include "hw/pch2.h"

struct model_pch2 P;

#define R(off) M.reg[(off) / 4]

/* ---- the NVM image ----------------------------------------------------------- */

static u32 bank_base(unsigned bank)
{
    return MP_REGION_BASE + bank * MP_BANK_BYTES;
}

u16 model_pch2_nvm_get(unsigned bank, unsigned word)
{
    u32 a = bank_base(bank) + 2 * word;

    return (u16)(P.flash[a] | (P.flash[a + 1] << 8));
}

static void nvm_put(unsigned bank, unsigned word, u16 val)
{
    u32 a = bank_base(bank) + 2 * word;

    P.flash[a] = (u8)val;
    P.flash[a + 1] = (u8)(val >> 8);
}

void model_pch2_nvm_fix_checksum(unsigned bank)
{
    u16 sum = 0;
    unsigned i;

    for (i = 0; i < PCH2_NVM_CHECKSUM_REG; i++)
        sum = (u16)(sum + model_pch2_nvm_get(bank, i));
    nvm_put(bank, PCH2_NVM_CHECKSUM_REG, (u16)(PCH2_NVM_SUM - sum));
}

void model_pch2_nvm_word(unsigned bank, unsigned word, u16 val)
{
    nvm_put(bank, word, val);
    model_pch2_nvm_fix_checksum(bank);
}

void model_pch2_nvm_valid(unsigned bank, int valid)
{
    u16 w = model_pch2_nvm_get(bank, PCH2_NVM_SIG_WORD) & 0x3FFF;

    model_pch2_nvm_word(bank, PCH2_NVM_SIG_WORD, (u16)(w | (valid ? 0x8000 : 0xC000)));
}

/* ---- the PHY ------------------------------------------------------------------ */

static void phy_defaults(void)
{
    memset(P.phy, 0, sizeof P.phy);
    MP_PHY(0, 0) = E1K_MII_CR_AN_ENABLE | E1K_MII_CR_SPEED_1000 | E1K_MII_CR_FULL_DUPLEX;
    MP_PHY(0, 2) = 0x0154;
    MP_PHY(0, 3) = 0x0093;          /* 0x01540090, revision 3 */
    MP_PHY(0, 4) = 0x0DE1;          /* with pause bits, which the driver clears */
    MP_PHY(0, 9) = 0x0300;
    MP_PHY(0, 18) = PCH2_I82577_PHY_CTRL2_AUTO_MDI_MDIX; /* automatic MDI/MDI-X */
    MP_PHY(769, 17) = PCH2_BM_WUC_HOST_WU_BIT;
    MP_PHY(770, 17) = PCH2_HV_PM_CTRL_K1_ENABLE;
    MP_PHY(772, 20) = PCH2_I82579_LPI_CTRL_ENABLE_MASK;
    MP_PHY(776, 20) = 0x0040;
    P.page = 0;
    memset(P.emi, 0, sizeof P.emi);
    P.emi[PCH2_EMI_EEE_ADVERTISEMENT] = 0x0006; /* 100TX and 1000T */
    P.emi[PCH2_EMI_LPI_PLL_SHUT] = PCH2_EMI_LPI_100_PLL_SHUT;
    P.emi[PCH2_EMI_RX_CONFIG] = 0x0001;
}

static void phy_reset(void)
{
    P.phy_resets++;
    if (R(E1K_EXTCNF_CTRL) & PCH2_EXTCNF_CTRL_GATE_PHY_CFG)
        P.phy_resets_gated++;
    if (!(R(E1K_FWSM) & PCH2_FWSM_RSPCIPHY))
        P.phy_resets_blocked++;
    phy_defaults();
    P.status_bits |= PCH2_STATUS_PHYRA;
    if (!P.lan_init_stuck)
        P.status_bits |= PCH2_STATUS_LAN_INIT_DONE;
}

/* address 2: page 0 (registers 0-15 the IEEE ones); address 1: the port
 * pages, the page register selecting 768 + n as n << 5 */
static unsigned port_page(void)
{
    return P.page == 0 ? 768 : P.page;
}

static int an_done(void)
{
    return P.an_complete && (MP_PHY(0, 0) & E1K_MII_CR_AN_ENABLE);
}

static u16 phy_read(unsigned addr, unsigned reg)
{
    if (P.needs_slow_mode && !(MP_PHY(769, 16) & PCH2_HV_KMRN_MDIO_SLOW))
        return 0xFFFF;
    if (addr == PCH2_PHY_ADDR_PORT) {
        if (reg == 31)
            return (u16)(P.page << 5);
        return P.phy[port_page() % MP_PAGES][reg];
    }
    /* autonegotiation complete only with 0.0 AN_ENABLE set: a forced
     * link (AN_ENABLE clear) never shows it, in 0.1 or in 0.26 */
    if (reg == E1K_PHY_STATUS_REG)
        return (u16)(0x7949 | (M.link_up ? E1K_MII_SR_LINK : 0) |
                     (M.link_up && an_done() ? E1K_MII_SR_AN_DONE : 0));
    if (reg == 17)
        return P.emi[P.emi_addr % MP_EMI_SIZE];
    if (reg == 26) {
        u16 v = 0;
        if (M.link_up) {
            v |= PCH2_HV_M_STATUS_LINK_UP;
            if (an_done())
                v |= PCH2_HV_M_STATUS_AUTONEG_COMPLETE;
            if (M.speed == 1000)
                v |= PCH2_HV_M_STATUS_SPEED_1000;
            else if (M.speed == 100)
                v |= PCH2_HV_M_STATUS_SPEED_100;
        }
        return v;
    }
    return MP_PHY(0, reg);
}

static void phy_write(unsigned addr, unsigned reg, u16 v)
{
    if (addr == PCH2_PHY_ADDR_PORT) {
        if (reg == 31)
            P.page = v >> 5;
        else
            P.phy[port_page() % MP_PAGES][reg] = v;
        return;
    }
    if (reg > 15 && P.page != 0)
        P.page_errors++; /* a page-0 register above 15 without page 0 selected */
    if (reg == 0)
        v &= (u16)~(E1K_MII_CR_RESET | E1K_MII_CR_RESTART_AN);
    if (reg == 16)
        P.emi_addr = v;
    else if (reg == 17)
        P.emi[P.emi_addr % MP_EMI_SIZE] = v;
    else if (reg != 1 && reg != 2 && reg != 3 && reg != 26)
        MP_PHY(0, reg) = v;
}

static void mdic_write(u32 v)
{
    unsigned phy = (v >> E1K_MDIC_PHY_SHIFT) & 31, reg = (v >> E1K_MDIC_REG_SHIFT) & 31;

    P.mdic_ops++;
    if (!P.sw_flag && !P.flag_dropped)
        P.unlocked_access++;
    if (M.mdic_stuck) {
        R(E1K_MDIC) = v & ~(E1K_MDIC_READY | E1K_MDIC_ERROR);
        return;
    }
    if (!P.phy_accessible || (phy != PCH2_PHY_ADDR_PORT && phy != PCH2_PHY_ADDR_PHY)) {
        R(E1K_MDIC) = v | E1K_MDIC_READY | E1K_MDIC_ERROR;
        return;
    }
    if (v & E1K_MDIC_OP_READ) {
        if (phy == PCH2_PHY_ADDR_PHY && reg > 15 && P.page != 0)
            P.page_errors++;
        R(E1K_MDIC) = (v & ~E1K_MDIC_DATA_MASK) | phy_read(phy, reg) | E1K_MDIC_READY;
        return;
    }
    phy_write(phy, reg, (u16)(v & E1K_MDIC_DATA_MASK));
    R(E1K_MDIC) = v | E1K_MDIC_READY;
}

/* ---- the MAC ------------------------------------------------------------------- */

static int fw_holds_flag(void)
{
    return M.now_us < P.fw_flag_until_us;
}

/* the global reset: the MAC registers to their defaults, the software
 * flag cleared; EXTCNF_CTRL's other bits, FWSM, FEXTNVM, PHY_CTRL and the
 * statistics survive */
static void global_reset(void)
{
    u32 ext = R(E1K_EXTCNF_CTRL), fwsm = R(E1K_FWSM), fext = R(E1K_FEXTNVM),
        phy_ctrl = R(E1K_PHY_CTRL), size = R(PCH2_EXTCNF_SIZE), strap = R(PCH2_STRAP);

    memset(M.reg, 0, sizeof M.reg);
    M.ims = 0;
    R(E1K_EXTCNF_CTRL) = ext & ~PCH2_EXTCNF_CTRL_SWFLAG;
    P.sw_flag = 0;
    P.sw_request = 0;
    R(E1K_FWSM) = fwsm;
    R(E1K_FEXTNVM) = fext;
    R(E1K_PHY_CTRL) = phy_ctrl;
    R(PCH2_EXTCNF_SIZE) = size;
    R(PCH2_STRAP) = strap;
    R(E1K_CTRL) = E1K_CTRL_FD | E1K_CTRL_SLU;
    R(E1K_TCTL) = E1K_TCTL_PSP | (0x0Fu << E1K_TCTL_CT_SHIFT) | (0x3Fu << E1K_TCTL_COLD_SHIFT);
    R(E1K_TIPG) = E1K_TIPG_COPPER;
    R(PCH2_FEXTNVM3) = 0x04000000u;
    R(E1K_FEXTNVM4) = 0x7u;
    R(E1K_PBA) = 0x0014u;
    if (!M.rar_invalid) {
        R(E1K_RAL0) = (u32)model_pch2_nvm_get(0, 0) | ((u32)model_pch2_nvm_get(0, 1) << 16);
        R(E1K_RAH0) = (u32)model_pch2_nvm_get(0, 2) | E1K_RAH_AV;
    }
    if (!P.lan_init_stuck)
        P.status_bits |= PCH2_STATUS_LAN_INIT_DONE;
}

/* the D3hot -> D0 reset of the function (model.c's PMCSR): the MAC as at
 * power-on, its NVM-loaded registers back, the software flag clear; a
 * flag fault goes with it unless broken_always; the PHY is not reset */
void model_pch2_function_reset(void)
{
    P.function_resets++;
    global_reset();
    R(E1K_EXTCNF_CTRL) = 0;
    P.flag_dropped = 0;
    if (!P.broken_always) {
        P.swflag_ignored = 0;
        P.swflag_flaky = 0;
    }
}

static u32 status_read(void)
{
    u32 s = P.status_bits;

    if (M.link_up) {
        u32 ctrl = R(E1K_CTRL);
        unsigned spd = M.speed == 1000 ? 2u : M.speed == 100 ? 1u : 0u;
        int fd = M.full_duplex;

        /* a forced MAC (CTRL.FRCSPD, FRCDPX) reports what it was forced
         * to, whatever the partner runs (a duplex mismatch is invisible) */
        if (P.mac_speed) {
            spd = P.mac_speed == 100 ? 1u : 0u;
            fd = P.mac_full;
        }
        if (ctrl & E1K_CTRL_FRCSPD)
            spd = (ctrl & E1K_CTRL_SPD_SEL) >> 8;
        if (ctrl & E1K_CTRL_FRCDPX)
            fd = (ctrl & E1K_CTRL_FD) != 0;
        s |= E1K_STATUS_LU;
        if (fd)
            s |= E1K_STATUS_FD;
        s |= spd << E1K_STATUS_SPEED_SHIFT;
    }
    if (!(R(E1K_CTRL) & E1K_CTRL_GIO_MASTER_DISABLE) || M.gio_stuck)
        s |= E1K_STATUS_GIO_MASTER_ENABLE;
    return s;
}

static void ctrl_write(u32 v)
{
    u32 old = R(E1K_CTRL);

    if (v & E1K_CTRL_RST) {
        M.resets++;
        global_reset();
        if (v & E1K_CTRL_PHY_RST)
            phy_reset();
        return;
    }
    R(E1K_CTRL) = v;
    if ((v & E1K_CTRL_PHY_RST) && !(old & E1K_CTRL_PHY_RST))
        phy_reset();
    if ((v & E1K_CTRL_LANPHYPC_OVERRIDE) && !(v & E1K_CTRL_LANPHYPC_VALUE)) {
        P.override_low = 1;
    } else if (!(v & E1K_CTRL_LANPHYPC_OVERRIDE) && P.override_low) {
        /* the PHY power-cycled: back in PCIe-like mode unless it is dead */
        P.override_low = 0;
        P.toggles++;
        if (!P.phy_dead)
            P.phy_accessible = 1;
        phy_defaults();
    }
}

/* not in D0: the registers loaded from the NVM read 0 (a Q77 board after
 * a disable and enable: EXTCNF_CTRL, FEXTNVM, PHY_CTRL 00000000) */
static int d3_reg(u32 reg)
{
    return M.pm_state != 0 &&
           (reg == E1K_EXTCNF_CTRL || reg == E1K_FEXTNVM || reg == E1K_PHY_CTRL);
}

int model_pch2_rd(u32 reg, u32 *val)
{
    if (d3_reg(reg)) {
        *val = 0;
        return 1;
    }
    switch (reg) {
    case E1K_STATUS:
        *val = status_read();
        return 1;
    case E1K_EXTCNF_CTRL:
        /* a request made while firmware held the flag is granted when
         * firmware lets go */
        if (P.sw_request && !fw_holds_flag() && !P.sw_flag) {
            P.sw_flag = 1;
            P.flag_sets++;
        }
        *val = R(reg) & ~PCH2_EXTCNF_CTRL_SWFLAG;
        if (P.sw_flag || P.swflag_stuck)
            *val |= PCH2_EXTCNF_CTRL_SWFLAG;
        if (P.sw_flag && P.swflag_flaky && ++P.flag_reads > 1) {
            /* the hardware drops it: this read and the next see it clear */
            P.sw_flag = 0;
            P.flag_dropped = 1;
            *val &= ~PCH2_EXTCNF_CTRL_SWFLAG;
        }
        return 1;
    case E1K_FWSM:
        *val = R(reg);
        if (M.now_us < P.pcim2pci_until_us)
            *val |= E1K_FWSM_PCIM2PCI;
        return 1;
    default:
        return 0;
    }
}

int model_pch2_wr(u32 reg, u32 v)
{
    if (d3_reg(reg))
        return 1; /* not taken */
    if (M.now_us < P.pcim2pci_until_us)
        P.writes_during_pcim2pci++;
    if (P.drop_tail_reg && reg == P.drop_tail_reg) {
        P.drop_tail_reg = 0;
        return 1; /* lost to the ME's access */
    }
    switch (reg) {
    case E1K_CTRL:
        ctrl_write(v);
        return 1;
    case E1K_STATUS:
        /* LAN_INIT_DONE and PHYRA: written 0 to clear */
        P.status_bits &= v | ~(PCH2_STATUS_LAN_INIT_DONE | PCH2_STATUS_PHYRA);
        return 1;
    case E1K_EXTCNF_CTRL:
        R(reg) = v & ~PCH2_EXTCNF_CTRL_SWFLAG;
        P.flag_dropped = 0;
        if ((v & PCH2_EXTCNF_CTRL_SWFLAG) && P.swflag_ignored) {
            P.sw_request = 0;
            P.sw_flag = 0;
        } else if (v & PCH2_EXTCNF_CTRL_SWFLAG) {
            P.flag_reads = 0;
            P.sw_request = 1;
            if (!fw_holds_flag() && !P.sw_flag) {
                P.sw_flag = 1;
                P.flag_sets++;
            }
        } else {
            P.sw_request = 0;
            P.sw_flag = 0;
        }
        return 1;
    case E1K_FWSM:
    case PCH2_STRAP:
        return 1; /* read-only */
    case E1K_MDIC:
        mdic_write(v);
        return 1;
    case PCH2_KMRNCTRLSTA: {
        unsigned off = (v >> PCH2_KMRNCTRLSTA_OFFSET_SHIFT) & 0x1F;
        if (!P.sw_flag && !P.flag_dropped)
            P.unlocked_access++;
        if (v & PCH2_KMRNCTRLSTA_REN)
            R(reg) = (v & ~0xFFFFu) | P.kmrn[off];
        else
            P.kmrn[off] = (u16)v;
        return 1;
    }
    default:
        if (reg >= PCH2_SHRAL(0) && reg <= PCH2_SHRAH(PCH2_SHRA_ENTRIES - 1) && !P.sw_flag &&
            !P.flag_dropped)
            P.unlocked_access++;
        return 0;
    }
}

/* ---- the flash registers (BAR1) ---------------------------------------------------- */

static void flash_cycle(u16 ctl)
{
    unsigned cyc = (ctl & PCH2_HSFCTL_FLCYCLE_MASK) >> 1;
    unsigned n = ((ctl & PCH2_HSFCTL_FLDBCOUNT_MASK) >> PCH2_HSFCTL_FLDBCOUNT_SHIFT) + 1;
    unsigned i;

    if (cyc != 0) {
        P.flash_writes++;
        P.hsfsts |= PCH2_HSFSTS_FLCDONE;
        return;
    }
    P.flash_cycles++;
    if (P.flash_err_n > 0) {
        P.flash_err_n--;
        P.hsfsts |= PCH2_HSFSTS_FLCDONE | PCH2_HSFSTS_FLCERR;
        return;
    }
    P.fdata0 = 0;
    for (i = 0; i < n; i++)
        if (P.faddr + i < MP_FLASH_SIZE)
            P.fdata0 |= (u32)P.flash[P.faddr + i] << (8 * i);
        else
            P.fdata0 |= 0xFFu << (8 * i);
    P.hsfsts |= PCH2_HSFSTS_FLCDONE;
}

unsigned os_flash_rd16(struct e1k_hw *hw, unsigned reg)
{
    (void)hw;
    switch (reg) {
    case PCH2_FLASH_HSFSTS: {
        u16 v = P.hsfsts & (u16)~(PCH2_HSFSTS_FLDESVALID | PCH2_HSFSTS_FLCINPROG);
        if (!P.flash_no_fdv)
            v |= PCH2_HSFSTS_FLDESVALID;
        if (P.flash_busy)
            v |= PCH2_HSFSTS_FLCINPROG;
        return v;
    }
    case PCH2_FLASH_HSFCTL:
        return P.hsfctl;
    default:
        printf("model: 16-bit flash read of %#x\n", reg);
        abort();
    }
}

void os_flash_wr16(struct e1k_hw *hw, unsigned reg, unsigned val)
{
    (void)hw;
    model_trace_add(MP_FLASH_TRACE + reg, val);
    switch (reg) {
    case PCH2_FLASH_HSFSTS:
        /* FLCDONE, FLCERR, DAEL: write 1 to clear */
        P.hsfsts &= (u16)~(val & (PCH2_HSFSTS_FLCDONE | PCH2_HSFSTS_FLCERR | PCH2_HSFSTS_DAEL));
        break;
    case PCH2_FLASH_HSFCTL:
        P.hsfctl = (u16)(val & ~PCH2_HSFCTL_FLCGO);
        if (val & PCH2_HSFCTL_FLCGO)
            flash_cycle((u16)val);
        break;
    default:
        printf("model: 16-bit flash write of %#x\n", reg);
        abort();
    }
}

unsigned os_flash_rd32(struct e1k_hw *hw, unsigned reg)
{
    u32 v;

    (void)hw;
    if (model_decode_off_rd(reg, 1, &v))
        return v;
    switch (reg) {
    case PCH2_FLASH_GFPREG: return P.gfpreg;
    case PCH2_FLASH_FADDR: return P.faddr;
    case PCH2_FLASH_FDATA0: return P.fdata0;
    default:
        printf("model: 32-bit flash read of %#x\n", reg);
        abort();
    }
}

void os_flash_wr32(struct e1k_hw *hw, unsigned reg, unsigned val)
{
    (void)hw;
    model_trace_add(MP_FLASH_TRACE + reg, val);
    switch (reg) {
    case PCH2_FLASH_FADDR:
        P.faddr = val & PCH2_FLASH_LINEAR_ADDR_MASK;
        break;
    case PCH2_FLASH_FDATA0:
        P.flash_writes++;
        break;
    default:
        printf("model: 32-bit flash write of %#x\n", reg);
        abort();
    }
}

/* ---- power-on -------------------------------------------------------------------------- */

void model_pch2_power_on(const u8 *mac)
{
    model_power_on(mac);
    M.pch2 = 1;
    /* 00:19.0 as a Q77 board's BIOS leaves it (BARs as in
     * docs/hw/pch2.md section 2, sample addresses) */
    model_pci_write(0x10, 0xF7200000u, 4);
    model_pci_write(0x14, 0xF7234000u, 4);
    model_pci_write(0x18, 0x0000F021u, 4);
    M.cfg[0x02] = 0x02;
    M.cfg[0x03] = 0x15;
    M.cfg[0x08] = 0x04;
    memset(&P, 0, sizeof P);
    memset(P.flash, 0xFF, sizeof P.flash);
    /* the GbE region in sectors 1 and 2: GFPREG 0x00020001 */
    P.gfpreg = (2u << 16) | 1u;
    memset(P.flash + MP_REGION_BASE, 0, MP_BANK_BYTES);
    nvm_put(0, 0, (u16)(mac[0] | (mac[1] << 8)));
    nvm_put(0, 1, (u16)(mac[2] | (mac[3] << 8)));
    nvm_put(0, 2, (u16)(mac[4] | (mac[5] << 8)));
    nvm_put(0, PCH2_NVM_FUTURE_INIT_WORD1, PCH2_NVM_FUTURE_INIT_WORD1_VALID_CSUM);
    nvm_put(0, PCH2_NVM_SIG_WORD, 0x8000);
    model_pch2_nvm_fix_checksum(0);
    P.phy_accessible = 1;
    P.an_complete = 1;
    phy_defaults();
    R(E1K_FWSM) = PCH2_FWSM_RSPCIPHY;
    global_reset();
}
