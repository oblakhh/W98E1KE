/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * hw.c - family selection and what the families share: the register poll
 * with its timeout log (direction 7), PHY access through MDIC, the
 * interrupt registers, the ITR value (core/design.md).
 */
#include "e1k.h"
#include "os.h"
#include "hw/hw.h"

const char *e1k_family_name(enum e1k_family family)
{
    switch (family) {
    case E1K_FAMILY_82574: return "82574";
    case E1K_FAMILY_PCH2: return "pch2";
    default: return "none";
    }
}

int e1k_hw_attach(struct e1k_hw *hw, u16 vendor, u16 device)
{
    hw->ops = 0;
    hw->family = E1K_FAMILY_NONE;
    hw->device_id = device;
    hw->ims = E1K_ICR_MASK_USED;
    hw->mta_regs = E1K_MTA_REGS;
    hw->link_work_pending = 0;
    hw->link.up = 0;
    hw->link.speed = 0;
    hw->link.full_duplex = 0;
    if (vendor != E1K_VENDOR_INTEL) {
        os_log('E', "PCI %04x:%04x is not an Intel device", vendor, device);
        return E1K_ERR_UNSUPPORTED;
    }
    switch (device) {
    case E1K_DEV_82574L:
        hw->family = E1K_FAMILY_82574;
        hw->ops = &e1k_ops_82574;
        return E1K_OK;
    case E1K_DEV_82579LM:
    case E1K_DEV_82579V:
        hw->family = E1K_FAMILY_PCH2;
        hw->ops = &e1k_ops_pch2;
        return e1k_pch2_attach(hw);
    default:
        os_log('E', "PCI %04x:%04x is not a device this driver knows", vendor, device);
        return E1K_ERR_UNSUPPORTED;
    }
}

int e1k_hw_reset(struct e1k_hw *hw)
{
    hw->tail_error = 0;
    return hw->ops->reset(hw);
}

int e1k_hw_read_mac_addr(struct e1k_hw *hw)
{
    unsigned i;
    int r = hw->ops->read_mac_addr(hw);

    if (r == E1K_OK)
        for (i = 0; i < E1K_ETH_ALEN; i++)
            hw->addr[i] = hw->perm_addr[i];
    return r;
}

int e1k_hw_init(struct e1k_hw *hw)
{
    return hw->ops->init_hw(hw);
}

int e1k_hw_setup_link(struct e1k_hw *hw)
{
    return hw->ops->setup_link(hw);
}

unsigned e1k_autoneg_advertised(const struct e1k_hw *hw, u16 *anar, u16 *gbcr)
{
    unsigned adv;

    switch (hw->speed_duplex) {
    case E1K_SD_10_HALF: adv = E1K_ADV_10_HALF; break;
    case E1K_SD_10_FULL: adv = E1K_ADV_10_FULL; break;
    case E1K_SD_100_HALF: adv = E1K_ADV_100_HALF; break;
    case E1K_SD_100_FULL: adv = E1K_ADV_100_FULL; break;
    case E1K_SD_1000_FULL: adv = E1K_ADV_1000_FULL; break;
    default: adv = E1K_ADV_ALL; break;
    }
    *anar = 0;
    *gbcr = 0;
    if (adv & E1K_ADV_10_HALF)
        *anar |= E1K_NWAY_AR_10T_HD;
    if (adv & E1K_ADV_10_FULL)
        *anar |= E1K_NWAY_AR_10T_FD;
    if (adv & E1K_ADV_100_HALF)
        *anar |= E1K_NWAY_AR_100TX_HD;
    if (adv & E1K_ADV_100_FULL)
        *anar |= E1K_NWAY_AR_100TX_FD;
    if (adv & E1K_ADV_1000_FULL)
        *gbcr |= E1K_CR_1000T_FD_CAPS;
    return adv;
}

void e1k_hw_link_diag(struct e1k_hw *hw, const char *why)
{
    if (hw->family == E1K_FAMILY_PCH2) {
        pch2_link_diag(hw, why);
        return;
    }
    os_log('I', "link diag (%s): CTRL %08x STATUS %08x, speed/duplex %u%s", why,
           os_rd32(hw, E1K_CTRL), os_rd32(hw, E1K_STATUS), hw->speed_duplex,
           E1K_LINK_FORCED(hw) ? " forced" : "");
}

void e1k_hw_stop(struct e1k_hw *hw)
{
    e1k_irq_disable(hw);
    e1k_wr32(hw, E1K_RCTL, 0);
    e1k_wr32(hw, E1K_TCTL, E1K_TCTL_PSP);
    (void)os_rd32(hw, E1K_STATUS); /* flush the posted writes */
    os_msleep(10);                 /* let DMA in flight finish */
    (void)hw->ops->reset(hw);
    hw->ops->release(hw);
}

u32 e1k_itr_for_rate(u32 ints_per_s)
{
    if (ints_per_s == 0)
        return 0;
    return 1000000000u / (ints_per_s * 256u);
}

u32 e1k_itr_for_moderation(unsigned moderation)
{
    if (moderation > E1K_MOD_MAX)
        moderation = E1K_MOD_DEFAULT;
    switch (moderation) {
    case E1K_MOD_OFF: return 0;
    case E1K_MOD_LOW_LATENCY: return e1k_itr_for_rate(50000);
    case E1K_MOD_BALANCED: return e1k_itr_for_rate(20000);
    case E1K_MOD_THROUGHPUT:
    default: return e1k_itr_for_rate(8000);
    }
}

/* On an 82579 whose ME runs, an access of the ME to the MAC registers can
 * make the arbiter take a write of the host's late, and the register keeps
 * a wrong value; FWSM.PCIM2PCI is set while the ME accesses them. So every
 * write first waits for it to clear: polled every 50 us, at most 2,000
 * times (100 ms), then the write is made anyway, the first timeout logged.
 * The behaviour is Linux e1000e's for the 82579 with
 * FWSM.FW_VALID (docs/hw/pch2.md section 10, item 10); FreeBSD's shared
 * code has no such workaround. This is our own code. */
void e1k_wr32(struct e1k_hw *hw, unsigned reg, u32 val)
{
    unsigned n = 0;

    if (hw->wr_arbiter_wa) {
        while ((os_rd32(hw, E1K_FWSM) & E1K_FWSM_PCIM2PCI) && ++n < 2000)
            os_udelay(50);
        if (n >= 2000 && hw->arbiter_timeouts++ == 0)
            os_log('W', "FWSM.PCIM2PCI still set after 100 ms (FWSM %08x): register %05x "
                   "written anyway", os_rd32(hw, E1K_FWSM), reg);
    }
    os_wr32(hw, reg, val);
}

int e1k_poll(struct e1k_hw *hw, unsigned reg, u32 mask, u32 want, unsigned step_us,
             unsigned timeout_us, const char *what)
{
    unsigned waited = 0;
    u32 v;

    for (;;) {
        v = os_rd32(hw, reg);
        if ((v & mask) == want)
            return E1K_OK;
        if (waited >= timeout_us)
            break;
        os_udelay(step_us);
        waited += step_us;
    }
    os_log('E', "timeout after %u us waiting for %s: reg %05x = %08x (mask %08x, want %08x)",
           waited, what, reg, v, mask, want);
    return E1K_ERR_TIMEOUT;
}

/* MDIC: one operation at a time; Linux and FreeBSD poll for ready up to
 * 1,920 times at 50 us (docs/hw/82574.md section 4); the reply must carry
 * the register asked for */
#define MDIC_POLL_US     50
#define MDIC_TIMEOUT_US  (1920 * MDIC_POLL_US)

static int mdic_op(struct e1k_hw *hw, u32 cmd, unsigned phy_addr, unsigned reg, u16 *val)
{
    unsigned waited = 0;
    u32 mdic = cmd | ((u32)reg << E1K_MDIC_REG_SHIFT) | ((u32)phy_addr << E1K_MDIC_PHY_SHIFT);

    if (reg > 31) {
        os_log('E', "PHY register %u out of range", reg);
        return E1K_ERR_PARAM;
    }
    e1k_wr32(hw, E1K_MDIC, mdic);
    for (;;) {
        os_udelay(MDIC_POLL_US);
        waited += MDIC_POLL_US;
        mdic = os_rd32(hw, E1K_MDIC);
        if (mdic & E1K_MDIC_READY)
            break;
        if (waited >= MDIC_TIMEOUT_US) {
            os_log('E', "timeout after %u us waiting for MDIC ready (PHY %u reg %u %s): "
                   "MDIC %08x", waited, phy_addr, reg,
                   (cmd & E1K_MDIC_OP_READ) ? "read" : "write", mdic);
            return E1K_ERR_PHY;
        }
    }
    if (mdic & E1K_MDIC_ERROR) {
        os_log('E', "MDIC error (PHY %u reg %u %s): MDIC %08x", phy_addr, reg,
               (cmd & E1K_MDIC_OP_READ) ? "read" : "write", mdic);
        return E1K_ERR_PHY;
    }
    if (((mdic >> E1K_MDIC_REG_SHIFT) & 0x1F) != reg) {
        os_log('E', "MDIC answered for register %u instead of %u: MDIC %08x",
               (mdic >> E1K_MDIC_REG_SHIFT) & 0x1F, reg, mdic);
        return E1K_ERR_PHY;
    }
    if (val)
        *val = (u16)(mdic & E1K_MDIC_DATA_MASK);
    return E1K_OK;
}

int e1k_phy_read(struct e1k_hw *hw, unsigned phy_addr, unsigned reg, u16 *val)
{
    return mdic_op(hw, E1K_MDIC_OP_READ, phy_addr, reg, val);
}

int e1k_phy_write(struct e1k_hw *hw, unsigned phy_addr, unsigned reg, u16 val)
{
    return mdic_op(hw, E1K_MDIC_OP_WRITE | val, phy_addr, reg, 0);
}

void e1k_irq_enable(struct e1k_hw *hw)
{
    e1k_wr32(hw, E1K_IMS, hw->ims);
}

void e1k_irq_disable(struct e1k_hw *hw)
{
    e1k_wr32(hw, E1K_IMC, 0xFFFFFFFFu);
}

u32 e1k_irq_read(struct e1k_hw *hw)
{
    return os_rd32(hw, E1K_ICR);
}

void e1k_irq_raise(struct e1k_hw *hw, u32 causes)
{
    e1k_wr32(hw, E1K_ICS, causes);
}
