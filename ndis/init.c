/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * init.c - MiniportInitialize, MiniportHalt, MiniportReset,
 * MiniportCheckForHang and the shutdown handler (ndis/design.md "Entry
 * points"): the registry, the PCI resources, shared memory, the
 * controller's bring-up through core/, and the teardown in reverse.
 */
#include "adapter.h"
#include "bc.h"
#include "delay.h"
#include "io.h"
#include "log.h"
#include "os.h"
#include "regs.h"
#include "version.h"

/* how long MiniportInitialize waits for the link, so that TCP/IP's first
 * DHCP request finds it up (autonegotiation takes 2 to 3 s on a real
 * PHY, 0.5 s in QEMU; a real 82579 2.4 to 3.0 s after its PHY
 * reset, docs/hw/pch2.md section 11) */
#define LINK_WAIT_MS   5000
#define LINK_POLL_MS   100

/* ---- the registry (design direction 9) ---------------------------------- */

static unsigned wlen(const WCHAR *w)
{
    unsigned n = 0;

    while (w[n])
        n++;
    return n;
}

/* the integer value of a registry parameter. The keyword is tried as NT's
 * UNICODE_STRING first and, if NDIS finds nothing, as an ANSI_STRING
 * (docs/windows98-ndis.md "Strings and configuration"); a string value is parsed here.
 * Returns 1 with *out set, or 0 when the parameter is not there. */
static int read_param(NDIS_HANDLE cfg, const WCHAR *wname, const char *aname, unsigned *out)
{
    NDIS_STRING us;
    ANSI_STRING as;
    PNDIS_CONFIGURATION_PARAMETER p = NULL;
    NDIS_STATUS st;
    const char *form = "Unicode";
    unsigned v = 0, i, n;

    us.Buffer = (PWSTR)wname;
    us.Length = (USHORT)(2 * wlen(wname));
    us.MaximumLength = (USHORT)(us.Length + 2);
    NdisReadConfiguration(&st, &p, cfg, &us, NdisParameterInteger);
    if (st != NDIS_STATUS_SUCCESS) {
        as.Buffer = (PCHAR)aname;
        for (n = 0; aname[n]; n++)
            ;
        as.Length = (USHORT)n;
        as.MaximumLength = (USHORT)(n + 1);
        form = "ANSI";
        NdisReadConfiguration(&st, &p, cfg, (PNDIS_STRING)&as, NdisParameterInteger);
    }
    if (st != NDIS_STATUS_SUCCESS || !p) {
        LOGD("registry %s: not there (Unicode and ANSI keyword: %08x)", aname, (unsigned)st);
        return 0;
    }
    switch (p->ParameterType) {
    case NdisParameterInteger:
    case NdisParameterHexInteger:
        v = p->ParameterData.IntegerData;
        break;
    case NdisParameterString: {
        /* decimal digits, as UTF-16 or as 8-bit characters */
        const unsigned char *b = (const unsigned char *)p->ParameterData.StringData.Buffer;
        unsigned len = p->ParameterData.StringData.Length;
        int wide = len >= 2 && b && b[1] == 0;
        for (i = 0; b && i < len; i += wide ? 2 : 1) {
            if (b[i] < '0' || b[i] > '9')
                break;
            v = v * 10 + (b[i] - '0');
        }
        break;
    }
    default:
        LOGW("registry %s: parameter type %u not understood", aname, (unsigned)p->ParameterType);
        return 0;
    }
    LOGI("registry %s = %u (%s keyword, parameter type %u)", aname, v, form,
         (unsigned)p->ParameterType);
    *out = v;
    return 1;
}

static const WCHAR kw_speed_duplex[] = L"SpeedDuplex";
static const WCHAR kw_force_link[] = L"ForceLink";
static const WCHAR kw_moderation[] = L"InterruptModeration";
static const WCHAR kw_log_packets[] = L"LogPackets";
static const WCHAR kw_debug_reset[] = L"DebugResetAfter";
static const WCHAR kw_debug_hold_tx[] = L"DebugHoldTx";
static const WCHAR kw_debug_fail_reset[] = L"DebugFailReset";
static const WCHAR kw_debug_lose_dpc[] = L"DebugLoseDpc";
static const WCHAR kw_debug_mdix[] = L"DebugMdix";
static const WCHAR kw_log_ring[] = L"LogRing";
static const WCHAR kw_pm_boot[] = L"PmBoot";

/* the log ring's linear address into the driver key as LogRing, so that
 * the dump tool E1KLOG.EXE finds it (ndis/design.md "Log"). Written at
 * every MiniportInitialize: the image may load elsewhere at the next boot. */
static void publish_log_ring(NDIS_HANDLE cfg)
{
    NDIS_CONFIGURATION_PARAMETER p;
    NDIS_STRING us;
    NDIS_STATUS st;

    us.Buffer = (PWSTR)kw_log_ring;
    us.Length = (USHORT)(2 * wlen(kw_log_ring));
    us.MaximumLength = (USHORT)(us.Length + 2);
    p.ParameterType = NdisParameterHexInteger;
    p.ParameterData.IntegerData = (ULONG)(unsigned long)&e1k_log_ring;
    NdisWriteConfiguration(&st, cfg, &us, &p);
    if (st == NDIS_STATUS_SUCCESS)
        LOGI("log ring at %p (%u bytes) published as LogRing", (void *)&e1k_log_ring,
             (unsigned)LOG_RING_SIZE);
    else
        LOGW("NdisWriteConfiguration of LogRing: %08x; E1KLOG.EXE needs /addr %p",
             (unsigned)st, (void *)&e1k_log_ring);
}

/* The breadcrumbs' boot number (ndis/design.md "Breadcrumbs"): PmBoot of
 * the driver key, plus one, written back; E1KPM.EXE takes the block with
 * the highest number when RAM holds blocks of earlier boots too. */
static void count_boot(NDIS_HANDLE cfg)
{
    NDIS_CONFIGURATION_PARAMETER p;
    NDIS_STRING us;
    NDIS_STATUS st;
    unsigned v = 0;

    WCHAR digits[12];
    unsigned n = 0, d;

    (void)read_param(cfg, kw_pm_boot, "PmBoot", &v);
    v++;
    /* as a string: Windows 98 SE's NdisReadConfiguration reads a REG_DWORD
     * (what an integer parameter is written as) back as 0
     * (docs/windows98-ndis.md "Strings and configuration") */
    for (d = 1000000000u; d; d /= 10)
        if (v >= d || n || d == 1)
            digits[n++] = (WCHAR)('0' + v / d % 10);
    digits[n] = 0;
    us.Buffer = (PWSTR)kw_pm_boot;
    us.Length = (USHORT)(2 * wlen(kw_pm_boot));
    us.MaximumLength = (USHORT)(us.Length + 2);
    p.ParameterType = NdisParameterString;
    p.ParameterData.StringData.Buffer = digits;
    p.ParameterData.StringData.Length = (USHORT)(2 * n);
    p.ParameterData.StringData.MaximumLength = (USHORT)(2 * n + 2);
    NdisWriteConfiguration(&st, cfg, &us, &p);
    crumbs_set_boot(v);
    LOGI("breadcrumbs at %p, boot %u%s, clflush %s", (void *)e1k_cr, v,
         st == NDIS_STATUS_SUCCESS ? "" : " (PmBoot not written)",
         e1k_cr->flush ? "on" : "off");
}

static int addr_unicast(const unsigned char *m)
{
    return !(m[0] & 1) && (m[0] | m[1] | m[2] | m[3] | m[4] | m[5]) != 0;
}

static void read_config(adapter_t *a, NDIS_HANDLE wcc, unsigned char *laa, int *have_laa)
{
    NDIS_HANDLE cfg = NULL;
    NDIS_STATUS st;
    PVOID addr = NULL;
    UINT alen = 0;
    unsigned v, i;

    a->speed_duplex = E1K_SD_AUTO;
    a->moderation = E1K_MOD_DEFAULT;
    *have_laa = 0;
    NdisOpenConfiguration(&st, &cfg, wcc);
    if (st != NDIS_STATUS_SUCCESS) {
        LOGW("NdisOpenConfiguration: %08x; the defaults apply", (unsigned)st);
        return;
    }
    if (read_param(cfg, kw_speed_duplex, "SpeedDuplex", &v)) {
        if (v <= E1K_SD_MAX)
            a->speed_duplex = v;
        else
            LOGW("SpeedDuplex %u out of range; auto", v);
    }
    /* hidden (not in the INF): SpeedDuplex 1-4 forced instead of
     * advertised (ndis/design.md section 8) */
    if (read_param(cfg, kw_force_link, "ForceLink", &v)) {
        a->force_link = v != 0;
        if (a->force_link && !E1K_SD_FORCEABLE(a->speed_duplex))
            LOGW("ForceLink with SpeedDuplex %u: only 1-4 can be forced; autonegotiation",
                 a->speed_duplex);
    }
    if (read_param(cfg, kw_moderation, "InterruptModeration", &v)) {
        if (v <= E1K_MOD_MAX)
            a->moderation = v;
        else
            LOGW("InterruptModeration %u out of range; low latency", v);
    }
    if (read_param(cfg, kw_log_packets, "LogPackets", &v))
        a->log_packets = v != 0;
    if (read_param(cfg, kw_debug_reset, "DebugResetAfter", &v))
        a->debug_reset_after = v;
    if (read_param(cfg, kw_debug_hold_tx, "DebugHoldTx", &v))
        a->debug_hold_tx = v;
    if (read_param(cfg, kw_debug_fail_reset, "DebugFailReset", &v))
        a->debug_fail_reset = v;
    if (read_param(cfg, kw_debug_lose_dpc, "DebugLoseDpc", &v))
        a->debug_lose_dpc = v;
    if (read_param(cfg, kw_debug_mdix, "DebugMdix", &v)) {
        if (v <= E1K_MDIX_MAX)
            a->debug_mdix = v;
        else
            LOGW("DebugMdix %u out of range; the driver's choice", v);
    }
    /* the hidden switches (ndis/design.md section 8) are not for normal
     * use: one W line names those set, so a log shows them at once */
    if (a->log_packets || a->force_link || a->debug_reset_after || a->debug_hold_tx ||
        a->debug_fail_reset || a->debug_lose_dpc || a->debug_mdix)
        LOGW("hidden registry switches set:%s%s%s%s%s%s%s", a->log_packets ? " LogPackets" : "",
             a->force_link ? " ForceLink" : "", a->debug_reset_after ? " DebugResetAfter" : "",
             a->debug_hold_tx ? " DebugHoldTx" : "", a->debug_fail_reset ? " DebugFailReset" : "",
             a->debug_lose_dpc ? " DebugLoseDpc" : "", a->debug_mdix ? " DebugMdix" : "");
    publish_log_ring(cfg);
    count_boot(cfg);

    NdisReadNetworkAddress(&st, &addr, &alen, cfg);
    if (st == NDIS_STATUS_SUCCESS && addr && alen == E1K_ETH_ALEN) {
        const unsigned char *m = addr;
        if (addr_unicast(m)) {
            for (i = 0; i < E1K_ETH_ALEN; i++)
                laa[i] = m[i];
            *have_laa = 1;
        } else {
            LOGW("NetworkAddress %02x:%02x:%02x:%02x:%02x:%02x is not a unicast address; "
                 "ignored", m[0], m[1], m[2], m[3], m[4], m[5]);
        }
    } else if (st == NDIS_STATUS_SUCCESS) {
        LOGW("NetworkAddress of %u bytes ignored", (unsigned)alen);
    }
    NdisCloseConfiguration(cfg);
}

/* ---- resources ------------------------------------------------------------ */

/* Resources as Windows assigned them; BAR0 is the memory range whose
 * start equals PCI configuration register 0x10, BAR1 (the PCH's flash
 * registers, used by the pch2 family) the one whose start equals 0x14.
 * Bus mastering is turned on if the BIOS left it off: QEMU's e1000e
 * receives nothing without it. */
static NDIS_STATUS find_resources(adapter_t *a, NDIS_HANDLE wcc)
{
    union {
        NDIS_RESOURCE_LIST list;
        unsigned char raw[8 + 15 * sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR)];
    } res;
    UINT size = sizeof res;
    NDIS_STATUS st;
    ULONG cfg[6], bar0, bar1, cmd;
    unsigned i;

    if (NdisReadPciSlotInformation(a->handle, 0, 0, cfg, sizeof cfg) != sizeof cfg) {
        LOGE("PCI configuration space not readable");
        return NDIS_STATUS_ADAPTER_NOT_FOUND;
    }
    a->vendor = (unsigned short)(cfg[0] & 0xFFFF);
    a->device = (unsigned short)(cfg[0] >> 16);
    bar0 = cfg[4] & ~0xFul;
    bar1 = (cfg[5] & 1) ? 0 : cfg[5] & ~0xFul; /* a memory BAR, or none */
    LOGI("PCI %04x:%04x command %04x status %04x class %08x BAR0 %08x BAR1 %08x", a->vendor,
         a->device, (unsigned)(cfg[1] & 0xFFFF), (unsigned)(cfg[1] >> 16),
         (unsigned)cfg[2], (unsigned)cfg[4], (unsigned)cfg[5]);
    if ((cfg[1] & 0x6) != 0x6) {
        cmd = (cfg[1] & 0xFFFF) | 0x6; /* memory space, bus master */
        NdisWritePciSlotInformation(a->handle, 0, 4, &cmd, 2);
        NdisReadPciSlotInformation(a->handle, 0, 4, &cmd, 4);
        LOGW("PCI command register had memory or bus master off; now %04x",
             (unsigned)(cmd & 0xFFFF));
    }

    NdisMQueryAdapterResources(&st, wcc, &res.list, &size);
    if (st != NDIS_STATUS_SUCCESS) {
        LOGE("NdisMQueryAdapterResources: %08x (buffer %u bytes)", (unsigned)st,
             (unsigned)size);
        return st;
    }
    for (i = 0; i < res.list.Count && i < 15; i++) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR d = &res.list.PartialDescriptors[i];
        switch (d->Type) {
        case CmResourceTypeMemory:
            LOGD("  memory %08x length %08x", (unsigned)d->u.Memory.Start.LowPart,
                 (unsigned)d->u.Memory.Length);
            if (d->u.Memory.Start.LowPart == bar0 && d->u.Memory.Start.HighPart == 0) {
                a->bar0_pa = d->u.Memory.Start;
                a->bar0_len = d->u.Memory.Length;
                a->have_mem = 1;
            } else if (bar1 && d->u.Memory.Start.LowPart == bar1 &&
                       d->u.Memory.Start.HighPart == 0) {
                a->bar1_pa = d->u.Memory.Start;
                a->bar1_len = d->u.Memory.Length;
                a->have_bar1 = 1;
            }
            break;
        case CmResourceTypePort:
            LOGD("  port %04x length %u", (unsigned)d->u.Port.Start.LowPart,
                 (unsigned)d->u.Port.Length);
            break;
        case CmResourceTypeInterrupt:
            LOGD("  interrupt level %u vector %u flags %04x", (unsigned)d->u.Interrupt.Level,
                 (unsigned)d->u.Interrupt.Vector, (unsigned)d->Flags);
            a->irq_level = d->u.Interrupt.Level;
            a->irq_vector = d->u.Interrupt.Vector;
            a->have_irq = 1;
            break;
        default:
            LOGD("  type %u", (unsigned)d->Type);
            break;
        }
    }
    if (!a->have_mem || a->bar0_len < 0x20000) {
        LOGE("no BAR0 memory range of 128 KiB among the resources");
        return NDIS_STATUS_RESOURCE_CONFLICT;
    }
    if (!a->have_irq) {
        LOGE("no interrupt among the resources");
        return NDIS_STATUS_RESOURCE_CONFLICT;
    }
    return NDIS_STATUS_SUCCESS;
}

/* ---- shared memory (ndis/design.md "Memory") ------------------------------ */

static int shm_alloc(adapter_t *a, unsigned i, ULONG len)
{
    struct shm_block *b = &a->shm[i];

    b->va = NULL;
    NdisMAllocateSharedMemory(a->handle, len, TRUE, &b->va, &b->pa);
    if (!b->va)
        return 0;
    b->len = len;
    if (b->pa.HighPart != 0 || (b->pa.LowPart & 127) != 0 ||
        b->pa.LowPart + len < b->pa.LowPart) {
        LOGE("shared memory block %u at %08x:%08x (%u bytes) is above 4 GiB or not "
             "128-byte aligned", i, (unsigned)b->pa.HighPart, (unsigned)b->pa.LowPart,
             (unsigned)len);
        return 0;
    }
    return 1;
}

static void shm_free_all(adapter_t *a)
{
    unsigned i;

    for (i = 0; i < E1K_SHM_BLOCKS; i++) {
        if (a->shm[i].va && a->shm[i].len)
            NdisMFreeSharedMemory(a->handle, a->shm[i].len, TRUE, a->shm[i].va, a->shm[i].pa);
        a->shm[i].va = NULL;
        a->shm[i].len = 0;
    }
}

static NDIS_STATUS alloc_rings(adapter_t *a)
{
    unsigned i, j, k;
    NDIS_STATUS st;

    /* The first block tells whether this NDIS needs a DMA adapter (map
     * registers) before NdisMAllocateSharedMemory, as NT's does
     * (docs/windows98-ndis.md "DMA memory"). */
    if (!shm_alloc(a, 0, E1K_RX_RING_SIZE * sizeof(struct e1k_rx_desc))) {
        LOGW("NdisMAllocateSharedMemory without map registers failed; allocating them");
        st = NdisMAllocateMapRegisters(a->handle, 0, NDIS_DMA_32BITS, 1, E1K_BUF_SIZE);
        if (st != NDIS_STATUS_SUCCESS) {
            LOGE("NdisMAllocateMapRegisters: %08x", (unsigned)st);
            return NDIS_STATUS_RESOURCES;
        }
        a->map_registers = 1;
        if (!shm_alloc(a, 0, E1K_RX_RING_SIZE * sizeof(struct e1k_rx_desc)))
            goto fail;
    } else {
        LOGD("NdisMAllocateSharedMemory works without map registers");
    }
    if (!shm_alloc(a, 1, E1K_TX_RING_SIZE * sizeof(struct e1k_tx_desc)))
        goto fail;
    a->rxq.desc = a->shm[0].va;
    a->rxq.desc_pa = a->shm[0].pa.LowPart;
    a->txq.desc = a->shm[1].va;
    a->txq.desc_pa = a->shm[1].pa.LowPart;

    for (i = 0; i < E1K_RX_CHUNKS + E1K_TX_CHUNKS; i++) {
        struct shm_block *b = &a->shm[2 + i];
        if (!shm_alloc(a, 2 + i, E1K_CHUNK_SIZE))
            goto fail;
        for (j = 0; j < E1K_BUFS_PER_CHUNK; j++) {
            unsigned char *va = (unsigned char *)b->va + j * E1K_BUF_SIZE;
            u32 pa = b->pa.LowPart + j * E1K_BUF_SIZE;
            if (i < E1K_RX_CHUNKS) {
                k = i * E1K_BUFS_PER_CHUNK + j;
                a->rx_buf[k] = va;
                a->rxq.buf_pa[k] = pa;
            } else {
                k = (i - E1K_RX_CHUNKS) * E1K_BUFS_PER_CHUNK + j;
                a->tx_buf[k] = va;
                a->txq.buf_pa[k] = pa;
            }
        }
    }
    LOGD("shared memory: rx descriptors %08x, tx descriptors %08x, %u buffer chunks of %u bytes",
         (unsigned)a->rxq.desc_pa, (unsigned)a->txq.desc_pa, E1K_RX_CHUNKS + E1K_TX_CHUNKS,
         E1K_CHUNK_SIZE);
    return NDIS_STATUS_SUCCESS;
fail:
    LOGE("NdisMAllocateSharedMemory failed (%u blocks of up to %u bytes)", E1K_SHM_BLOCKS,
         E1K_CHUNK_SIZE);
    return NDIS_STATUS_RESOURCES;
}

/* ---- the controller ------------------------------------------------------- */

/* reset, address filters, link, rings; interrupts stay masked */
static int hw_bring_up(adapter_t *a)
{
    int r;

    a->hw_busy = 1;
    r = e1k_hw_reset(&a->hw);
    if (r == E1K_OK)
        r = e1k_hw_init(&a->hw);
    if (r == E1K_OK) {
        e1k_rx_init(&a->hw, &a->rxq);
        e1k_tx_init(&a->hw, &a->txq);
        e1k_set_filter(&a->hw, e1k_filter_from_ndis(a->packet_filter)); /* RCTL last */
    }
    a->hw_busy = 0;
    return r;
}

/* ---- the lost-DPC timer (ndis/design.md section 4) ----------------------- */

static struct e1k_timer_slot e1k_slots[E1K_TIMER_SLOTS] = { { { { 0 } }, NULL } };

/* NDIS's state when a HandleInterrupt the ISR queued is found not run, once
 * per episode (dpc_pending set to its clearing); docs/windows98-ndis.md has
 * what the fields are */
void e1k_lost_dpc_record(adapter_t *a, unsigned ctx)
{
    const volatile unsigned char *in = (const volatile unsigned char *)&a->interrupt;
    unsigned long long now = e1k_rdtsc();
    unsigned long long age = now - ((unsigned long long)a->dpc_pending_tsc_hi << 32 |
                                    a->dpc_pending_tsc_lo);
    unsigned tpu = delay_tsc_per_us();
    u32 ni;

    if (a->lost_seen)
        return;
    a->lost_seen = 1;
    BC->lost_n++;
    BC->lost_ctx = ctx;
    BC->lost_tsc_lo = (cr_u32)now;
    BC->lost_tsc_hi = (cr_u32)(now >> 32);
    BC->lost_age_us = (age >> 32) || !tpu ? 0xFFFFFFFFu : (cr_u32)((u32)age / tpu);
    BC->lost_isr_calls = BC->isr_calls;
    BC->lost_icr = a->icr_pending;
    BC->nb_flags = e1k_nb_rd32(a, E1K_NB_FLAGS);
    BC->nb_lock = e1k_nb_rd32(a, E1K_NB_LOCK_DW);
    BC->nb_tag = e1k_nb_rd32(a, E1K_NB_LOCK_TAG);
    BC->nb_dpcq = e1k_nb_rd32(a, E1K_NB_DPC_QUEUE);
    BC->nb_tmrq = e1k_nb_rd32(a, E1K_NB_TIMER_QUEUE);
    ni = e1k_nb_rd32(a, E1K_NB_INTERRUPT);
    BC->nb_intr = ni;
    BC->intr_state = (cr_u32)in[E1K_NI_DPC_INSERTED] | (cr_u32)in[E1K_NI_DPC_COUNT] << 8 |
                     (ni == (u32)(unsigned long)&a->interrupt ? 1u << 16 : 0);
    BC->intr_event = *(const volatile u32 *)(in + E1K_NI_DPC_EVENT);
    crumbs_flush_all();
}

/* the timer's period, from the TSC between callbacks */
static void tmr_measure(void)
{
    unsigned long long now = e1k_rdtsc();
    unsigned long long last = (unsigned long long)BC->tmr_tsc_hi << 32 | BC->tmr_tsc_lo;
    unsigned tpu = delay_tsc_per_us();
    cr_u32 us;

    BC->tmr_calls++;
    if (last && tpu) {
        us = ((now - last) >> 32) ? 0xFFFFFFFFu : (cr_u32)((u32)(now - last) / tpu);
        BC->tmr_intervals++;
        if (us < BC->tmr_min_us)
            BC->tmr_min_us = us;
        if (us > BC->tmr_max_us) {
            BC->tmr_max_us = us;
            BC->tmr_max_tsc_lo = (cr_u32)now;
            BC->tmr_max_tsc_hi = (cr_u32)(now >> 32);
        }
        cr_sum_add(&BC->tmr_sum_lo, &BC->tmr_sum_hi, us);
        if (us > 2u * 1000u * E1K_TIMER_MS) {
            BC->tmr_late++;
            if (!BC->depth)
                bc_event(CR_C_TIMER, CR_S_TMR_LATE);
        }
    }
    BC->tmr_tsc_lo = (cr_u32)now;
    BC->tmr_tsc_hi = (cr_u32)(now >> 32);
}

/* Every E1K_TIMER_MS, under the miniport lock like the other handlers
 * (ndisMTimerDpc takes it, or defers the call when it is busy): a
 * HandleInterrupt the ISR queued that has not run for E1K_LOST_DPC_US,
 * with the controller masked, is run here. */
static VOID NTAPI e1k_timer(PVOID s1, PVOID ctx, PVOID s2, PVOID s3)
{
    struct e1k_timer_slot *slot = ctx;
    adapter_t *a = slot->a;
    cr_u32 outer;
    unsigned long long age;

    (void)s1;
    (void)s2;
    (void)s3;
    tmr_measure();
    if (!a || a->stopped) {
        BC->tmr_idle++;
        return;
    }
    outer = bc_enter_quiet(CR_C_TIMER);
    BC->tmr_lock = e1k_nb_rd32(a, E1K_NB_LOCK_DW);
    BC->tmr_tag = e1k_nb_rd32(a, E1K_NB_LOCK_TAG);
    if (a->dpc_pending && !a->irq_enabled && !a->hw_busy) {
        age = e1k_rdtsc() - ((unsigned long long)a->dpc_pending_tsc_hi << 32 |
                             a->dpc_pending_tsc_lo);
        if (age > a->lost_ticks) {
            e1k_lost_dpc_record(a, CR_C_TIMER);
            BC->lost_fast++;
            bc_event(CR_C_TIMER, CR_S_LOST_DPC);
            if (a->lost_logged < 8) {
                a->lost_logged++;
                LOGW("timer: HandleInterrupt lost for %u us, run here (%u); NDIS flags %08x "
                     "lock %08x tag %08x dpcq %08x intr %05x", (unsigned)BC->lost_age_us,
                     (unsigned)BC->lost_fast,
                     (unsigned)BC->nb_flags, (unsigned)BC->nb_lock, (unsigned)BC->nb_tag,
                     (unsigned)BC->nb_dpcq, (unsigned)BC->intr_state);
            }
            e1k_dpc_body(a, CR_C_TIMER);
            crumbs_flush_hot();
        }
    }
    bc_leave_quiet(CR_C_TIMER, outer);
}

/* At the end of a successful MiniportInitialize: a free slot, the timer
 * checked against NDIS's layout (docs/windows98-ndis.md), and started. */
static void timer_start(adapter_t *a)
{
    const volatile unsigned char *t;
    unsigned i, tpu = delay_tsc_per_us();
    u32 ni;

    a->lost_ticks = (unsigned long long)(tpu ? tpu : 4000u) * E1K_LOST_DPC_US;
    for (i = 0; i < E1K_TIMER_SLOTS; i++)
        if (!e1k_slots[i].a)
            break;
    if (i == E1K_TIMER_SLOTS) {
        LOGW("no lost-DPC timer slot free (%u adapters); CheckForHang alone runs lost "
             "HandleInterrupts", E1K_TIMER_SLOTS);
        return;
    }
    a->tslot = &e1k_slots[i];
    NdisMInitializeTimer(&a->tslot->timer, a->handle, e1k_timer, a->tslot);
    t = (const volatile unsigned char *)&a->tslot->timer;
    ni = e1k_nb_rd32(a, E1K_NB_INTERRUPT);
    LOGI("NDIS layout: block +%03x %s our interrupt, interrupt +%03x %s the block, timer "
         "+%03x/+%03x/+%03x %s; flags %08x", E1K_NB_INTERRUPT,
         ni == (u32)(unsigned long)&a->interrupt ? "is" : "is NOT", E1K_NI_MINIPORT,
         *(PVOID volatile *)((volatile unsigned char *)&a->interrupt + E1K_NI_MINIPORT) ==
                 a->handle ? "is" : "is NOT",
         E1K_NT_FUNCTION, E1K_NT_CONTEXT, E1K_NT_MINIPORT,
         *(PVOID volatile *)(t + E1K_NT_FUNCTION) == (PVOID)e1k_timer &&
                 *(PVOID volatile *)(t + E1K_NT_CONTEXT) == (PVOID)a->tslot &&
                 *(PVOID volatile *)(t + E1K_NT_MINIPORT) == a->handle ? "as expected" :
                                                                       "NOT as expected",
         (unsigned)e1k_nb_rd32(a, E1K_NB_FLAGS));
    a->tslot->a = a;
    BC->tmr_tsc_lo = 0;          /* no interval measured across a halt */
    BC->tmr_tsc_hi = 0;
    NdisMSetPeriodicTimer(&a->tslot->timer, E1K_TIMER_MS);
    LOGD("lost-DPC timer every %u ms (slot %u), a HandleInterrupt lost after %u us", E1K_TIMER_MS,
         i, E1K_LOST_DPC_US);
}

/* MiniportHalt: the slot forgets the adapter first, so that any callback
 * from here on does nothing, then the timer is cancelled */
static void timer_stop(adapter_t *a)
{
    BOOLEAN cancelled = FALSE;

    if (!a->tslot)
        return;
    a->tslot->a = NULL;
    NdisMCancelTimer(&a->tslot->timer, &cancelled);
    LOGD("lost-DPC timer cancelled (%s)", cancelled ? "it was set" : "it was not set");
    a->tslot = NULL;
}

static void release_adapter(adapter_t *a)
{
    if (a->hw_running) {
        e1k_irq_off(a);
        a->hw_busy = 1;
        e1k_hw_stop(&a->hw);
        a->hw_running = 0;
    }
    if (a->irq_registered) {
        NdisMDeregisterInterrupt(&a->interrupt);
        a->irq_registered = 0;
    }
    if (a->shutdown_registered) {
        NdisMDeregisterAdapterShutdownHandler(a->handle);
        a->shutdown_registered = 0;
    }
    shm_free_all(a);
    if (a->map_registers) {
        NdisMFreeMapRegisters(a->handle);
        a->map_registers = 0;
    }
    if (a->bar1_mapped) {
        NdisMUnmapIoSpace(a->handle, (PVOID)a->hw.bar1, a->bar1_len);
        a->bar1_mapped = 0;
    }
    if (a->bar0_mapped) {
        NdisMUnmapIoSpace(a->handle, (PVOID)a->hw.bar0, a->bar0_len);
        a->bar0_mapped = 0;
    }
    NdisFreeMemory(a, sizeof *a, 0);
}

/* the shutdown handler: the system is going down, possibly at a raised
 * IRQL; no NDIS calls, only the controller stopped (DMA off, reset) */
static VOID NTAPI e1k_shutdown(PVOID ctx)
{
    adapter_t *a = ctx;
    cr_u32 outer = bc_enter(CR_C_SHUTDOWN);

    e1k_irq_disable(&a->hw);
    a->irq_enabled = 0;
    BC->irq_enabled = 0;
    a->stopped = 2;
    a->hw_busy = 1;
    bc_event(CR_C_SHUTDOWN, CR_S_HW);
    e1k_hw_stop(&a->hw);
    LOGI("shutdown: controller stopped");
    bc_leave(CR_C_SHUTDOWN, outer);
    crumbs_flush_all();
}

static NDIS_STATUS initialize(PUINT medium_index, PNDIS_MEDIUM media, UINT media_count,
                              NDIS_HANDLE handle, NDIS_HANDLE wcc)
{
    adapter_t *a;
    NDIS_STATUS st;
    UINT i;
    NDIS_PHYSICAL_ADDRESS highest = NDIS_PHYSICAL_ADDRESS_CONST(-1, -1);
    unsigned char laa[E1K_ETH_ALEN];
    int have_laa, r;
    unsigned waited;

    LOGI("MiniportInitialize, handle %p", (void *)handle);
    for (i = 0; i < media_count; i++)
        if (media[i] == NdisMedium802_3)
            break;
    if (i == media_count) {
        LOGE("802.3 not among the %u media offered", (unsigned)media_count);
        return NDIS_STATUS_UNSUPPORTED_MEDIA;
    }
    *medium_index = i;

    if (NdisAllocateMemory((PVOID *)&a, sizeof *a, 0, highest) != NDIS_STATUS_SUCCESS) {
        LOGE("NdisAllocateMemory(%u) failed", (unsigned)sizeof *a);
        return NDIS_STATUS_RESOURCES;
    }
    NdisZeroMemory(a, sizeof *a);
    a->handle = handle;
    a->lookahead = E1K_LOOKAHEAD_MAX;
    a->last_speed = 1000;

    read_config(a, wcc, laa, &have_laa);
    st = find_resources(a, wcc);
    if (st != NDIS_STATUS_SUCCESS)
        goto fail;
    if (e1k_hw_attach(&a->hw, a->vendor, a->device) != E1K_OK) {
        st = NDIS_STATUS_ADAPTER_NOT_FOUND;
        goto fail;
    }
    a->hw.os = a;
    a->hw.speed_duplex = a->speed_duplex;
    a->hw.force_link = a->force_link;
    a->hw.mdix = a->debug_mdix;
    a->hw.itr = e1k_itr_for_moderation(a->moderation);

    /* a serialized bus master on PCI, CheckForHang every 2 s (docs/design.md
     * "Latency and interrupts"); before any call that claims a resource */
    NdisMSetAttributesEx(handle, (NDIS_HANDLE)a, 2, NDIS_ATTRIBUTE_BUS_MASTER, NdisInterfacePci);

    /* the function in D0 before its registers are touched, a guard: what
     * the PCI cores of Linux and FreeBSD guarantee, Windows 98 does not
     * promise (ndis/design.md section 2); a failure is logged, and the
     * bring-up below shows what the controller makes of it */
    (void)e1k_pci_power_up(&a->hw);

    st = NdisMMapIoSpace((PVOID *)&a->hw.bar0, handle, a->bar0_pa, a->bar0_len);
    if (st != NDIS_STATUS_SUCCESS) {
        LOGE("NdisMMapIoSpace: %08x", (unsigned)st);
        goto fail;
    }
    a->bar0_mapped = 1;
    /* nobody else in BAR0 before the first register access: Windows 98
     * may move the BARs onto memory that a device it does not know about
     * decodes (docs/windows98-ndis.md "Resources"); writes there would reach that
     * device too */
    if (e1k_pci_bar_check(&a->hw, 0, a->bar0_len) != E1K_OK) {
        NdisWriteErrorLogEntry(handle, NDIS_ERROR_CODE_RESOURCE_CONFLICT, 2,
                               (ULONG)a->bar0_pa.LowPart, (ULONG)a->bar0_len);
        st = NDIS_STATUS_RESOURCE_CONFLICT;
        goto fail;
    }
    LOGI("BAR0 %08x mapped at %p, STATUS %08x CTRL %08x", (unsigned)a->bar0_pa.LowPart,
         (void *)a->hw.bar0, os_rd32(&a->hw, E1K_STATUS), os_rd32(&a->hw, E1K_CTRL));
    /* the pch2 family reads its NVM through the flash registers of BAR1
     * (docs/hw/pch2.md section 6); without them its first reset fails */
    if (a->hw.family == E1K_FAMILY_PCH2) {
        if (!a->have_bar1) {
            LOGE("no BAR1 (flash) memory range among the resources");
        } else {
            st = NdisMMapIoSpace((PVOID *)&a->hw.bar1, handle, a->bar1_pa, a->bar1_len);
            if (st != NDIS_STATUS_SUCCESS) {
                LOGE("NdisMMapIoSpace of BAR1: %08x", (unsigned)st);
                goto fail;
            }
            a->bar1_mapped = 1;
            if (e1k_pci_bar_check(&a->hw, 1, a->bar1_len) != E1K_OK) {
                NdisWriteErrorLogEntry(handle, NDIS_ERROR_CODE_RESOURCE_CONFLICT, 2,
                                       (ULONG)a->bar1_pa.LowPart, (ULONG)a->bar1_len);
                st = NDIS_STATUS_RESOURCE_CONFLICT;
                goto fail;
            }
            LOGI("BAR1 %08x (%u bytes) mapped at %p", (unsigned)a->bar1_pa.LowPart,
                 a->bar1_len, (void *)a->hw.bar1);
        }
    }

    st = alloc_rings(a);
    if (st != NDIS_STATUS_SUCCESS)
        goto fail;

    /* the controller: reset, the permanent address, ours (the registry's
     * NetworkAddress if set), init, rings */
    r = e1k_hw_reset(&a->hw);
    if (r == E1K_OK)
        r = e1k_hw_read_mac_addr(&a->hw);
    if (r != E1K_OK) {
        LOGE("%s: reset or MAC address failed (%d)", e1k_family_name(a->hw.family), r);
        st = NDIS_STATUS_HARD_ERRORS;
        goto fail;
    }
    if (have_laa)
        for (i = 0; i < E1K_ETH_ALEN; i++)
            a->hw.addr[i] = laa[i];
    a->hw_running = 1;
    r = hw_bring_up(a);
    if (r != E1K_OK) {
        LOGE("%s: initialization failed (%d)", e1k_family_name(a->hw.family), r);
        st = NDIS_STATUS_HARD_ERRORS;
        goto fail;
    }

    st = NdisMRegisterInterrupt(&a->interrupt, handle, a->irq_vector, a->irq_level, TRUE, TRUE,
                                NdisInterruptLevelSensitive);
    if (st != NDIS_STATUS_SUCCESS) {
        LOGE("NdisMRegisterInterrupt (vector %u level %u): %08x", a->irq_vector, a->irq_level,
             (unsigned)st);
        NdisWriteErrorLogEntry(handle, NDIS_ERROR_CODE_INTERRUPT_CONNECT, 1, (ULONG)st);
        goto fail;
    }
    a->irq_registered = 1;
    NdisMRegisterAdapterShutdownHandler(handle, a, e1k_shutdown);
    a->shutdown_registered = 1;

    /* wait for the link, then interrupts on; LSC raised by hand so that
     * HandleInterrupt reads the link once more (QEMU raises none after a
     * reset, docs/hw/82574.md section 7) */
    for (waited = 0; waited < LINK_WAIT_MS; waited += LINK_POLL_MS) {
        (void)e1k_link_update(&a->hw);
        if (a->hw.link.up)
            break;
        NdisMSleep(LINK_POLL_MS * 1000);
    }
    a->media_connected = a->hw.link.up;
    if (a->hw.link.up) {
        a->last_speed = a->hw.link.speed;
        LOGD("link up after %u ms of the link wait", waited);
    } else {
        LOGW("no link after %u ms; NDIS is told the medium is disconnected", waited);
        e1k_hw_link_diag(&a->hw, "no link after the link wait");
    }
    e1k_irq_on(a);
    e1k_irq_raise(&a->hw, E1K_ICR_LSC);
    timer_start(a);

    LOGI("%s %s%s up on %s (8086:%04x): %02x:%02x:%02x:%02x:%02x:%02x%s, IRQ %u, ITR %u, "
         "speed/duplex %u%s", E1K_NAME_STR, E1K_VERSION_STR, E1K_BUILD_STR,
         e1k_family_name(a->hw.family), a->device, a->hw.addr[0], a->hw.addr[1], a->hw.addr[2],
         a->hw.addr[3], a->hw.addr[4], a->hw.addr[5], have_laa ? " (NetworkAddress)" : "",
         a->irq_level, (unsigned)a->hw.itr, a->speed_duplex,
         E1K_LINK_FORCED(&a->hw) ? " forced (ForceLink)" : "");
    return NDIS_STATUS_SUCCESS;

fail:
    LOGE("MiniportInitialize fails: %08x", (unsigned)st);
    release_adapter(a);
    return st;
}

NDIS_STATUS NTAPI e1k_initialize(PNDIS_STATUS open_error, PUINT medium_index,
                                 PNDIS_MEDIUM media, UINT media_count, NDIS_HANDLE handle,
                                 NDIS_HANDLE wcc)
{
    cr_u32 outer = bc_enter(CR_C_INIT);
    NDIS_STATUS st;

    (void)open_error;
    st = initialize(medium_index, media, media_count, handle, wcc);
    bc_leave(CR_C_INIT, outer);
    crumbs_flush_all();
    return st;
}

VOID NTAPI e1k_halt(NDIS_HANDLE ctx)
{
    adapter_t *a = ctx;
    u32 pending = e1k_tx_pending(&a->txq);
    cr_u32 outer = bc_enter(CR_C_HALT);

    LOGI("MiniportHalt: %u sends pending; sent %u, received %u, errors %u/%u, resets %u, "
         "interrupts %u (foreign %u)", (unsigned)pending, (unsigned)a->tx_ok,
         (unsigned)a->rx_ok, (unsigned)a->tx_err, (unsigned)a->rx_err, a->resets,
         (unsigned)a->isr_claimed, (unsigned)a->isr_foreign);
    timer_stop(a);
    e1k_log_stats_oids(a);
    bc_event(CR_C_HALT, CR_S_HW);
    release_adapter(a);
    bc_leave(CR_C_HALT, outer);
    crumbs_flush_all();
}

static NDIS_STATUS reset(PBOOLEAN addressing_reset, adapter_t *a)
{
    int r;

    *addressing_reset = FALSE;
    if (a->stopped == 2) {
        LOGW("MiniportReset after the shutdown handler: nothing done");
        return NDIS_STATUS_HARD_ERRORS;
    }
    a->resets++;
    LOGW("MiniportReset (%u): %u sends pending, TDH %u TDT %u, STATUS %08x", a->resets,
         (unsigned)e1k_tx_pending(&a->txq), os_rd32(&a->hw, E1K_TDH0),
         os_rd32(&a->hw, E1K_TDT0), os_rd32(&a->hw, E1K_STATUS));
    e1k_irq_off(a);
    /* sends pended at the reset are NDIS's: it completes them to the
     * protocols itself after MiniportReset; a completion of ours after that
     * crashes NDIS (docs/windows98-ndis.md "Reset") */
    e1k_tx_forget(a);
    a->hang_armed = 0;
    if (a->tx_held) {
        a->tx_held = 0;
        LOGW("DebugHoldTx: the hold ends with the reset");
    }
    bc_event(CR_C_RESET, CR_S_HW);
    if (a->debug_fail_reset) {
        /* as a reset that does not come back leaves it: the controller
         * stopped, its bring-up failed */
        a->debug_fail_reset--;
        LOGW("DebugFailReset: this reset's bring-up fails on purpose (%u more)",
             a->debug_fail_reset);
        a->hw_busy = 1;
        e1k_hw_stop(&a->hw);
        a->hw_busy = 0;
        r = E1K_ERR_TIMEOUT;
    } else {
        r = hw_bring_up(a);
    }
    bc_event(CR_C_RESET, CR_S_HW_DONE);
    if (r != E1K_OK) {
        /* interrupts stay off and sends fail; CheckForHang retries the
         * bring-up every 2 s, and a later reset tries again */
        a->stopped = 1;
        a->reset_retries = 0;
        BC->reset_fail++;
        BC->stopped = 1;
        LOGE("MiniportReset: the controller did not come back (%d); CheckForHang retries",
             r);
        return NDIS_STATUS_HARD_ERRORS;
    }
    a->stopped = 0;
    e1k_irq_on(a);
    e1k_irq_raise(&a->hw, E1K_ICR_LSC);
    return NDIS_STATUS_SUCCESS;
}

NDIS_STATUS NTAPI e1k_reset(PBOOLEAN addressing_reset, NDIS_HANDLE ctx)
{
    cr_u32 outer = bc_enter(CR_C_RESET);
    NDIS_STATUS st;

    BC->resets++;
    crumbs_flush_where();
    st = reset(addressing_reset, ctx);
    bc_leave(CR_C_RESET, outer);
    crumbs_flush_all();
    return st;
}

/* the interrupt flag each context ran with, once (ndis/design.md
 * "Breadcrumbs"): whether NdisMSynchronizeWithInterrupt, the ISR and the
 * DPC run with interrupts off on Windows 98 */
static const char *if_name(cr_u32 seen, unsigned ctx)
{
    unsigned b = (seen >> (2 * ctx)) & 3u;
    return b == 1 ? "off" : b == 2 ? "on" : b == 3 ? "both" : "-";
}

static const char *imr_has(cr_u32 imr, unsigned irq)
{
    if (!(imr & 0x10000u) || irq > 15)
        return "-";
    return (imr >> irq) & 1u ? "yes" : "no";
}

/* breadcrumb anomalies since the last look, as W lines */
static void bc_report(adapter_t *a)
{
    cr_u32 v[4];
    unsigned i;

    if (!a->bc_if_logged && BC->dpc_runs && BC->isr_claimed) {
        cr_u32 f = BC->if_seen;
        a->bc_if_logged = 1;
        LOGI("interrupt flag in ISR %s, NdisMSynchronizeWithInterrupt %s, HandleInterrupt %s, "
             "CheckForHang %s, Send %s", if_name(f, CR_C_ISR), if_name(f, CR_C_SYNC),
             if_name(f, CR_C_DPC), if_name(f, CR_C_CHK), if_name(f, CR_C_SEND));
        LOGI("IRQ %u masked at the PIC in ISR %s, NdisMSynchronizeWithInterrupt %s, "
             "HandleInterrupt %s (IMR %04x %04x %04x)", a->irq_level,
             imr_has(BC->imr_isr, a->irq_level), imr_has(BC->imr_sync, a->irq_level),
             imr_has(BC->imr_dpc, a->irq_level), (unsigned)(BC->imr_isr & 0xFFFFu),
             (unsigned)(BC->imr_sync & 0xFFFFu), (unsigned)(BC->imr_dpc & 0xFFFFu));
    }
    if (!a->bc_tmr_logged && BC->tmr_intervals > 20 && a->tslot) {
        a->bc_tmr_logged = 1;
        LOGI("timer: %u callbacks, interval min %u max %u mean %u us (%u over %u ms); "
             "NDIS lock dword %08x tag %08x in it", (unsigned)BC->tmr_calls,
             (unsigned)BC->tmr_min_us, (unsigned)BC->tmr_max_us,
             (unsigned)cr_mean(BC->tmr_sum_lo, BC->tmr_sum_hi, BC->tmr_intervals),
             (unsigned)BC->tmr_late, 2u * E1K_TIMER_MS, (unsigned)BC->tmr_lock, (unsigned)BC->tmr_tag);
    }
    v[0] = BC->storm_heals;
    v[1] = BC->lost_dpcs + BC->lost_fast;
    v[2] = BC->nest_bad;
    v[3] = BC->storm_checks;
    for (i = 0; i < 4; i++)
        if (v[i] != a->bc_reported[i])
            break;
    if (i == 4)
        return;
    if (v[0] != a->bc_reported[0] || v[3] != a->bc_reported[3])
        LOGW("breadcrumbs: ISR found IMS %08x set while masked %u times (claimed), checked "
             "%u times (masked runs up to %u)", (unsigned)BC->storm_ims, (unsigned)v[0],
             (unsigned)v[3], (unsigned)BC->masked_run_max);
    if (v[1] != a->bc_reported[1] || v[2] != a->bc_reported[2])
        LOGW("breadcrumbs: %u lost HandleInterrupts run (%u by the timer); %u unexpected "
             "nestings (last %04x)", (unsigned)v[1], (unsigned)BC->lost_fast, (unsigned)v[2],
             (unsigned)BC->nest_last);
    for (i = 0; i < 4; i++)
        a->bc_reported[i] = v[i];
}

/* After a failed MiniportReset (stopped 1, never after the shutdown
 * handler's 2): the bring-up once more, at every CheckForHang (2 s) */
static void reset_retry(adapter_t *a)
{
    int r;

    a->reset_retries++;
    BC->reset_retries++;
    if (a->reset_retries <= 10 || (a->reset_retries & 63u) == 0)
        LOGW("CheckForHang: bring-up retry %u after a failed reset", a->reset_retries);
    bc_event(CR_C_CHK, CR_S_RETRY);
    r = hw_bring_up(a);
    bc_event(CR_C_CHK, CR_S_RETRY_DONE);
    if (r != E1K_OK) {
        if (a->reset_retries <= 10)
            LOGW("CheckForHang: bring-up retry %u failed (%d)", a->reset_retries, r);
        return;
    }
    BC->reset_retry_ok++;
    LOGW("CheckForHang: the controller is back after %u retries", a->reset_retries);
    a->stopped = 0;
    a->reset_retries = 0;
    a->hang_armed = 0;
    BC->stopped = 0;
    e1k_irq_on(a);
    e1k_irq_raise(&a->hw, E1K_ICR_LSC);
}

static BOOLEAN check_for_hang(adapter_t *a)
{
    u32 pending;

    a->hang_checks++;
    if (a->stopped == 1)
        reset_retry(a);
    if (a->stopped)
        return FALSE;
    bc_place(CR_C_CHK, CR_S_STATS);
    e1k_stats_update(&a->hw);
    /* a HandleInterrupt the ISR queued that has not run for a whole
     * period, with the controller masked: run it here, so the controller
     * does not stay masked for good (it is logged) */
    if (a->dpc_pending && !a->irq_enabled) {
        if (a->dpc_pending_seen && a->dpc_seen_runs == BC->dpc_runs) {
            e1k_lost_dpc_record(a, CR_C_CHK);
            BC->lost_dpcs++;
            bc_event(CR_C_CHK, CR_S_LOST_DPC);
            e1k_dpc_body(a, CR_C_CHK);
            a->dpc_pending_seen = 0;
        } else {
            a->dpc_pending_seen = 1;
            a->dpc_seen_runs = BC->dpc_runs;
        }
    } else {
        a->dpc_pending_seen = 0;
    }
    bc_report(a);
    /* the link without LSC (QEMU raises none when it drops for
     * autonegotiation), and sends whose TXDW went missing */
    BC->link_updates++;
    bc_place(CR_C_CHK, CR_S_LINK);
    if (e1k_link_update(&a->hw) != E1K_LINK_NO_CHANGE) {
        BC->link_changes++;
        e1k_indicate_link(a, CR_C_CHK);
    }
    /* a link that stays down: MAC and PHY logged 6 s and 60 s into it
     * (a forced speed that never links, a dead port) */
    a->down_checks = a->hw.link.up ? 0 : a->down_checks + 1;
    if (a->down_checks == 3 || a->down_checks == 30)
        e1k_hw_link_diag(&a->hw, "link down in CheckForHang");
    bc_place(CR_C_CHK, CR_S_LINK_DONE);
    e1k_tx_complete(a, CR_C_CHK);
    pending = e1k_tx_pending(&a->txq);
    /* RDT again, even with no descriptor done since the last write: a lost
     * tail write would otherwise stall receive for good */
    e1k_rx_give_back(&a->hw, &a->rxq);
    e1k_bc_snapshot(a, 1);

    if (a->debug_hold_tx && a->hang_checks == a->debug_hold_tx) {
        a->tx_held = 1;
        LOGW("DebugHoldTx %u: sends stay in the ring (TDT not written) until the next reset",
             a->debug_hold_tx);
    }
    if (a->debug_reset_after && a->hang_checks == a->debug_reset_after) {
        LOGW("DebugResetAfter %u: reporting a hang to force a reset", a->debug_reset_after);
        return TRUE;
    }
    /* a tail write read back wrong (the 82579's register arbiter, core/):
     * core stopped that ring; the reset sets it up again */
    if (a->hw.tail_error) {
        LOGW("a ring tail write was lost: reporting a hang to reset");
        return TRUE;
    }
    /* sends pending for one whole period (2 s) with none completed and the
     * link up; tx_done only grows, so an unchanged value means no
     * completion, which a ring index cannot tell after a full turn */
    if (pending && a->hang_armed && a->tx_done == a->hang_done && a->hw.link.up) {
        LOGW("transmit hang: %u sends pending for 2 s, TDH %u TDT %u next_to_clean %u",
             (unsigned)pending, os_rd32(&a->hw, E1K_TDH0), os_rd32(&a->hw, E1K_TDT0),
             (unsigned)a->txq.ring.next_to_clean);
        a->hang_armed = 0;
        return TRUE;
    }
    a->hang_armed = pending != 0;
    a->hang_done = a->tx_done;
    return FALSE;
}

BOOLEAN NTAPI e1k_check_for_hang(NDIS_HANDLE ctx)
{
    cr_u32 outer = bc_enter(CR_C_CHK);
    BOOLEAN hang;

    BC->chk_calls++;
    bc_tsc(&BC->chk_tsc_lo, &BC->chk_tsc_hi);
    hang = check_for_hang(ctx);
    if (hang)
        BC->hangs++;
    bc_leave(CR_C_CHK, outer);
    crumbs_flush_all();
    return hang;
}
