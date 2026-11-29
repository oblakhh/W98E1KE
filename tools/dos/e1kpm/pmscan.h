/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 W98E1KE contributors
 *
 * pmscan.h - what E1KPM.EXE does with a page of physical memory, without
 * DOS: find and check a breadcrumb block (ndis/crumbs.h) in it, and tell
 * whether it holds one of the log ring's text pieces. Header only; built
 * into E1KPM.EXE (16-bit Open Watcom, large model: pointers are far) and
 * into the host test test_pmscan.c.
 *
 * Why pieces: the ring is 64 KiB of the driver's image in linear memory,
 * which Windows 98 maps onto physical pages in any order. The block, kept
 * within one page, holds for each page-sized piece of the text the
 * offset in its page, its first four bytes and two positional sums of
 * its bytes (cr_ma, cr_mb), updated by every log line; a physical page
 * whose bytes give the same sums is that piece.
 */
#ifndef E1K_PMSCAN_H
#define E1K_PMSCAN_H

#include "crumbs.h"

static cr_u32 pm_rd32(const unsigned char *p)
{
    return (cr_u32)p[0] | (cr_u32)p[1] << 8 | (cr_u32)p[2] << 16 | (cr_u32)p[3] << 24;
}

/* Is there a valid block at offset off of the page at physical address
 * pa (page aligned)? 1 yes, 0 no. Checks: the signature, the layout and
 * size, the block's own linear address against off (the page offset is
 * the same in linear and physical addresses), the header's checksum,
 * and the pieces' geometry. */
static int pm_block_ok(const unsigned char *page, unsigned off)
{
    const struct e1k_crumbs *c;
    cr_u32 t = 0, i;

    if (off & 15u || off + sizeof(struct e1k_crumbs) > CR_PAGE)
        return 0;
    if (pm_rd32(page + off) != CR_SIG0 || pm_rd32(page + off + 4) != CR_SIG1 ||
        pm_rd32(page + off + 8) != CR_SIG2)
        return 0;
    c = (const struct e1k_crumbs *)(page + off);
    if (c->layout != CR_LAYOUT || c->size != sizeof(struct e1k_crumbs) ||
        (c->self_va & (CR_PAGE - 1)) != off || c->text_size != CR_TEXT_SIZE ||
        c->npieces == 0 || c->npieces > CR_PIECES || c->hdr_sum != cr_hdr_sum(c))
        return 0;
    for (i = 0; i < c->npieces; i++) {
        const struct cr_piece *q = &c->piece[(unsigned)i];
        if (q->text_off != t || q->len == 0 || q->page_off + q->len > CR_PAGE ||
            (i && q->page_off) || q->page_off != ((c->text_va + t) & (CR_PAGE - 1)))
            return 0;
        t += q->len;
    }
    return t == CR_TEXT_SIZE;
}

/* Of two valid blocks, is a newer than b? The higher boot number first
 * (MiniportInitialize counts PmBoot up), then the longer log, then the
 * later place update. */
static int pm_newer(const struct e1k_crumbs *a, const struct e1k_crumbs *b)
{
    if (a->boot_seq != b->boot_seq)
        return a->boot_seq > b->boot_seq;
    if (a->log_head != b->log_head)
        return a->log_head > b->log_head;
    return a->seq > b->seq;
}

/* does the page hold piece p of block c? */
static int pm_piece_ok(const struct e1k_crumbs *c, unsigned p, const unsigned char *page)
{
    const struct cr_piece *q = &c->piece[p];
    cr_u32 ha = 0, hb = 0, j, end;

    if (pm_rd32(page + (unsigned)q->page_off) != q->sample)
        return 0;
    end = q->page_off + q->len;
    for (j = q->page_off; j < end; j++) {
        cr_u32 b = (cr_u32)page[(unsigned)j] + 1u;
        ha += b * cr_ma(j);
        hb += b * cr_mb(j);
    }
    return ha == q->hash_a && hb == q->hash_b;
}

/* a quick test before pm_piece_ok: could the page hold piece p (its
 * first four bytes)? Pieces never written are all zeros and not sought. */
static int pm_piece_maybe(const struct e1k_crumbs *c, unsigned p, const unsigned char *page)
{
    const struct cr_piece *q = &c->piece[p];
    return q->written && pm_rd32(page + (unsigned)q->page_off) == q->sample;
}

#endif
