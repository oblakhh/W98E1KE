/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 W98E1KE contributors
 *
 * e1kpm.c - E1KPM.EXE, the post-mortem of W98E1KE.SYS after a hang
 * (tools/README.md, docs/testing.md "After a hang"). 16-bit real-mode
 * DOS (Open Watcom, wcl -bt=dos -ml -3), run from Windows 98's "Command
 * prompt only" after the reset button: RAM keeps what the hung Windows
 * left in it, and this program looks for the driver's breadcrumbs and its
 * log ring there.
 *
 *   E1KPM [/o FILE] [/max MB]
 *
 *   /o FILE   the report (default C:\E1KPM.TXT)
 *   /max MB   scan physical memory only below MB megabytes
 *
 * How: the usable RAM above 1 MiB and below 4 GiB (INT 15h E820h, or
 * E801h) is copied 32 KiB at a time into conventional memory with INT 15h
 * AH=87h (the BIOS's block move, which works beside HIMEM.SYS); every
 * 16-byte position is tested for a breadcrumb block (ndis/crumbs.h,
 * pmscan.h). The newest valid block names the ring's text pieces; a second
 * pass (or, first, the guess that the text lies physically just before
 * the block) finds the pages holding them. The report: what was found,
 * the ring's text in order (as E1KLOG.EXE writes it), the block decoded,
 * and the PCI functions with their interrupt lines.
 *
 * Read-only: it writes nothing but the report (and PCI configuration
 * address register 0xCF8, to read configuration space).
 * Exit code: 0 a block found, 1 none, 2 usage, 3 the report not written.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dos.h>
#include <conio.h>
#include <malloc.h>
#include "crumbs.h"
#include "pmscan.h"

const char ow_notice[] =
    "This program contains code of the Open Watcom C run-time library. Its "
    "Source Code is available under the Sybase Open Watcom Public License 1.0 "
    "from https://github.com/open-watcom/open-watcom-v2 .";

typedef unsigned long u32;
typedef unsigned short u16;
typedef unsigned char u8;

#define CHUNK      32768u           /* bytes per block move */
#define MAX_RANGES 32
#define MAX_CANDS  8

static FILE *out;

static void cd_out(const char *line)
{
    fprintf(out, "%s\r\n", line);
}
#include "crumbdec.h"

/* ---- physical memory ---------------------------------------------------------- */

static u8 __far chunk[CHUNK];
static u8 gdt[48];

static void desc(u8 *d, u32 base)
{
    d[0] = 0xFF; d[1] = 0xFF;                  /* limit 64 KiB */
    d[2] = (u8)base; d[3] = (u8)(base >> 8); d[4] = (u8)(base >> 16);
    d[5] = 0x93;                               /* present, data, writable */
    d[6] = 0;
    d[7] = (u8)(base >> 24);
}

/* n bytes (even, <= 64 KiB) of physical memory at pa into dst */
static int phys_read(u32 pa, void __far *dst, unsigned n)
{
    union REGS r;
    struct SREGS s;
    u32 da = ((u32)FP_SEG(dst) << 4) + FP_OFF(dst);
    u8 __far *g = (u8 __far *)gdt;

    memset(gdt, 0, sizeof gdt);
    desc(gdt + 16, pa);
    desc(gdt + 24, da);
    segread(&s);
    s.es = FP_SEG(g);
    r.x.si = FP_OFF(g);
    r.h.ah = 0x87;
    r.x.cx = n / 2;
    int86x(0x15, &r, &r, &s);
    return !r.x.cflag && r.h.ah == 0;
}

struct range { u32 lo, hi; };          /* [lo, hi), page aligned */
static struct range ranges[MAX_RANGES];
static int nranges;
static u8 e820buf[24];

/* one E820h step: returns the continuation, sets *ok; 32-bit registers */
static u32 e820_step(u32 cont, int *ok)
{
    u32 sig = 0, next = 0;
    u16 cf = 0, bseg = FP_SEG((void __far *)e820buf), boff = FP_OFF((void __far *)e820buf);

    _asm {
        .386
        push es
        push di
        mov ax, bseg
        mov es, ax
        mov di, boff
        mov ebx, cont
        mov eax, 0E820h
        mov ecx, 20
        mov edx, 534D4150h
        int 15h
        sbb cx, cx
        mov cf, cx
        mov sig, eax
        mov next, ebx
        pop di
        pop es
    }
    *ok = !cf && sig == 0x534D4150ul;
    return next;
}

static void add_range(u32 lo, u32 hi)
{
    lo = (lo + 0xFFFul) & ~0xFFFul;
    hi &= ~0xFFFul;
    if (lo < 0x100000ul)
        lo = 0x100000ul;
    if (hi > lo && nranges < MAX_RANGES) {
        ranges[nranges].lo = lo;
        ranges[nranges].hi = hi;
        nranges++;
    }
}

static void memory_map(void)
{
    u32 cont = 0;
    int ok, n = 0;
    union REGS r;

    do {
        memset(e820buf, 0, sizeof e820buf);
        cont = e820_step(cont, &ok);
        if (!ok)
            break;
        n++;
        /* type 1, below 4 GiB (base high dword 0) */
        if (*(u32 *)(e820buf + 16) == 1 && *(u32 *)(e820buf + 4) == 0) {
            u32 lo = *(u32 *)e820buf, len = *(u32 *)(e820buf + 8);
            u32 hi = *(u32 *)(e820buf + 12) || lo + len < lo ? 0xFFFFF000ul : lo + len;
            fprintf(out, "e1kpm: E820 RAM %08lx-%08lx\r\n", lo, hi);
            add_range(lo, hi);
        }
    } while (cont && n < 64);
    if (nranges)
        return;
    /* E801h: KiB between 1 and 16 MiB, 64 KiB blocks above 16 MiB */
    r.x.ax = 0xE801;
    int86(0x15, &r, &r);
    if (!r.x.cflag) {
        u32 lo_kb = r.x.cx ? r.x.cx : r.x.ax, hi_64k = r.x.cx ? r.x.dx : r.x.bx;
        fprintf(out, "e1kpm: E801 %lu KiB below 16 MiB, %lu x 64 KiB above\r\n", lo_kb,
                hi_64k);
        add_range(0x100000ul, 0x100000ul + lo_kb * 1024ul);
        if (hi_64k)
            add_range(0x1000000ul, 0x1000000ul + hi_64k * 65536ul);
    }
}

/* ---- the scan -------------------------------------------------------------- */

struct cand {
    u32 pa;
    struct e1k_crumbs c;
};
static struct cand __far cands[MAX_CANDS];
static int ncands, nfound;
static u32 max_pa = 0xFFFFFFFFul;
static struct e1k_crumbs best;
static u32 best_pa;

/* the piece table of the newest block: where each was found */
static u32 piece_pa[CR_PIECES];
static int piece_hits[CR_PIECES];
static u8 __far *piece_buf[CR_PIECES];

static void keep_block(u32 pa, const u8 __far *p)
{
    struct cand __far *k;
    int i;

    nfound++;
    for (i = 0; i < ncands; i++)
        if (cands[i].pa == pa)
            return;
    if (ncands < MAX_CANDS) {
        k = &cands[ncands++];
    } else {
        /* full: replace the oldest */
        int o = 0;
        for (i = 1; i < ncands; i++)
            if (pm_newer(&cands[o].c, &cands[i].c))
                o = i;
        k = &cands[o];
    }
    k->pa = pa;
    _fmemcpy(&k->c, p, sizeof k->c);
}

typedef void (*page_fn)(u32 pa, const u8 __far *page);

static void find_blocks(u32 pa, const u8 __far *page)
{
    unsigned off;

    for (off = 0; off + sizeof(struct e1k_crumbs) <= CR_PAGE; off += 16)
        if (*(const u32 __far *)(page + off) == CR_SIG0 && pm_block_ok(page, off))
            keep_block(pa + off, page + off);
}

static void find_pieces(u32 pa, const u8 __far *page)
{
    unsigned p;

    for (p = 0; p < (unsigned)best.npieces; p++) {
        if (!pm_piece_maybe(&best, p, page) || !pm_piece_ok(&best, p, page))
            continue;
        if (!piece_hits[p]++) {
            piece_pa[p] = pa;
            _fmemcpy(piece_buf[p], page, CR_PAGE);
        }
    }
}

static int scan(page_fn fn, const char *what)
{
    int i;
    u32 a, total = 0, bad = 0;
    unsigned k;

    fprintf(stderr, "e1kpm: %s", what);
    for (i = 0; i < nranges; i++) {
        u32 hi = ranges[i].hi < max_pa ? ranges[i].hi : max_pa & ~0xFFFul;
        for (a = ranges[i].lo; a < hi; a += CHUNK) {
            unsigned n = hi - a < CHUNK ? (unsigned)(hi - a) : CHUNK;
            if (!phys_read(a, chunk, n)) {
                bad++;
                continue;
            }
            for (k = 0; k < n; k += CR_PAGE)
                fn(a + k, chunk + k);
            total += n / 1024u;
            if ((a & 0x3FFFFFFul) == 0)
                fprintf(stderr, ".");
        }
    }
    fprintf(stderr, " %lu MiB\n", total / 1024ul);
    fprintf(out, "e1kpm: %s: %lu MiB scanned, %lu block moves failed\r\n", what,
            total / 1024ul, bad);
    return bad == 0;
}

/* the text pieces just before the block, if the pages are physically in
 * the order of the linear ones */
static int guess_pieces(void)
{
    unsigned p, ok = 0;

    for (p = 0; p < (unsigned)best.npieces; p++) {
        u32 va = best.text_va + best.piece[p].text_off;
        u32 pa = best_pa - (best.self_va - va);
        u32 page = pa & ~0xFFFul;
        if (!best.piece[p].written || best.self_va < va || best_pa < best.self_va - va)
            continue;
        if (phys_read(page, chunk, CR_PAGE) && pm_piece_ok(&best, p, chunk)) {
            piece_hits[p] = 1;
            piece_pa[p] = page;
            _fmemcpy(piece_buf[p], chunk, CR_PAGE);
            ok++;
        }
    }
    return ok;
}

/* ---- the report ------------------------------------------------------------- */

static int text_at(cr_u32 t)
{
    unsigned p;

    for (p = 0; p < (unsigned)best.npieces; p++) {
        const struct cr_piece *q = &best.piece[p];
        if (t >= q->text_off && t < q->text_off + q->len) {
            if (!q->written || !piece_hits[p])
                return 0;
            return piece_buf[p][(unsigned)(q->page_off + (t - q->text_off))];
        }
    }
    return 0;
}

static void write_text(void)
{
    cr_u32 head = best.log_head, from = head > CR_TEXT_SIZE ? head - CR_TEXT_SIZE : 0, t;
    int c, lost = 0;

    /* a partial first line after a wrap is left out */
    if (from)
        while (from < head && text_at(from % CR_TEXT_SIZE) != '\n')
            from++;
    if (from && from < head)
        from++;
    fprintf(out, "e1kpm: the log ring, bytes %lu to %lu:\r\n", from, head);
    for (t = from; t < head; t++) {
        c = text_at(t % CR_TEXT_SIZE);
        if (!c) {
            if (!lost++)
                fprintf(out, "[...]");
            continue;
        }
        lost = 0;
        if (c == '\n')
            fputc('\r', out);
        fputc(c, out);
    }
    fprintf(out, "e1kpm: end of the log ring\r\n");
}

/* ---- PCI interrupt lines ------------------------------------------------- */

static u32 in32(u16 port);
#pragma aux in32 = ".386" "in eax, dx" "mov edx, eax" "shr edx, 16" \
    __parm [__dx] __value [__dx __ax] __modify [__ax __dx];
static void out32(u16 port, u32 v);
#pragma aux out32 = ".386" "shl ecx, 16" "mov cx, bx" "mov eax, ecx" "out dx, eax" \
    __parm [__dx] [__cx __bx] __modify [__ax __cx];

static u32 cfg32(unsigned bus, unsigned dev, unsigned fn, unsigned reg)
{
    out32(0xCF8, 0x80000000ul | (u32)bus << 16 | (u32)dev << 11 | (u32)fn << 8 | (reg & 0xFC));
    return in32(0xCFC);
}

static void pci_lines(void)
{
    unsigned bus, dev, fn, i;
    u32 id, cls, irq;

    fprintf(out, "e1kpm: PCI functions with an interrupt pin (as the BIOS set them at this "
                 "boot; Windows' IRQ steering may differ):\r\n");
    for (bus = 0; bus < 8; bus++)
        for (dev = 0; dev < 32; dev++)
            for (fn = 0; fn < 8; fn++) {
                id = cfg32(bus, dev, fn, 0);
                if ((id & 0xFFFF) == 0xFFFF) {
                    if (!fn)
                        break;
                    continue;
                }
                cls = cfg32(bus, dev, fn, 8);
                irq = cfg32(bus, dev, fn, 0x3C);
                if ((irq >> 8) & 0xFF)
                    fprintf(out, "e1kpm:   %02x:%02x.%u %04lx:%04lx class %06lx pin %c line %lu\r\n",
                            bus, dev, fn, id & 0xFFFF, id >> 16, cls >> 8,
                            (int)('A' - 1 + ((irq >> 8) & 0xFF)), irq & 0xFF);
                if (!fn && !(cfg32(bus, dev, 0, 0xC) & 0x800000ul))
                    break;
            }
    id = cfg32(0, 0x1F, 0, 0);
    if ((id & 0xFFFF) == 0x8086) {
        u32 a = cfg32(0, 0x1F, 0, 0x60), b = cfg32(0, 0x1F, 0, 0x68);
        fprintf(out, "e1kpm: LPC %04lx PIRQ A-H routing:", id >> 16);
        for (i = 0; i < 4; i++)
            fprintf(out, " %02lx", (a >> (8 * i)) & 0xFF);
        for (i = 0; i < 4; i++)
            fprintf(out, " %02lx", (b >> (8 * i)) & 0xFF);
        fprintf(out, " (bit 7: not routed); ELCR %02x %02x\r\n", inp(0x4D0), inp(0x4D1));
    }
}

/* ---- main ----------------------------------------------------------------- */

int main(int argc, char **argv)
{
    const char *path = "C:\\E1KPM.TXT";
    int i, best_i = -1;
    unsigned p, hits = 0;

    for (i = 1; i < argc; i++) {
        if ((!stricmp(argv[i], "/o") || !stricmp(argv[i], "-o")) && i + 1 < argc)
            path = argv[++i];
        else if ((!stricmp(argv[i], "/max") || !stricmp(argv[i], "-max")) && i + 1 < argc)
            max_pa = strtoul(argv[++i], NULL, 10) * 0x100000ul;
        else {
            fprintf(stderr, "usage: E1KPM [/o FILE] [/max MB]\n"
                            "finds W98E1KE.SYS's breadcrumbs and log in RAM after a hang "
                            "(default report C:\\E1KPM.TXT)\n");
            return 2;
        }
    }
    out = fopen(path, "wb");
    if (!out) {
        fprintf(stderr, "e1kpm: cannot write %s\n", path);
        return 3;
    }
    fprintf(out, "e1kpm: E1KPM.EXE, breadcrumbs layout %u; report %s\r\n", CR_LAYOUT, path);
    memory_map();
    if (!nranges) {
        fprintf(out, "e1kpm: no memory map (INT 15h E820h, E801h)\r\n");
        fclose(out);
        return 1;
    }
    for (p = 0; p < CR_PIECES; p++) {
        piece_buf[p] = _fmalloc(CR_PAGE);
        if (!piece_buf[p]) {
            fprintf(out, "e1kpm: out of memory\r\n");
            fclose(out);
            return 3;
        }
    }
    scan(find_blocks, "breadcrumbs");
    fprintf(out, "e1kpm: %d breadcrumb blocks found, %d different\r\n", nfound, ncands);
    for (i = 0; i < ncands; i++) {
        fprintf(out, "e1kpm:   at %08lx: boot %lu, log %lu bytes, seq %lu, build id %08lx\r\n",
                cands[i].pa, cands[i].c.boot_seq, cands[i].c.log_head, cands[i].c.seq,
                cands[i].c.sig[3]);
        if (best_i < 0 || pm_newer(&cands[i].c, &cands[best_i].c))
            best_i = i;
    }
    if (best_i < 0) {
        fprintf(out, "e1kpm: no breadcrumbs: the driver did not run since the last power-on, "
                     "or the BIOS cleared the memory\r\n");
        pci_lines();
        fclose(out);
        fprintf(stderr, "e1kpm: nothing found; report in %s\n", path);
        return 1;
    }
    _fmemcpy(&best, &cands[best_i].c, sizeof best);
    best_pa = cands[best_i].pa;
    fprintf(out, "e1kpm: the newest is at %08lx (linear %08lx)\r\n", best_pa, best.self_va);

    if (guess_pieces() < best.npieces) {
        for (p = 0; p < (unsigned)best.npieces; p++)
            piece_hits[p] = 0;
        scan(find_pieces, "log pages");
    }
    for (p = 0; p < (unsigned)best.npieces; p++) {
        const struct cr_piece *q = &best.piece[p];
        if (!q->written)
            fprintf(out, "e1kpm:   piece %2u (text %05lx, %4lu bytes): never written\r\n", p,
                    q->text_off, q->len);
        else if (!piece_hits[p])
            fprintf(out, "e1kpm:   piece %2u (text %05lx, %4lu bytes): NOT FOUND\r\n", p,
                    q->text_off, q->len);
        else {
            hits++;
            fprintf(out, "e1kpm:   piece %2u (text %05lx, %4lu bytes): page %08lx%s\r\n", p,
                    q->text_off, q->len, piece_pa[p],
                    piece_hits[p] > 1 ? " (and copies)" : "");
        }
    }
    write_text();
    cd_dump(&best);
    pci_lines();
    fprintf(out, "e1kpm: end\r\n");
    if (fclose(out)) {
        fprintf(stderr, "e1kpm: writing %s failed\n", path);
        return 3;
    }
    fprintf(stderr, "e1kpm: breadcrumbs of boot %lu found, %u log pages; report in %s\n",
            best.boot_seq, hits, path);
    return 0;
}
