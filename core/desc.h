/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * desc.h - the descriptor formats the driver uses, 16 bytes each, in host
 * memory shared with the controller (core/design.md "Rings"; the formats
 * in docs/hw/82574.md section 6): extended receive descriptors and legacy
 * transmit descriptors, the combination Intel's drivers run on the 82574L
 * and the PCH alike. The rest of the driver reaches them only through
 * core/rxtx.c.
 */
#ifndef E1K_DESC_H
#define E1K_DESC_H

#include "types.h"

/* Extended receive descriptor (RFCTL.EXTEN 1, RCTL.DTYP 00; docs/hw/82574.md
 * section 6), the format Intel's drivers use on both families. Read format:
 * the buffer's address, then staterr which must be 0 when the descriptor is
 * handed over. The write-back overwrites all 16 bytes: dword 0 and 1 RSS
 * and checksum information (unused), staterr, then the length and the VLAN
 * tag; the address must be written again for every reuse. */
struct e1k_rx_desc {
    u32 addr_lo;      /* read: the buffer's physical address; write-back: MRQ */
    u32 addr_hi;      /* read: 0; write-back: RSS hash or IP id and checksum */
    u32 staterr;      /* extended status (15:0) and errors (31:20) */
    u32 length_vlan;  /* write-back: length (15:0, CRC stripped), VLAN tag (31:16) */
};

#define E1K_RXD_STAT_DD      0x00000001u /* descriptor done */
#define E1K_RXD_STAT_EOP     0x00000002u /* end of packet */
#define E1K_RXD_ERR_CE       0x01000000u /* CRC or alignment error */
#define E1K_RXD_ERR_SE       0x02000000u /* symbol error */
#define E1K_RXD_ERR_SEQ      0x04000000u /* sequence error */
#define E1K_RXD_ERR_CXE      0x10000000u /* carrier extension error */
#define E1K_RXD_ERR_RXE      0x80000000u /* receive data error */
#define E1K_RXD_ERR_FRAME    (E1K_RXD_ERR_CE | E1K_RXD_ERR_SE | E1K_RXD_ERR_SEQ | \
                              E1K_RXD_ERR_CXE | E1K_RXD_ERR_RXE)

/* legacy transmit descriptor (DEXT 0) */
struct e1k_tx_desc {
    u32 addr_lo;
    u32 addr_hi;
    u16 length;
    u8 cso;
    u8 cmd;
    u8 status;
    u8 css;
    u16 special;
};

#define E1K_TXD_CMD_EOP      0x01u /* end of packet */
#define E1K_TXD_CMD_IFCS     0x02u /* insert the FCS */
#define E1K_TXD_CMD_RS       0x08u /* report status: write back DD */
#define E1K_TXD_STAT_DD      0x01u
#define E1K_TXD_STAT_EC      0x02u /* excess collisions */
#define E1K_TXD_STAT_LC      0x04u /* late collision */

_Static_assert(sizeof(struct e1k_rx_desc) == 16, "extended rx descriptor is 16 bytes");
_Static_assert(sizeof(struct e1k_tx_desc) == 16, "legacy tx descriptor is 16 bytes");

#endif
