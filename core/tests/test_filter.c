/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/* test_filter.c - core/filter.c: the MTA hash against known vectors, the
 * multicast table, RCTL for each filter mode, RAR0 (make test) */
#include "e1k.h"
#include "model.h"
#include "check.h"

static struct e1k_hw hw;
static const u8 mac[6] = { 0x52, 0x54, 0x00, 0xe1, 0x00, 0x01 };

/* the hash by its definition: bits 47:36 of the address as a 48-bit
 * number, first byte least significant (RAL/RAH order) */
static u32 hash_by_definition(const u8 *a)
{
    u64 v = 0;
    int i;

    for (i = 5; i >= 0; i--)
        v = (v << 8) | a[i];
    return (u32)(v >> 36) & 0xFFF;
}

static u32 mta_bit(u32 h)
{
    return (model_last_write(E1K_MTA + 4 * (h >> 5)) >> (h & 31)) & 1;
}

static void test_hash(void)
{
    static const struct { u8 a[6]; u32 h; } v[] = {
        { { 0x01, 0x00, 0x5E, 0x00, 0x00, 0x01 }, 0x010 }, /* 224.0.0.1, all hosts */
        { { 0x01, 0x00, 0x5E, 0x00, 0x00, 0x02 }, 0x020 }, /* 224.0.0.2 */
        { { 0x01, 0x00, 0x5E, 0x00, 0x00, 0xFB }, 0xFB0 }, /* 224.0.0.251 */
        { { 0x01, 0x00, 0x5E, 0x7F, 0xFF, 0xFA }, 0xFAF }, /* 239.255.255.250 */
        { { 0x33, 0x33, 0xFF, 0x12, 0x34, 0x56 }, 0x563 },
        { { 0x03, 0x00, 0x00, 0x00, 0x00, 0x01 }, 0x010 }, /* NetBEUI functional */
        { { 0x09, 0x00, 0x2B, 0x00, 0x00, 0x0F }, 0x0F0 },
        { { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF }, 0xFFF },
        { { 0x01, 0x00, 0x00, 0x00, 0x10, 0x00 }, 0x001 },
        { { 0x01, 0x00, 0x00, 0x00, 0xF0, 0x80 }, 0x80F },
    };
    unsigned i, j;
    u8 a[6];

    for (i = 0; i < sizeof v / sizeof v[0]; i++) {
        CHECK_EQ(e1k_mta_hash(v[i].a), v[i].h);
        CHECK_EQ(hash_by_definition(v[i].a), v[i].h);
    }
    /* every value of bytes 4 and 5 */
    for (i = 0; i < 256; i++)
        for (j = 0; j < 256; j++) {
            a[0] = 0x01; a[1] = 0x00; a[2] = 0x5E; a[3] = 0x11;
            a[4] = (u8)i; a[5] = (u8)j;
            if (e1k_mta_hash(a) != hash_by_definition(a))
                CHECK_EQ(e1k_mta_hash(a), hash_by_definition(a));
        }
}

static void test_mta(void)
{
    static const u8 list[3 * 6] = {
        0x01, 0x00, 0x5E, 0x00, 0x00, 0x01,
        0x01, 0x00, 0x5E, 0x7F, 0xFF, 0xFA,
        0x33, 0x33, 0xFF, 0x12, 0x34, 0x56,
    };
    static u8 big[33 * 6];
    unsigned i, set;

    model_clear_trace();
    e1k_set_filter(&hw, E1K_FILTER_DIRECTED | E1K_FILTER_MULTICAST);
    CHECK_EQ(e1k_set_mc_list(&hw, list, 3), E1K_OK);
    CHECK_EQ(mta_bit(0x010), 1);
    CHECK_EQ(mta_bit(0xFAF), 1);
    CHECK_EQ(mta_bit(0x563), 1);
    for (i = 0, set = 0; i < 4096; i++)
        set += mta_bit(i);
    CHECK_EQ(set, 3);
    CHECK_EQ(model_last_write(E1K_MTA + 4 * (0xFAF >> 5)), 1u << (0xFAF & 31));
    CHECK_EQ(hw.mta[0], 1u << 16);
    /* without MULTICAST the table is empty, and filled again after */
    e1k_set_filter(&hw, E1K_FILTER_DIRECTED | E1K_FILTER_BROADCAST);
    for (i = 0, set = 0; i < 4096; i++)
        set += mta_bit(i);
    CHECK_EQ(set, 0);
    e1k_set_filter(&hw, E1K_FILTER_DIRECTED | E1K_FILTER_MULTICAST);
    for (i = 0, set = 0; i < 4096; i++)
        set += mta_bit(i);
    CHECK_EQ(set, 3);
    /* an empty list */
    CHECK_EQ(e1k_set_mc_list(&hw, list, 0), E1K_OK);
    for (i = 0, set = 0; i < 4096; i++)
        set += mta_bit(i);
    CHECK_EQ(set, 0);
    /* 32 is the limit */
    CHECK_EQ(e1k_set_mc_list(&hw, big, 33), E1K_ERR_PARAM);
    CHECK_EQ(e1k_set_mc_list(&hw, big, 32), E1K_OK);
}

static void test_rctl(void)
{
    const u32 base = E1K_RCTL_EN | E1K_RCTL_SECRC;
    const u32 fixed = (3u << 16) | (1u << 25) | E1K_RCTL_LPE | (3u << 10) | E1K_RCTL_MO_MASK |
                      E1K_RCTL_SBP | (3u << 6);

    CHECK_EQ(e1k_rctl_for_filter(0), base);
    CHECK_EQ(e1k_rctl_for_filter(E1K_FILTER_DIRECTED), base);
    CHECK_EQ(e1k_rctl_for_filter(E1K_FILTER_DIRECTED | E1K_FILTER_BROADCAST), base | E1K_RCTL_BAM);
    CHECK_EQ(e1k_rctl_for_filter(E1K_FILTER_DIRECTED | E1K_FILTER_MULTICAST), base);
    CHECK_EQ(e1k_rctl_for_filter(E1K_FILTER_ALL_MULTI), base | E1K_RCTL_MPE);
    CHECK_EQ(e1k_rctl_for_filter(E1K_FILTER_PROMISC),
             base | E1K_RCTL_UPE | E1K_RCTL_MPE | E1K_RCTL_BAM);
    CHECK_EQ(e1k_rctl_for_filter(0x1F),
             base | E1K_RCTL_UPE | E1K_RCTL_MPE | E1K_RCTL_BAM);
    /* 2 KiB buffers (BSIZE 00, BSEX 0), no long packets, no loopback,
     * legacy descriptors, MO 00, no bad packets, in every mode */
    CHECK_EQ(e1k_rctl_for_filter(0x1F) & fixed, 0);
    model_clear_trace();
    e1k_set_filter(&hw, E1K_FILTER_DIRECTED | E1K_FILTER_BROADCAST | E1K_FILTER_MULTICAST);
    CHECK_EQ(model_last_write(E1K_RCTL), base | E1K_RCTL_BAM);
    CHECK_EQ(hw.rctl, base | E1K_RCTL_BAM);
    CHECK_EQ(hw.filter, E1K_FILTER_DIRECTED | E1K_FILTER_BROADCAST | E1K_FILTER_MULTICAST);
}

static void test_rar(void)
{
    static const u8 laa[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };

    e1k_set_rar0(&hw, laa);
    CHECK_EQ(model_last_write(E1K_RAL0), 0x33221102u);
    CHECK_EQ(model_last_write(E1K_RAH0), 0x5544u | E1K_RAH_AV);
    CHECK_EQ(hw.addr[0], 0x02);
    CHECK_EQ(hw.addr[5], 0x55);
}

int main(void)
{
    model_power_on(mac);
    CHECK_EQ(e1k_hw_attach(&hw, 0x8086, 0x10D3), E1K_OK);
    test_hash();
    test_mta();
    test_rctl();
    test_rar();
    return check_done("test_filter");
}
