/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * filter.c - the receive filter (core/design.md
 * "Receive filter"): our address in RAR0, multicast through the hash
 * table MTA (4096 bits on the 82574L, 1024 on the PCH), broadcast,
 * all-multicast and promiscuous by RCTL bits.
 */
#include "e1k.h"
#include "os.h"

/* RCTL.MO 00: the hash is bits 47:36 of the destination address, the
 * address taken as a 48-bit number with its first byte least significant
 * (as RAL/RAH hold it): the 8 bits of byte 5 above the upper 4 of byte 4
 * (e1000_hash_mc_addr_generic with mc_filter_type 0) */
u32 e1k_mta_hash(const u8 *addr)
{
    return (((u32)addr[5] << 4) | ((u32)addr[4] >> 4)) & 0xFFFu;
}

/* the table's top bits of the address: with 32 registers (1024 bits, the
 * PCH) bits 47:38, the upper 2 bits of byte 4 below byte 5 */
u32 e1k_mta_hash_n(const u8 *addr, unsigned mta_regs)
{
    if (mta_regs == 32)
        return (((u32)addr[5] << 2) | ((u32)addr[4] >> 6)) & 0x3FFu;
    return e1k_mta_hash(addr);
}

/* the family's table size; a caller that never attached gets the 82574L's */
static unsigned mta_regs(const struct e1k_hw *hw)
{
    return hw->mta_regs && hw->mta_regs < E1K_MTA_REGS ? hw->mta_regs : E1K_MTA_REGS;
}

u32 e1k_rctl_for_filter(u32 filter)
{
    /* enabled, 2 KiB buffers (BSIZE 00, BSEX 0), CRC stripped, legacy
     * descriptors, MO 00, no long packets; directed frames always pass
     * RAR0 */
    u32 rctl = E1K_RCTL_EN | E1K_RCTL_SZ_2048 | E1K_RCTL_SECRC;

    if (filter & E1K_FILTER_BROADCAST)
        rctl |= E1K_RCTL_BAM;
    if (filter & (E1K_FILTER_ALL_MULTI | E1K_FILTER_PROMISC))
        rctl |= E1K_RCTL_MPE;
    if (filter & E1K_FILTER_PROMISC)
        rctl |= E1K_RCTL_UPE | E1K_RCTL_BAM;
    return rctl;
}

void e1k_set_rar0(struct e1k_hw *hw, const u8 *a)
{
    unsigned i;

    for (i = 0; i < E1K_ETH_ALEN; i++)
        hw->addr[i] = a[i];
    e1k_wr32(hw, E1K_RAL0, (u32)a[0] | ((u32)a[1] << 8) | ((u32)a[2] << 16) | ((u32)a[3] << 24));
    e1k_wr32(hw, E1K_RAH0, (u32)a[4] | ((u32)a[5] << 8) | E1K_RAH_AV);
}

static void write_mta(struct e1k_hw *hw)
{
    unsigned i;

    for (i = 0; i < mta_regs(hw); i++)
        e1k_wr32(hw, E1K_MTA + 4 * i, hw->mta[i]);
}

void e1k_clear_mta(struct e1k_hw *hw)
{
    unsigned i;

    for (i = 0; i < E1K_MTA_REGS; i++)
        hw->mta[i] = 0;
    write_mta(hw);
}

static void mta_from_list(struct e1k_hw *hw)
{
    unsigned i;
    u32 h;

    for (i = 0; i < E1K_MTA_REGS; i++)
        hw->mta[i] = 0;
    if (hw->filter & E1K_FILTER_MULTICAST) {
        for (i = 0; i < hw->mc_count; i++) {
            h = e1k_mta_hash_n(&hw->mc_list[i * E1K_ETH_ALEN], mta_regs(hw));
            hw->mta[h >> 5] |= 1u << (h & 31);
        }
    }
    write_mta(hw);
}

int e1k_set_mc_list(struct e1k_hw *hw, const u8 *list, unsigned n)
{
    unsigned i;

    if (n > E1K_MC_LIST_MAX)
        return E1K_ERR_PARAM;
    for (i = 0; i < n * E1K_ETH_ALEN; i++)
        hw->mc_list[i] = list[i];
    hw->mc_count = n;
    mta_from_list(hw);
    return E1K_OK;
}

void e1k_set_filter(struct e1k_hw *hw, u32 filter)
{
    hw->filter = filter;
    mta_from_list(hw);
    hw->rctl = e1k_rctl_for_filter(filter);
    e1k_wr32(hw, E1K_RCTL, hw->rctl);
}
