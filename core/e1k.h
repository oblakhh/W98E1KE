/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * e1k.h - the interface of core/ to the rest of the driver (docs/design.md
 * "Architecture", core/design.md): the adapter's hardware state, the family
 * operations, the descriptor rings, the receive filter, the link state
 * machine and the statistics. Nothing here knows NDIS (direction 4); the
 * caller owns all memory (the hardware state, the rings and their
 * buffers) and serializes calls (core/design.md section 1).
 */
#ifndef E1K_E1K_H
#define E1K_E1K_H

#include "types.h"
#include "desc.h"
#include "regs.h"

/* ---- sizes ---------------------------------------------------------- */

#define E1K_RX_RING_SIZE  256u   /* descriptors; a power of two */
#define E1K_TX_RING_SIZE  256u
#define E1K_BUF_SIZE      2048u  /* bytes per receive and transmit buffer */
#define E1K_ETH_HLEN      14u
#define E1K_ETH_ALEN      6u
#define E1K_MAX_FRAME     1514u  /* without the FCS: header + 1500 */
#define E1K_MIN_FRAME     60u    /* without the FCS; shorter frames are padded */
#define E1K_MC_LIST_MAX   32u    /* multicast addresses the driver accepts */

_Static_assert((E1K_RX_RING_SIZE & (E1K_RX_RING_SIZE - 1)) == 0, "ring size power of 2");
_Static_assert((E1K_TX_RING_SIZE & (E1K_TX_RING_SIZE - 1)) == 0, "ring size power of 2");

/* ---- results -------------------------------------------------------- */

#define E1K_OK                  0
#define E1K_ERR_TIMEOUT        (-1)  /* a wait ran out (logged with its registers) */
#define E1K_ERR_PHY            (-2)
#define E1K_ERR_NVM            (-3)
#define E1K_ERR_UNSUPPORTED    (-4)  /* not a device this driver knows */
#define E1K_ERR_NOT_IMPLEMENTED (-5) /* a known family whose code is not there yet */
#define E1K_ERR_PARAM          (-6)
#define E1K_ERR_CONFLICT       (-7)  /* another device decodes inside a BAR of ours */

/* ---- configuration ---------------------------------------------------- */

enum e1k_family {
    E1K_FAMILY_NONE = 0,
    E1K_FAMILY_82574,   /* 82574L, QEMU's e1000e */
    E1K_FAMILY_PCH2     /* 82579LM/V on the 6 and 7 Series PCH */
};

/* the crossover the pch2 PHY is set to (0.18): the driver's choice
 * (automatic when autonegotiating, MDI with a speed forced by ForceLink),
 * or one forced by the registry's DebugMdix for a test */
enum e1k_mdix {
    E1K_MDIX_DEFAULT = 0,
    E1K_MDIX_MDI = 1,
    E1K_MDIX_MDIX = 2,
    E1K_MDIX_MAX = 2
};

/* the "SpeedDuplex" Advanced property (install/W98E1KE.INF; core/design.md
 * section 10, "Link modes") */
enum e1k_speed_duplex {
    E1K_SD_AUTO = 0,        /* autonegotiation advertising 10/100 half and full, 1000 full */
    E1K_SD_10_HALF = 1,     /* 1-5: autonegotiation advertising that one mode */
    E1K_SD_10_FULL = 2,
    E1K_SD_100_HALF = 3,
    E1K_SD_100_FULL = 4,
    E1K_SD_1000_FULL = 5
};
#define E1K_SD_MAX E1K_SD_1000_FULL
/* the values the registry's ForceLink (hw->force_link) forces on MAC and
 * PHY, autonegotiation off (1-4; 1000BASE-T cannot be forced) */
#define E1K_SD_FORCEABLE(sd) ((sd) >= E1K_SD_10_HALF && (sd) <= E1K_SD_100_FULL)
/* the link set-up forces speed and duplex (core/design.md section 10,
 * "Link modes") */
#define E1K_LINK_FORCED(hw) ((hw)->force_link && E1K_SD_FORCEABLE((hw)->speed_duplex))

/* the modes autonegotiation advertises (Intel's phy.autoneg_advertised);
 * 1000 half is never advertised, as in Intel's code */
#define E1K_ADV_10_HALF   0x01u
#define E1K_ADV_10_FULL   0x02u
#define E1K_ADV_100_HALF  0x04u
#define E1K_ADV_100_FULL  0x08u
#define E1K_ADV_1000_FULL 0x20u
#define E1K_ADV_ALL       0x2Fu

/* the "InterruptModeration" Advanced property: interrupts per second */
enum e1k_moderation {
    E1K_MOD_OFF = 0,          /* ITR 0: no throttling */
    E1K_MOD_LOW_LATENCY = 1,  /* 50,000 per second, the default (docs/performance.md) */
    E1K_MOD_BALANCED = 2,     /* 20,000 per second */
    E1K_MOD_THROUGHPUT = 3    /* 8,000 per second */
};
#define E1K_MOD_MAX E1K_MOD_THROUGHPUT
/* without the registry value, or with one out of range (the INF's default too) */
#define E1K_MOD_DEFAULT E1K_MOD_LOW_LATENCY

/* packet filter: core's own flags; ndis/ maps NDIS_PACKET_TYPE_* to them */
#define E1K_FILTER_DIRECTED   0x01u
#define E1K_FILTER_MULTICAST  0x02u  /* the multicast list (MTA hash) */
#define E1K_FILTER_ALL_MULTI  0x04u
#define E1K_FILTER_BROADCAST  0x08u
#define E1K_FILTER_PROMISC    0x10u

/* ---- state ------------------------------------------------------------ */

struct e1k_hw;

/* What a family provides (core/hw/). Every function returns E1K_OK or an
 * E1K_ERR_* code after logging the cause. */
struct e1k_hw_ops {
    const char *name;
    /* global reset of the MAC; leaves interrupts masked, receive and
     * transmit off */
    int (*reset)(struct e1k_hw *hw);
    /* the permanent address into hw->perm_addr */
    int (*read_mac_addr)(struct e1k_hw *hw);
    /* after reset: take control from firmware, address filters, link
     * set-up, statistics cleared */
    int (*init_hw)(struct e1k_hw *hw);
    /* the link set-up of hw->speed_duplex (part of init_hw, again on a change) */
    int (*setup_link)(struct e1k_hw *hw);
    /* after the link came up or went down: the family's workarounds; sets
     * hw->link_work_pending when they must be run again (bounded waits,
     * core/design.md "Link") */
    void (*link_change)(struct e1k_hw *hw);
    /* give control back to firmware (halt, shutdown) */
    void (*release)(struct e1k_hw *hw);
};

struct e1k_stats {
    u64 gprc, gptc;           /* good packets received, transmitted */
    u64 crcerrs, algnerrc, rxerrc, mpc, rnbc, ruc, roc;
    u64 scc, mcc, ecol, latecol, colc;
};

/* ring positions; count is a power of two, one descriptor stays unused so
 * that next_to_use == next_to_clean always means "empty" */
struct e1k_ring {
    u32 count;
    u32 next_to_use;
    u32 next_to_clean;
};

struct e1k_rxq {
    volatile struct e1k_rx_desc *desc;  /* E1K_RX_RING_SIZE descriptors */
    u32 desc_pa;                        /* their physical address, 128-byte aligned */
    u32 buf_pa[E1K_RX_RING_SIZE];       /* one E1K_BUF_SIZE buffer per descriptor */
    struct e1k_ring ring;
};

struct e1k_txq {
    volatile struct e1k_tx_desc *desc;
    u32 desc_pa;
    u32 buf_pa[E1K_TX_RING_SIZE];
    struct e1k_ring ring;
};

struct e1k_link {
    int up;                 /* STATUS.LU as last seen */
    unsigned speed;         /* Mbit/s: 10, 100, 1000; 0 when down */
    int full_duplex;
};

/* the pch2 family's own state (core/hw/pch2.c, core/design.md "pch2") */
struct e1k_pch2 {
    int probed;                     /* the probe of the first reset is done */
    u32 phy_id;                     /* with the revision masked; 0 unknown */
    u32 fwsm_at_probe;              /* FWSM as the probe found it */
    u32 flash_base;                 /* the GbE region in the flash, bytes */
    u32 bank_words;                 /* the size of one NVM bank, words */
    int flag_held;                  /* the driver holds EXTCNF_CTRL.SWFLAG */
    unsigned flag_timeouts;         /* software flag waits that ran out */
    unsigned flag_lost;             /* the flag found clear at its release */
    unsigned pm_resets;             /* function resets by the probe (core/pci.c) */
    int mac_forced;                 /* autonegotiating, the MAC forced to the PHY's
                                       speed after a link by parallel detection;
                                       undone at link down */
};

struct e1k_hw {
    /* set by the caller before e1k_hw_attach */
    volatile unsigned char *bar0;   /* BAR0 mapped, for os_rd32/os_wr32 */
    volatile unsigned char *bar1;   /* BAR1 mapped (pch2's flash registers), for
                                       os_flash_*; set before e1k_hw_reset */
    void *os;                       /* the caller's context, for os.h */
    unsigned speed_duplex;          /* enum e1k_speed_duplex */
    int force_link;                 /* registry ForceLink: SpeedDuplex 1-4 forced,
                                       autonegotiation off */
    unsigned mdix;                  /* enum e1k_mdix: the crossover (pch2; registry
                                       DebugMdix) */
    unsigned itr;                   /* ITR value, 256 ns units, 0 = off */

    /* set by e1k_hw_attach */
    const struct e1k_hw_ops *ops;
    enum e1k_family family;
    u16 device_id;
    unsigned mta_regs;              /* MTA registers of the family: 128, pch2 32 */

    u8 perm_addr[E1K_ETH_ALEN];     /* the NVM's address */
    u8 addr[E1K_ETH_ALEN];          /* the address in use (RAR0) */

    struct e1k_link link;
    int link_work_pending;          /* the family's link_change could not finish
                                       its work (core/design.md "Link");
                                       e1k_link_update runs it again */
    u32 filter;                     /* E1K_FILTER_* in force */
    u32 rctl;                       /* RCTL as last written */
    u32 mta[E1K_MTA_REGS];          /* the multicast hash table as written */
    u8 mc_list[E1K_MC_LIST_MAX * E1K_ETH_ALEN]; /* the protocols' multicast list */
    unsigned mc_count;
    u32 ims;                        /* interrupt causes the driver uses */
    int wr_arbiter_wa;              /* pch2 whose ME runs: e1k_wr32 waits for
                                       FWSM.PCIM2PCI, tails are read back
                                       (core/design.md section 10, "Register writes") */
    unsigned arbiter_timeouts;      /* e1k_wr32 waits that ran out */
    int tail_error;                 /* a tail write read back wrong: the caller
                                       resets (e1k_hw_reset clears it) */
    struct e1k_stats stats;
    struct e1k_pch2 pch2;
};

/* ---- hardware: core/hw.c and the families ----------------------------- */

/* Selects the family by PCI ID. E1K_ERR_UNSUPPORTED for an unknown device,
 * E1K_ERR_NOT_IMPLEMENTED for a family whose code is not there yet. */
int e1k_hw_attach(struct e1k_hw *hw, u16 vendor, u16 device);
const char *e1k_family_name(enum e1k_family family);

int e1k_hw_reset(struct e1k_hw *hw);
int e1k_hw_read_mac_addr(struct e1k_hw *hw);
int e1k_hw_init(struct e1k_hw *hw);
int e1k_hw_setup_link(struct e1k_hw *hw);
/* one 'I' log line of the link as MAC and PHY see it (CTRL, STATUS and,
 * on pch2, the PHY's control, status, advertisement, partner ability,
 * 0.26 and K1), for a link that does not come up; bounded waits only,
 * any context */
void e1k_hw_link_diag(struct e1k_hw *hw, const char *why);
/* the modes hw->speed_duplex advertises (E1K_ADV_*: all for 0, the one
 * mode for 1-5) and their bits of PHY 0.4 (10/100 half and full) and 0.9
 * (1000BASE-T full), for the families' autonegotiation set-up */
unsigned e1k_autoneg_advertised(const struct e1k_hw *hw, u16 *anar, u16 *gbcr);
/* interrupts off, receive and transmit off, global reset, control back to
 * firmware: for halt and shutdown; no waits beyond the reset's */
void e1k_hw_stop(struct e1k_hw *hw);

/* ---- PCI configuration space: core/pci.c (MiniportInitialize only) ------- */

/* The function into D0 before BAR0 is touched (core/design.md section 2,
 * "PCI power state"): the power management capability's PMCSR logged; if
 * the function is not in D0 it is put there, 10 ms waited and the
 * configuration header restored if the transition reset it. E1K_OK also
 * without the capability; E1K_ERR_TIMEOUT if PMCSR still shows another
 * state. */
int e1k_pci_power_up(struct e1k_hw *hw);
/* A function reset by D0 -> D3hot -> D0 (PCI PM, PMCSR.No_Soft_Reset
 * clear), the configuration header saved and restored around it; for a
 * controller that the reset of its driver cannot bring back.
 * E1K_ERR_UNSUPPORTED without the capability or with No_Soft_Reset set. */
int e1k_pci_pm_reset(struct e1k_hw *hw);
/* Nobody else inside a memory BAR of ours (core/design.md section 2,
 * "Another decoder in a BAR"): the function's memory decoding off for the
 * instant, one 32-bit read at offset 0 of every 4 KiB page of BAR0 (bar 0,
 * os_rd32) or BAR1 (bar 1, os_flash_rd32) of len bytes, decoding back on.
 * A read that finds neither all ones nor 0 (what unclaimed addresses
 * return) is another device. Before the first register write of
 * MiniportInitialize: E1K_OK, or E1K_ERR_CONFLICT with an E line naming the
 * first address that answered and what it read. */
int e1k_pci_bar_check(struct e1k_hw *hw, unsigned bar, unsigned len);

/* the ITR value for a moderation setting (enum e1k_moderation) and for a
 * rate in interrupts per second (1e9 / (rate * 256)) */
u32 e1k_itr_for_rate(u32 ints_per_s);
u32 e1k_itr_for_moderation(unsigned moderation);

/* PHY registers through MDIC (core/hw.c); E1K_ERR_PHY on a timeout or an
 * error bit, logged with MDIC */
int e1k_phy_read(struct e1k_hw *hw, unsigned phy_addr, unsigned reg, u16 *val);
int e1k_phy_write(struct e1k_hw *hw, unsigned phy_addr, unsigned reg, u16 val);

/* Every MAC register write of core/: os_wr32, preceded on a pch2 whose ME
 * runs (hw->wr_arbiter_wa) by a wait of at most 100 ms for
 * FWSM.PCIM2PCI to clear (core/design.md section 10, "Register writes") */
void e1k_wr32(struct e1k_hw *hw, unsigned reg, u32 val);

/* polls reg until (value & mask) == want, every step_us, at most
 * timeout_us; logs reg, its value and what for on a timeout */
int e1k_poll(struct e1k_hw *hw, unsigned reg, u32 mask, u32 want, unsigned step_us,
             unsigned timeout_us, const char *what);

/* ---- interrupts --------------------------------------------------------- */

void e1k_irq_enable(struct e1k_hw *hw);           /* IMS = hw->ims */
void e1k_irq_disable(struct e1k_hw *hw);          /* IMC = all */
u32 e1k_irq_read(struct e1k_hw *hw);              /* ICR: read clears */
void e1k_irq_raise(struct e1k_hw *hw, u32 causes);/* ICS */

/* ---- rings: core/rxtx.c ------------------------------------------------- */

static __inline__ u32 e1k_ring_next(const struct e1k_ring *r, u32 i)
{
    return (i + 1) & (r->count - 1);
}

static __inline__ u32 e1k_ring_used(const struct e1k_ring *r)
{
    return (r->next_to_use - r->next_to_clean) & (r->count - 1);
}

static __inline__ u32 e1k_ring_free(const struct e1k_ring *r)
{
    return r->count - 1 - e1k_ring_used(r);
}

/* Receive: descriptors filled with the buffers, RFCTL.EXTEN, the ring
 * programmed (RDBAL..RDT, all descriptors but one given to the hardware),
 * RDTR, RADV, ITR; receive is enabled by e1k_set_filter (RCTL last). */
void e1k_rx_init(struct e1k_hw *hw, struct e1k_rxq *q);
/* The next completed descriptor: its index, or -1 when there is none.
 * *len and *staterr (E1K_RXD_STAT_*, E1K_RXD_ERR_*) from its write-back. */
int e1k_rx_peek(struct e1k_rxq *q, u32 *len, u32 *staterr);
/* Descriptor idx (the one e1k_rx_peek returned) back to empty; the
 * hardware gets it with the next e1k_rx_give_back. */
void e1k_rx_done(struct e1k_rxq *q, u32 idx);
/* RDT = the last descriptor done: every cleaned descriptor back to the
 * hardware */
void e1k_rx_give_back(struct e1k_hw *hw, struct e1k_rxq *q);
/* the RDT value that gives back everything cleaned: next_to_clean - 1 */
static __inline__ u32 e1k_rx_tail(const struct e1k_rxq *q)
{
    return (q->ring.next_to_clean - 1) & (q->ring.count - 1);
}

/* Transmit: ring programmed (TDBAL..TDT), TIPG, then TCTL with EN. */
void e1k_tx_init(struct e1k_hw *hw, struct e1k_txq *q);
/* The descriptor for the next frame of len bytes in buffer idx (the
 * caller has copied it to buf_pa[idx] first): EOP | IFCS | RS. Returns
 * idx, or -1 when the ring is full. The hardware sees it after
 * e1k_tx_kick. */
int e1k_tx_post(struct e1k_txq *q, u32 len);
void e1k_tx_kick(struct e1k_hw *hw, struct e1k_txq *q);  /* TDT = next_to_use */
/* The oldest posted descriptor if the hardware is done with it (DD), its
 * index (and its status byte into *status if not NULL), and the descriptor
 * is free again; -1 otherwise. */
int e1k_tx_reclaim(struct e1k_txq *q, u8 *status);
static __inline__ u32 e1k_tx_pending(const struct e1k_txq *q)
{
    return e1k_ring_used(&q->ring);
}

/* ---- receive filter: core/filter.c ---------------------------------------- */

/* the MTA bit of a multicast address with RCTL.MO 00: address bits 47:36
 * for the 128-register table of the 82574L */
u32 e1k_mta_hash(const u8 *addr);
/* the same for a table of mta_regs registers (128: bits 47:36, 32 on the
 * PCH: bits 47:38; e1000_hash_mc_addr_generic) */
u32 e1k_mta_hash_n(const u8 *addr, unsigned mta_regs);
/* RCTL for the filter flags (enable, 2 KiB buffers, strip CRC) */
u32 e1k_rctl_for_filter(u32 filter);
/* RAR0 = addr, valid; hw->addr = addr */
void e1k_set_rar0(struct e1k_hw *hw, const u8 *addr);
/* the multicast list (n addresses of 6 bytes, n <= E1K_MC_LIST_MAX) into
 * the MTA; with E1K_FILTER_MULTICAST off the table is kept empty */
int e1k_set_mc_list(struct e1k_hw *hw, const u8 *list, unsigned n);
/* the filter flags into RCTL (and the MTA emptied or refilled) */
void e1k_set_filter(struct e1k_hw *hw, u32 filter);
void e1k_clear_mta(struct e1k_hw *hw);

/* ---- link: core/link.c ---------------------------------------------------- */

#define E1K_LINK_NO_CHANGE 0
#define E1K_LINK_WENT_UP   1
#define E1K_LINK_WENT_DOWN 2

/* STATUS into speed and duplex (pure) */
void e1k_link_decode(u32 status, struct e1k_link *link);
/* reads STATUS, updates hw->link, runs the family's link_change on a
 * change; returns E1K_LINK_* */
int e1k_link_update(struct e1k_hw *hw);

/* ---- statistics: core/stats.c --------------------------------------------- */

/* adds the clear-on-read counters into hw->stats */
void e1k_stats_update(struct e1k_hw *hw);
/* reads and discards them (after a reset) */
void e1k_stats_clear_hw(struct e1k_hw *hw);

#endif
