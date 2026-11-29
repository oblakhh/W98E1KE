/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 W98E1KE contributors
 *
 * test_pmscan.c - host test of the breadcrumbs' text fingerprints
 * (ndis/crumbs.h, as ndis/log.c keeps them) against E1KPM.EXE's search
 * (pmscan.h): a ring written like the driver's, wrapped several times, its
 * pages and its block scattered over a fake physical memory with noise,
 * a block of an earlier boot and a copy of one page; the newest block
 * must be found, every piece of the text in its page, the text put back
 * together byte for byte, and a changed byte must make a page not match.
 * Then the block is decoded (crumbdec.h) to see that every line comes out,
 * and the timer's 64-bit interval sum and its mean are checked.
 * Run by `make test` (mk/tools.mk, pmscan-test).
 */
#include <stdlib.h>
#include <string.h>
#include "check.h"
#include "crumbs.h"
#include "pmscan.h"

static unsigned decoded;
static void cd_out(const char *line)
{
    CHECK(strncmp(line, "crumbs: ", 8) == 0);
    if (getenv("E1K_TEST_VERBOSE"))
        printf("%s\n", line);
    decoded++;
}
#include "crumbdec.h"

#define NPAGES 4096u                     /* 16 MiB of "physical memory" */
static unsigned char phys[NPAGES][CR_PAGE];
static unsigned char text[CR_TEXT_SIZE];
static struct e1k_crumbs blk;
static unsigned seed = 12345;

static unsigned rnd(void)
{
    seed = seed * 1103515245u + 12345u;
    return seed >> 8;
}

/* the driver's crumbs_init and crumbs_seal (ndis/log.c), on host memory */
static void block_init(struct e1k_crumbs *c, cr_u32 ring_va, cr_u32 self_va, cr_u32 boot)
{
    memset(c, 0, sizeof *c);
    memset(text, 0, sizeof text);
    c->layout = CR_LAYOUT;
    c->size = sizeof *c;
    c->self_va = self_va;
    c->ring_va = ring_va;
    c->text_va = ring_va + 16;
    c->text_size = CR_TEXT_SIZE;
    c->tsc_per_us = 3201;
    c->boot_seq = boot;
    cr_pieces_init(c, c->text_va, text);
    c->sig[0] = CR_SIG0;
    c->sig[1] = CR_SIG1;
    c->sig[2] = CR_SIG2;
    c->sig[3] = 0x1234ABCDu;
    c->hdr_sum = cr_hdr_sum(c);
}

/* log_vline's stores */
static void log_bytes(struct e1k_crumbs *c, const char *s, unsigned n)
{
    unsigned i, t;

    for (i = 0; i < n; i++) {
        t = (unsigned)((c->log_head + i) % CR_TEXT_SIZE);
        cr_text_store(c, t, text[t], (unsigned char)s[i]);
        text[t] = (unsigned char)s[i];
    }
    c->log_head += n;
    c->log_lines++;
}

static void log_some(struct e1k_crumbs *c, unsigned lines, unsigned tag)
{
    char line[160];
    unsigned i;

    for (i = 0; i < lines; i++) {
        int n = snprintf(line, sizeof line, "e1k [D] boot %u line %u: %.*s\n", tag, i,
                         (int)(rnd() % 100), "the quick brown fox jumps over the lazy dog "
                         "0123456789 abcdefghijklmnopqrstuvwxyz ABCDEFGHIJKLMNOPQRSTUVWXYZ");
        log_bytes(c, line, (unsigned)n);
    }
}

/* the linear pages of the ring's text and of the block onto physical ones */
static unsigned map[64];
static int used[NPAGES];

static unsigned free_page(void)
{
    unsigned p;
    do
        p = 1 + rnd() % (NPAGES - 1);
    while (used[p] || (p >= 2000 && p < 2100));
    used[p] = 1;
    return p;
}

static void place(const struct e1k_crumbs *c, int contiguous, unsigned *blk_page)
{
    cr_u32 va0 = c->text_va & ~(CR_PAGE - 1), va, t;
    unsigned k, n = (unsigned)(((c->self_va & ~(CR_PAGE - 1)) - va0) / CR_PAGE) + 1, base;

    base = contiguous ? 2000 + rnd() % 50 : 0;
    for (k = 0; k < n; k++) {
        map[k] = contiguous ? base + k : free_page();
        used[map[k]] = 1;
    }
    for (t = 0; t < CR_TEXT_SIZE; t++) {
        va = c->text_va + t;
        phys[map[(va - va0) / CR_PAGE]][va & (CR_PAGE - 1)] = text[t];
    }
    va = c->self_va;
    *blk_page = map[(va - va0) / CR_PAGE];
    memcpy(&phys[*blk_page][va & (CR_PAGE - 1)], c, sizeof *c);
}

/* E1KPM's two passes over phys[] */
static int find(struct e1k_crumbs *best, unsigned *best_page, unsigned hit[CR_PIECES],
                int nhits[CR_PIECES])
{
    unsigned pg, off, p;
    int found = 0;

    for (pg = 0; pg < NPAGES; pg++)
        for (off = 0; off + sizeof(struct e1k_crumbs) <= CR_PAGE; off += 16)
            if (pm_block_ok(phys[pg], off)) {
                const struct e1k_crumbs *c = (const struct e1k_crumbs *)&phys[pg][off];
                if (!found++ || pm_newer(c, best)) {
                    memcpy(best, c, sizeof *best);
                    *best_page = pg;
                }
            }
    memset(nhits, 0, CR_PIECES * sizeof nhits[0]);
    if (!found)
        return 0;
    for (pg = 0; pg < NPAGES; pg++)
        for (p = 0; p < best->npieces; p++)
            if (pm_piece_maybe(best, p, phys[pg]) && pm_piece_ok(best, p, phys[pg]))
                if (!nhits[p]++)
                    hit[p] = pg;
    return found;
}

static void run(int contiguous, cr_u32 ring_va)
{
    struct e1k_crumbs old, best;
    unsigned old_page, blk_page, best_page = 0, hit[CR_PIECES], p, pg, t, mismatches = 0;
    int nhits[CR_PIECES];
    cr_u32 self_va = (ring_va + 16 + CR_TEXT_SIZE + 15) & ~15u;
    static unsigned char want[CR_TEXT_SIZE];

    memset(used, 0, sizeof used);
    for (pg = 0; pg < NPAGES; pg++)
        for (t = 0; t < CR_PAGE; t++)
            phys[pg][t] = (pg % 3) ? (unsigned char)rnd() : 0;
    if ((self_va & 0xFFFu) + sizeof blk > 0x1000u)
        self_va = (self_va + 0xFFFu) & ~0xFFFu;

    /* an earlier boot: another text, its own pages */
    block_init(&old, ring_va, self_va, 6);
    log_some(&old, 900, 6);
    place(&old, 0, &old_page);

    /* this boot: wrapped about three times */
    block_init(&blk, ring_va, self_va, 7);
    log_some(&blk, 2500, 7);
    place(&blk, contiguous, &blk_page);
    memcpy(want, text, sizeof want);
    /* a copy of one page elsewhere (a protocol's buffer, a cache) */
    memcpy(phys[free_page()], phys[map[3]], CR_PAGE);

    CHECK(find(&best, &best_page, hit, nhits) >= 1);
    CHECK_EQ(best.boot_seq, 7);
    CHECK_EQ(best_page, blk_page);
    CHECK_EQ(best.npieces, (ring_va + 16) & 0xFFFu ? 17 : 16);
    for (p = 0; p < best.npieces; p++) {
        CHECK(best.piece[p].written);
        CHECK(nhits[p] >= 1);
        /* the page it was placed in (the first hit may be the copy) */
        CHECK(pm_piece_ok(&best, p, phys[map[(best.text_va + best.piece[p].text_off -
                                              (best.text_va & ~0xFFFu)) / CR_PAGE]]));
    }
    CHECK_EQ(nhits[3], 2);
    /* the text back together */
    for (t = 0; t < CR_TEXT_SIZE; t++) {
        for (p = 0; p < best.npieces; p++)
            if (t >= best.piece[p].text_off && t < best.piece[p].text_off + best.piece[p].len)
                break;
        if (phys[hit[p]][best.piece[p].page_off + t - best.piece[p].text_off] != want[t])
            mismatches++;
    }
    CHECK_EQ(mismatches, 0);
    /* one changed byte: that page is no longer the piece */
    p = 5;
    phys[hit[p]][100] ^= 0x20;
    CHECK(!pm_piece_ok(&best, p, phys[hit[p]]));
    phys[hit[p]][100] ^= 0x20;
    CHECK(pm_piece_ok(&best, p, phys[hit[p]]));
    /* a changed header field: not a block */
    phys[blk_page][(self_va & 0xFFFu) + 4 * 14] ^= 1;
    CHECK(!pm_block_ok(phys[blk_page], self_va & 0xFFFu));
    phys[blk_page][(self_va & 0xFFFu) + 4 * 14] ^= 1;
    CHECK(pm_block_ok(phys[blk_page], self_va & 0xFFFu));

    decoded = 0;
    best.main_tsc_lo = 5000;
    best.where_main = CR_PLACE(CR_C_DPC, CR_S_IND);
    best.icr_n = 20;
    best.where_n = 3;
    cd_dump(&best);
    CHECK(decoded > 20);
}

/* the timer's 64-bit interval sum (crumbs.h cr_sum_add, cr_mean) against
 * the host's 64-bit arithmetic: past 2^32 us (71.6 minutes) the mean
 * must stay right */
static void timer_mean(void)
{
    struct e1k_crumbs c;
    unsigned long long sum = 0;
    cr_u32 n, us;

    memset(&c, 0, sizeof c);
    for (n = 0; n < 200000u; n++) {    /* 200,000 intervals of 49,000 to 51,047 us: 2.8 hours */
        us = 49000u + (rnd() & 2047u);
        if (n == 1000u)
            us = 1340000u;             /* one long one */
        cr_sum_add(&c.tmr_sum_lo, &c.tmr_sum_hi, us);
        sum += us;
    }
    CHECK(c.tmr_sum_hi > 0);
    CHECK_EQ((unsigned long long)c.tmr_sum_hi << 32 | c.tmr_sum_lo, sum);
    CHECK_EQ(cr_mean(c.tmr_sum_lo, c.tmr_sum_hi, n), (cr_u32)(sum / n));
    CHECK_EQ(cr_mean(0xFFFFFFFFu, 0, 1), 0xFFFFFFFFu);
    CHECK_EQ(cr_mean(0, 1, 2), 0x80000000u);
    CHECK_EQ(cr_mean(0xFFFFFFFFu, 0x7FFFFFFFu, 0x80000000u), 0xFFFFFFFFu);
    CHECK_EQ(cr_mean(5, 7, 7), 0xFFFFFFFFu);   /* the quotient needs 33 bits */
    CHECK_EQ(cr_mean(5, 0, 0), 0);
    CHECK_EQ(cr_mean(123456789u, 3u, 1000003u), (cr_u32)((3ull << 32 | 123456789u) / 1000003u));
}

int main(void)
{
    timer_mean();
    run(0, 0xC35BD3C0u);      /* a ring address seen on a PC, pages scattered */
    run(1, 0xC35BD3C0u);      /* pages in order */
    run(0, 0xC29CAFF0u);      /* the text starts on a page boundary: 16 pieces */
    return check_done("test_pmscan");
}
