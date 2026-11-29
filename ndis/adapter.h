/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * adapter.h - the miniport's adapter context and the functions the parts
 * of ndis/ share (ndis/design.md). One adapter_t per controller, from
 * NdisAllocateMemory; NDIS hands it back as MiniportAdapterContext.
 */
#ifndef E1K_ADAPTER_H
#define E1K_ADAPTER_H

#include "ndis5.h"
#include "e1k.h"

/* buffers come in chunks of shared memory, so no allocation needs more
 * than 32 KiB of physically contiguous memory (ndis/design.md "Memory") */
#define E1K_BUFS_PER_CHUNK  16u
#define E1K_CHUNK_SIZE      (E1K_BUFS_PER_CHUNK * E1K_BUF_SIZE)
#define E1K_RX_CHUNKS       (E1K_RX_RING_SIZE / E1K_BUFS_PER_CHUNK)
#define E1K_TX_CHUNKS       (E1K_TX_RING_SIZE / E1K_BUFS_PER_CHUNK)
#define E1K_SHM_BLOCKS      (2 + E1K_RX_CHUNKS + E1K_TX_CHUNKS)

#define E1K_LOOKAHEAD_MAX   (E1K_MAX_FRAME - E1K_ETH_HLEN)  /* 1500 */

/* the lost-DPC timer (ndis/design.md section 4): its period, and how long
 * dpc_pending must stand before the timer runs the HandleInterrupt that NDIS
 * did not */
#define E1K_TIMER_MS        50u
#define E1K_LOST_DPC_US     20000u
#define E1K_TIMER_SLOTS     4u

/* The timer's storage is static, not in adapter_t: a callback NDIS still
 * has queued when MiniportHalt frees the context then finds a slot whose
 * adapter is NULL and does nothing. */
struct e1k_timer_slot {
    NDIS_MINIPORT_TIMER timer;
    struct adapter *volatile a;  /* NULL: free, or the adapter is halting */
};

struct shm_block {
    PVOID va;
    NDIS_PHYSICAL_ADDRESS pa;
    ULONG len;
};

/* the frame being indicated: what MiniportTransferData copies from */
struct rx_frame {
    const unsigned char *data;   /* the frame, header first; NULL outside an indication */
    unsigned len;                /* with the header */
};

typedef struct adapter {
    NDIS_HANDLE handle;          /* NDIS's MiniportAdapterHandle */
    struct e1k_hw hw;

    /* PCI and resources */
    unsigned short vendor, device;
    NDIS_PHYSICAL_ADDRESS bar0_pa;
    unsigned bar0_len;
    NDIS_PHYSICAL_ADDRESS bar1_pa;   /* the PCH's flash registers (pch2) */
    unsigned bar1_len;
    int have_bar1;
    unsigned irq_level, irq_vector;
    int have_mem, have_irq;

    /* what is set up, for the teardown (release_adapter) */
    int bar0_mapped;
    int bar1_mapped;
    int map_registers;
    int irq_registered;
    int shutdown_registered;
    int hw_running;              /* brought up; MiniportHalt stops it (also after the shutdown handler) */
    int stopped;                 /* 1 after a failed reset, 2 after the shutdown handler: no
                                    interrupts on, sends fail, no hang check; after 1
                                    CheckForHang retries the bring-up (ndis/design.md section 9) */

    NDIS_MINIPORT_INTERRUPT interrupt;

    /* shared memory: [0] receive descriptors, [1] transmit descriptors,
     * then the receive and the transmit buffer chunks */
    struct shm_block shm[E1K_SHM_BLOCKS];
    struct e1k_rxq rxq;
    struct e1k_txq txq;
    unsigned char *rx_buf[E1K_RX_RING_SIZE];
    unsigned char *tx_buf[E1K_TX_RING_SIZE];
    PNDIS_PACKET tx_packet[E1K_TX_RING_SIZE];

    /* interrupt state shared with the ISR (ndis/design.md "Interrupts") */
    volatile u32 icr_pending;    /* causes the ISR read, for HandleInterrupt */
    volatile u32 irq_enabled;    /* causes unmasked; 0 while masked */
    volatile u32 isr_claimed;    /* counters, for the log */
    volatile u32 isr_foreign;
    volatile u32 dpc_pending;    /* the ISR queued HandleInterrupt, which has not run yet */
    volatile int hw_busy;        /* core/ resets, brings up or stops the controller: the
                                    ISR reads no register (it only reads IMS while masked) */
    volatile u32 dpc_pending_tsc_lo, dpc_pending_tsc_hi; /* when the ISR set dpc_pending */
    int dpc_pending_seen;        /* dpc_pending at the last CheckForHang (a lost DPC) */
    u32 dpc_seen_runs;           /* HandleInterrupt runs then */
    u32 bc_reported[4];          /* breadcrumb anomalies already logged (CheckForHang) */
    int bc_if_logged;
    int bc_tmr_logged;           /* the timer's period and lock logged */

    /* the lost-DPC timer */
    struct e1k_timer_slot *tslot;    /* NULL: no timer (none free, or not started) */
    unsigned long long lost_ticks;   /* E1K_LOST_DPC_US in TSC ticks */
    int lost_seen;               /* the current dpc_pending episode was recorded */
    unsigned lost_logged;        /* W lines of recoveries so far */

    /* receive */
    int eth_check;               /* 0 not checked, 1 the block's handlers are NDIS's, -1 not */
    struct rx_frame rx_cur;

    /* transmit */
    int tx_resources_needed;     /* a send returned NDIS_STATUS_RESOURCES */
    u32 tx_done;                 /* descriptors completed since initialization (wraps) */
    u32 hang_done;               /* tx_done at the last CheckForHang */
    int hang_armed;              /* the ring had work at the last CheckForHang */
    unsigned multi_buffer_seen;  /* packets of more than one buffer sent */

    /* NDIS state */
    u32 packet_filter;           /* NDIS_PACKET_TYPE_* in force */
    u32 lookahead;
    int media_connected;         /* as last indicated (or reported at init) */
    unsigned last_speed;         /* Mbit/s, for OID_GEN_LINK_SPEED while down */

    /* configuration from the registry */
    unsigned speed_duplex, moderation;
    int force_link;              /* ForceLink: SpeedDuplex 1-4 forced, not advertised */
    int log_packets;
    unsigned debug_reset_after;  /* CheckForHang calls until a forced reset, 0 never */
    unsigned debug_hold_tx;      /* CheckForHang call from which sends are held, 0 never */
    int tx_held;                 /* DebugHoldTx: TDT not written until the next reset */
    unsigned debug_fail_reset;   /* MiniportReset bring-ups still to fail on purpose */
    unsigned debug_mdix;         /* enum e1k_mdix, the pch2 crossover; 0 the driver's */
    unsigned debug_lose_dpc;     /* every N-th claimed interrupt queues no HandleInterrupt, 0 never */
    unsigned lose_count;         /* claims since the last one lost on purpose (the ISR's) */
    unsigned hang_checks;
    unsigned down_checks;        /* CheckForHang calls in a row that found the link down */
    unsigned reset_retries;      /* CheckForHang's bring-ups after a failed reset (in a row) */

    /* counters */
    u64 tx_ok, tx_err, rx_ok, rx_err, rx_dropped;
    unsigned resets;
} adapter_t;

/* init.c */
extern NDIS_HANDLE e1k_wrapper;
NDIS_STATUS NTAPI e1k_initialize(PNDIS_STATUS open_error, PUINT medium_index,
                                 PNDIS_MEDIUM media, UINT media_count, NDIS_HANDLE handle,
                                 NDIS_HANDLE wcc);
VOID NTAPI e1k_halt(NDIS_HANDLE ctx);
NDIS_STATUS NTAPI e1k_reset(PBOOLEAN addressing_reset, NDIS_HANDLE ctx);
BOOLEAN NTAPI e1k_check_for_hang(NDIS_HANDLE ctx);
void e1k_lost_dpc_record(adapter_t *a, unsigned ctx);

/* datapath.c */
VOID NTAPI e1k_isr(PBOOLEAN recognized, PBOOLEAN queue_dpc, NDIS_HANDLE ctx);
VOID NTAPI e1k_handle_interrupt(NDIS_HANDLE ctx);
NDIS_STATUS NTAPI e1k_send(NDIS_HANDLE ctx, PNDIS_PACKET packet, UINT flags);
NDIS_STATUS NTAPI e1k_transfer_data(PNDIS_PACKET packet, PUINT transferred, NDIS_HANDLE ctx,
                                    NDIS_HANDLE rx_ctx, UINT offset, UINT len);
void e1k_irq_on(adapter_t *a);
void e1k_irq_off(adapter_t *a);
void e1k_tx_complete(adapter_t *a, unsigned ctx);   /* ctx: CR_C_* (crumbs.h) */
void e1k_tx_forget(adapter_t *a);
void e1k_indicate_link(adapter_t *a, unsigned ctx);
void e1k_dpc_body(adapter_t *a, unsigned ctx);
void e1k_bc_snapshot(adapter_t *a, int regs);

/* Windows 98 SE's NDIS.VXD 4.10.2222 internals, from its code (not NT's
 * layout; docs/windows98-ndis.md), read for the breadcrumbs only, never
 * written: in NDIS_MINIPORT_BLOCK, */
#define E1K_NB_LOCK_DW       0x02C   /* dword; byte +2Dh is the miniport lock */
#define E1K_NB_INTERRUPT     0x038   /* the NDIS_MINIPORT_INTERRUPT */
#define E1K_NB_FLAGS         0x03C
#define E1K_NB_DPC_QUEUE     0x19C   /* deferred work, type 0 (a DPC that found the lock busy) */
#define E1K_NB_TIMER_QUEUE   0x1BC   /* deferred work, type 8 (a timer that found it busy) */
#define E1K_NB_LOCK_TAG      0x394   /* who took the lock: */
#define E1K_NB_TAG_DPC       0x000A0339u   /* ndisMDpc, before MiniportHandleInterrupt */
#define E1K_NB_TAG_DPC_TIMER 0x000A03A4u   /* ndisMDpcTimer: a deferred DPC */
#define E1K_NB_TAG_TIMER     0x000A0057u   /* ndisMTimerDpc: a miniport timer */
/* in NDIS_MINIPORT_INTERRUPT (the driver's storage): */
#define E1K_NI_MINIPORT      0x034   /* the block */
#define E1K_NI_DPC_INSERTED  0x016   /* byte: the DPC's VMM global event is scheduled */
#define E1K_NI_DPC_EVENT     0x028   /* that event's handle */
#define E1K_NI_DPC_COUNT     0x038   /* byte */
/* in NDIS_MINIPORT_TIMER: */
#define E1K_NT_FUNCTION      0x048
#define E1K_NT_CONTEXT       0x04C
#define E1K_NT_MINIPORT      0x050

/* a 32-bit read at an offset of the handle, or 0xFFFFFFFF when the handle
 * is not in the system arena */
static __inline__ u32 e1k_nb_rd32(const adapter_t *a, unsigned off)
{
    unsigned long p = (unsigned long)a->handle;

    if (p < 0xC0000000ul || p > 0xFFFF0000ul || (p & 3))
        return 0xFFFFFFFFu;
    return *(const volatile u32 *)(p + off);
}

/* oid.c */
NDIS_STATUS NTAPI e1k_query(NDIS_HANDLE ctx, NDIS_OID oid, PVOID buf, ULONG len,
                            PULONG written, PULONG needed);
NDIS_STATUS NTAPI e1k_set(NDIS_HANDLE ctx, NDIS_OID oid, PVOID buf, ULONG len, PULONG read,
                          PULONG needed);
u32 e1k_filter_from_ndis(u32 packet_filter);
void e1k_log_stats_oids(adapter_t *a);

#endif
