/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * oid.c - MiniportQueryInformation and MiniportSetInformation: the
 * general and 802.3 OIDs of a serialized NDIS 5.0 Ethernet miniport
 * (ndis/design.md "OIDs"). Every request completes synchronously.
 */
#include "adapter.h"
#include "bc.h"
#include "log.h"
#include "version.h"

static const NDIS_OID supported_oids[] = {
    OID_GEN_SUPPORTED_LIST,
    OID_GEN_HARDWARE_STATUS,
    OID_GEN_MEDIA_SUPPORTED,
    OID_GEN_MEDIA_IN_USE,
    OID_GEN_MAXIMUM_LOOKAHEAD,
    OID_GEN_MAXIMUM_FRAME_SIZE,
    OID_GEN_LINK_SPEED,
    OID_GEN_TRANSMIT_BUFFER_SPACE,
    OID_GEN_RECEIVE_BUFFER_SPACE,
    OID_GEN_TRANSMIT_BLOCK_SIZE,
    OID_GEN_RECEIVE_BLOCK_SIZE,
    OID_GEN_VENDOR_ID,
    OID_GEN_VENDOR_DESCRIPTION,
    OID_GEN_VENDOR_DRIVER_VERSION,
    OID_GEN_CURRENT_PACKET_FILTER,
    OID_GEN_CURRENT_LOOKAHEAD,
    OID_GEN_DRIVER_VERSION,
    OID_GEN_MAXIMUM_TOTAL_SIZE,
    OID_GEN_PROTOCOL_OPTIONS,
    OID_GEN_MAC_OPTIONS,
    OID_GEN_MEDIA_CONNECT_STATUS,
    OID_GEN_MAXIMUM_SEND_PACKETS,
    OID_GEN_XMIT_OK,
    OID_GEN_RCV_OK,
    OID_GEN_XMIT_ERROR,
    OID_GEN_RCV_ERROR,
    OID_GEN_RCV_NO_BUFFER,
    OID_802_3_PERMANENT_ADDRESS,
    OID_802_3_CURRENT_ADDRESS,
    OID_802_3_MULTICAST_LIST,
    OID_802_3_MAXIMUM_LIST_SIZE,
    OID_802_3_RCV_ERROR_ALIGNMENT,
    OID_802_3_XMIT_ONE_COLLISION,
    OID_802_3_XMIT_MORE_COLLISIONS,
};

static const char vendor_desc[] = E1K_NAME_STR " Intel PRO/1000 (82574L, 82579) NDIS 5.0 driver";

#define FILTERS_SUPPORTED (NDIS_PACKET_TYPE_DIRECTED | NDIS_PACKET_TYPE_MULTICAST |   \
                           NDIS_PACKET_TYPE_ALL_MULTICAST | NDIS_PACKET_TYPE_BROADCAST | \
                           NDIS_PACKET_TYPE_PROMISCUOUS | NDIS_PACKET_TYPE_ALL_LOCAL)

/* ALL_LOCAL needs nothing of the hardware: NDIS loops back sends itself
 * (no NDIS_MAC_OPTION_NO_LOOPBACK) */
u32 e1k_filter_from_ndis(u32 f)
{
    u32 r = 0;

    if (f & NDIS_PACKET_TYPE_DIRECTED)
        r |= E1K_FILTER_DIRECTED;
    if (f & NDIS_PACKET_TYPE_MULTICAST)
        r |= E1K_FILTER_MULTICAST;
    if (f & NDIS_PACKET_TYPE_ALL_MULTICAST)
        r |= E1K_FILTER_ALL_MULTI;
    if (f & NDIS_PACKET_TYPE_BROADCAST)
        r |= E1K_FILTER_BROADCAST;
    if (f & NDIS_PACKET_TYPE_PROMISCUOUS)
        r |= E1K_FILTER_PROMISC;
    return r;
}

static u64 counter(adapter_t *a, NDIS_OID oid)
{
    const struct e1k_stats *s = &a->hw.stats;

    switch (oid) {
    case OID_GEN_XMIT_OK: return a->tx_ok;
    case OID_GEN_RCV_OK: return a->rx_ok;
    case OID_GEN_XMIT_ERROR: return a->tx_err + s->ecol + s->latecol;
    case OID_GEN_RCV_ERROR: return a->rx_err + s->crcerrs + s->algnerrc + s->rxerrc + s->ruc +
                                   s->roc;
    case OID_GEN_RCV_NO_BUFFER: return a->rx_dropped + s->mpc;
    case OID_802_3_RCV_ERROR_ALIGNMENT: return s->algnerrc;
    case OID_802_3_XMIT_ONE_COLLISION: return s->scc;
    case OID_802_3_XMIT_MORE_COLLISIONS: return s->mcc;
    default: return 0;
    }
}

static NDIS_STATUS query(NDIS_HANDLE ctx, NDIS_OID oid, PVOID buf, ULONG len, PULONG written,
                         PULONG needed)
{
    adapter_t *a = ctx;
    ULONG ul = 0;
    USHORT us = 0;
    u64 ull = 0;
    const void *src = &ul;
    ULONG size = sizeof ul;

    *written = 0;
    *needed = 0;
    switch (oid) {
    case OID_GEN_SUPPORTED_LIST:
        src = supported_oids;
        size = sizeof supported_oids;
        break;
    case OID_GEN_HARDWARE_STATUS:
        ul = NdisHardwareStatusReady;
        break;
    case OID_GEN_MEDIA_SUPPORTED:
    case OID_GEN_MEDIA_IN_USE:
        ul = NdisMedium802_3;
        break;
    case OID_GEN_MAXIMUM_LOOKAHEAD:
    case OID_GEN_MAXIMUM_FRAME_SIZE:
        ul = E1K_LOOKAHEAD_MAX;
        break;
    case OID_GEN_CURRENT_LOOKAHEAD:
        ul = a->lookahead;
        break;
    case OID_GEN_MAXIMUM_TOTAL_SIZE:
    case OID_GEN_TRANSMIT_BLOCK_SIZE:
    case OID_GEN_RECEIVE_BLOCK_SIZE:
        ul = E1K_MAX_FRAME;
        break;
    case OID_GEN_LINK_SPEED:
        /* 100 bit/s units; the last speed seen while the link is down, as
         * some protocols divide by it */
        ul = (a->hw.link.up ? a->hw.link.speed : a->last_speed) * 10000u;
        break;
    case OID_GEN_TRANSMIT_BUFFER_SPACE:
        ul = E1K_TX_RING_SIZE * E1K_BUF_SIZE;
        break;
    case OID_GEN_RECEIVE_BUFFER_SPACE:
        ul = E1K_RX_RING_SIZE * E1K_BUF_SIZE;
        break;
    case OID_GEN_VENDOR_ID:
        ul = (ULONG)a->hw.perm_addr[0] | ((ULONG)a->hw.perm_addr[1] << 8) |
             ((ULONG)a->hw.perm_addr[2] << 16);
        break;
    case OID_GEN_VENDOR_DESCRIPTION:
        src = vendor_desc;
        size = sizeof vendor_desc;
        break;
    case OID_GEN_VENDOR_DRIVER_VERSION:
        ul = ((ULONG)E1K_VERSION_MAJOR << 16) | ((ULONG)E1K_VERSION_MINOR << 8) |
             E1K_VERSION_PATCH;
        break;
    case OID_GEN_DRIVER_VERSION:
        us = 0x0500;
        src = &us;
        size = sizeof us;
        break;
    case OID_GEN_CURRENT_PACKET_FILTER:
        ul = a->packet_filter;
        break;
    case OID_GEN_MAC_OPTIONS:
        ul = NDIS_MAC_OPTION_COPY_LOOKAHEAD_DATA | NDIS_MAC_OPTION_TRANSFERS_NOT_PEND |
             NDIS_MAC_OPTION_RECEIVE_SERIALIZED;
        break;
    case OID_GEN_MEDIA_CONNECT_STATUS:
        ul = a->media_connected ? NdisMediaStateConnected : NdisMediaStateDisconnected;
        break;
    case OID_GEN_MAXIMUM_SEND_PACKETS:
        ul = 1;
        break;
    case OID_GEN_XMIT_OK:
    case OID_GEN_RCV_OK:
    case OID_GEN_XMIT_ERROR:
    case OID_GEN_RCV_ERROR:
    case OID_GEN_RCV_NO_BUFFER:
    case OID_802_3_RCV_ERROR_ALIGNMENT:
    case OID_802_3_XMIT_ONE_COLLISION:
    case OID_802_3_XMIT_MORE_COLLISIONS:
        /* 64 bits when there is room, else the low 32 */
        e1k_stats_update(&a->hw);
        ull = counter(a, oid);
        if (len >= sizeof ull) {
            src = &ull;
            size = sizeof ull;
        } else {
            ul = (ULONG)ull;
        }
        break;
    case OID_802_3_PERMANENT_ADDRESS:
        src = a->hw.perm_addr;
        size = E1K_ETH_ALEN;
        break;
    case OID_802_3_CURRENT_ADDRESS:
        src = a->hw.addr;
        size = E1K_ETH_ALEN;
        break;
    case OID_802_3_MULTICAST_LIST:
        src = a->hw.mc_list;
        size = a->hw.mc_count * E1K_ETH_ALEN;
        break;
    case OID_802_3_MAXIMUM_LIST_SIZE:
        ul = E1K_MC_LIST_MAX;
        break;
    default:
        /* OID_PNP_CAPABILITIES among them: no power management */
        LOGD("query %08x: not supported", (unsigned)oid);
        return NDIS_STATUS_NOT_SUPPORTED;
    }
    if (size > len) {
        *needed = size;
        LOGD("query %08x: buffer of %u bytes, %u needed", (unsigned)oid, (unsigned)len,
             (unsigned)size);
        return NDIS_STATUS_INVALID_LENGTH;
    }
    NdisMoveMemory(buf, src, size);
    *written = size;
    return NDIS_STATUS_SUCCESS;
}

/* The statistics OIDs as a protocol would get them, through e1k_query
 * with an 8-byte and a 4-byte buffer, logged with the MAC's good-packet
 * counters beside (MiniportHalt; ndis/design.md "OIDs"): Windows 98 has
 * no user-mode path to a miniport's OIDs, so this line is how a test sees
 * them. Low 32 bits in the line; a failed query, or a 4-byte answer
 * below the 8-byte one's low half, makes it an E line. */
void e1k_log_stats_oids(adapter_t *a)
{
    static const NDIS_OID oids[] = {
        OID_GEN_XMIT_OK, OID_GEN_RCV_OK, OID_GEN_XMIT_ERROR, OID_GEN_RCV_ERROR,
        OID_GEN_RCV_NO_BUFFER, OID_802_3_RCV_ERROR_ALIGNMENT, OID_802_3_XMIT_ONE_COLLISION,
        OID_802_3_XMIT_MORE_COLLISIONS,
    };
    u32 v[sizeof oids / sizeof oids[0]];
    unsigned i, bad = 0;

    for (i = 0; i < sizeof oids / sizeof oids[0]; i++) {
        u64 q8 = 0;
        ULONG q4 = 0, w8 = 0, w4 = 0, n = 0;

        if (query(a, oids[i], &q8, sizeof q8, &w8, &n) != NDIS_STATUS_SUCCESS ||
            query(a, oids[i], &q4, sizeof q4, &w4, &n) != NDIS_STATUS_SUCCESS ||
            w8 != sizeof q8 || w4 != sizeof q4 || (u32)q4 < (u32)q8)  /* counters only grow */
            bad++;
        v[i] = (u32)q8;
    }
    log_line(bad ? 'E' : 'I',
             "statistics OIDs: xmit ok %u error %u, rcv ok %u error %u no buffer %u, "
             "alignment %u, collisions %u/%u; MAC GPTC %u GPRC %u%s",
             (unsigned)v[0], (unsigned)v[2], (unsigned)v[1], (unsigned)v[3], (unsigned)v[4],
             (unsigned)v[5], (unsigned)v[6], (unsigned)v[7], (unsigned)a->hw.stats.gptc,
             (unsigned)a->hw.stats.gprc, bad ? " (query bad)" : "");
}

static NDIS_STATUS set(NDIS_HANDLE ctx, NDIS_OID oid, PVOID buf, ULONG len, PULONG read,
                       PULONG needed)
{
    adapter_t *a = ctx;
    ULONG v;

    *read = 0;
    *needed = 0;
    switch (oid) {
    case OID_GEN_CURRENT_PACKET_FILTER:
        if (len != sizeof v) {
            *needed = sizeof v;
            return NDIS_STATUS_INVALID_LENGTH;
        }
        NdisMoveMemory(&v, buf, sizeof v);
        if (v & ~FILTERS_SUPPORTED) {
            LOGW("packet filter %08x: unsupported bits", (unsigned)v);
            return NDIS_STATUS_NOT_SUPPORTED;
        }
        a->packet_filter = v;
        /* RCTL.EN on a controller stopped by a global reset would receive
         * into address 0 */
        if (!a->stopped)
            e1k_set_filter(&a->hw, e1k_filter_from_ndis(v));
        LOGI("packet filter %08x: RCTL %08x", (unsigned)v, (unsigned)a->hw.rctl);
        break;
    case OID_GEN_CURRENT_LOOKAHEAD:
        if (len != sizeof v) {
            *needed = sizeof v;
            return NDIS_STATUS_INVALID_LENGTH;
        }
        NdisMoveMemory(&v, buf, sizeof v);
        /* frames are indicated whole whatever is asked for */
        a->lookahead = v < E1K_LOOKAHEAD_MAX ? v : E1K_LOOKAHEAD_MAX;
        break;
    case OID_GEN_PROTOCOL_OPTIONS:
        if (len != sizeof v) {
            *needed = sizeof v;
            return NDIS_STATUS_INVALID_LENGTH;
        }
        break;
    case OID_802_3_MULTICAST_LIST:
        if (len % E1K_ETH_ALEN) {
            *needed = (len / E1K_ETH_ALEN + 1) * E1K_ETH_ALEN;
            return NDIS_STATUS_INVALID_LENGTH;
        }
        if (len / E1K_ETH_ALEN > E1K_MC_LIST_MAX) {
            LOGW("multicast list of %u addresses: more than %u", (unsigned)(len / E1K_ETH_ALEN),
                 E1K_MC_LIST_MAX);
            return NDIS_STATUS_MULTICAST_FULL;
        }
        (void)e1k_set_mc_list(&a->hw, buf, len / E1K_ETH_ALEN);
        LOGI("multicast list: %u addresses", (unsigned)(len / E1K_ETH_ALEN));
        break;
    default:
        LOGD("set %08x: not supported", (unsigned)oid);
        return NDIS_STATUS_NOT_SUPPORTED;
    }
    *read = len;
    return NDIS_STATUS_SUCCESS;
}

/* the entry points, with their places in the breadcrumbs (bc.h) */
NDIS_STATUS NTAPI e1k_query(NDIS_HANDLE ctx, NDIS_OID oid, PVOID buf, ULONG len,
                            PULONG written, PULONG needed)
{
    cr_u32 outer = bc_enter(CR_C_QUERY);
    NDIS_STATUS st = query(ctx, oid, buf, len, written, needed);

    bc_leave(CR_C_QUERY, outer);
    return st;
}

NDIS_STATUS NTAPI e1k_set(NDIS_HANDLE ctx, NDIS_OID oid, PVOID buf, ULONG len, PULONG read,
                          PULONG needed)
{
    cr_u32 outer = bc_enter(CR_C_SET);
    NDIS_STATUS st = set(ctx, oid, buf, len, read, needed);

    bc_leave(CR_C_SET, outer);
    return st;
}
