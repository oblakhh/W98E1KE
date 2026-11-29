/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/* model.c - see model.h */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "e1k.h"
#include "os.h"
#include "model.h"

struct model M;

#define R(off) M.reg[(off) / 4]

static void reset_regs(void)
{
    const u16 *e = M.eeprom;

    memset(M.reg, 0, sizeof M.reg);
    M.ims = 0;
    R(E1K_CTRL) = E1K_CTRL_FD | E1K_CTRL_ASDE | E1K_CTRL_SLU | (1u << 20);
    R(E1K_EECD) = M.auto_rd_stuck ? 0 : E1K_EECD_AUTO_RD;
    R(E1K_TCTL) = E1K_TCTL_PSP | (0x0Fu << E1K_TCTL_CT_SHIFT) | (0x3Fu << E1K_TCTL_COLD_SHIFT);
    R(E1K_TXDCTL0) = 1u << 22;
    R(E1K_TARC0) = 0x403; /* bit 10: transmit enabled (QEMU's reset value) */
    if (!M.rar_invalid) {
        R(E1K_RAL0) = (u32)e[0] | ((u32)e[1] << 16);
        R(E1K_RAH0) = (u32)e[2] | E1K_RAH_AV;
    }
}

/* ---- PCI configuration space ------------------------------------------------ */

static void cfg_put(unsigned off, u32 val, unsigned len)
{
    unsigned i;

    for (i = 0; i < len && off + i < sizeof M.cfg; i++)
        M.cfg[off + i] = (u8)(val >> (8 * i));
}

static u32 cfg_get(unsigned off, unsigned len)
{
    u32 v = 0;
    unsigned i;

    for (i = 0; i < len && off + i < sizeof M.cfg; i++)
        v |= (u32)M.cfg[off + i] << (8 * i);
    return v;
}

/* the type 0 header after a reset: decoding off, BARs and the interrupt
 * line 0 (IDs, class, capabilities stay) */
static void cfg_reset_header(void)
{
    unsigned off;

    cfg_put(0x04, 0, 2);
    cfg_put(0x0C, 0, 2);
    for (off = 0x10; off < 0x28; off += 4)
        cfg_put(off, 0, 4);
    cfg_put(0x30, 0, 4);
    cfg_put(0x3C, 0, 1);
}

/* the 82574L's header as QEMU's e1000e has it: PM at 0xC8 (then MSI at
 * 0xD0, the end); model_pch2_power_on changes the ID and the BARs */
static void cfg_power_on(void)
{
    memset(M.cfg, 0, sizeof M.cfg);
    cfg_put(0x00, 0x10D38086u, 4);
    cfg_put(0x04, 0x0007, 2);
    cfg_put(0x06, 0x0010, 2);   /* capability list */
    cfg_put(0x08, 0x02000000u, 4);
    cfg_put(0x10, 0xFEB80000u, 4);
    cfg_put(0x14, 0xFEBA0000u, 4);
    cfg_put(0x18, 0x0000C001u, 4);
    cfg_put(0x34, MODEL_PCI_PM, 1);
    cfg_put(0x3C, 0x010A, 2);   /* IRQ 10, INTA */
    cfg_put(MODEL_PCI_PM, 0xD001, 2);
    cfg_put(MODEL_PCI_PM + 2, 0xC823, 2);
    cfg_put(MODEL_PCI_PM + 4, 0, 2);
    cfg_put(0xD0, 0x0005, 2);
    M.pm_state = 0;
}

static int cfg_writable(unsigned off)
{
    return (off >= 0x04 && off < 0x06) || (off >= 0x0C && off < 0x0E) ||
           (off >= 0x10 && off < 0x28) || (off >= 0x30 && off < 0x34) || off == 0x3C;
}

static void pmcsr_write(u32 v)
{
    unsigned old = M.pm_state, state = v & 3;
    u32 keep = (v & 0x0100) | (M.no_soft_reset ? 0x0008u : 0);

    M.pm_state = state;
    cfg_put(MODEL_PCI_PM + 4, keep | state, 2);
    if (state == 3 && old != 3)
        M.d3_entries++;
    if (old == 3 && state == 0 && !M.no_soft_reset) {
        /* the internal reset of a D3hot -> D0 transition: the header and
         * the function (the MAC reloaded from the NVM) */
        M.d0_resets++;
        cfg_reset_header();
        cfg_put(MODEL_PCI_PM + 4, 0, 2);
        if (M.pch2)
            model_pch2_function_reset();
        else
            reset_regs();
    }
}

void model_pci_write(unsigned off, u32 val, unsigned len)
{
    u32 pmcsr = cfg_get(MODEL_PCI_PM + 4, 2);
    int pm = 0;
    unsigned i;

    for (i = 0; i < len; i++) {
        unsigned o = off + i;
        u8 b = (u8)(val >> (8 * i));
        if (o == MODEL_PCI_PM + 4 || o == MODEL_PCI_PM + 5) {
            /* PMCSR: the state in bits 1:0, PME_En bit 8, PME_Status bit
             * 15 (write 1 to clear, never set here) */
            unsigned shift = 8 * (o - (MODEL_PCI_PM + 4));
            pmcsr = (pmcsr & ~(0xFFu << shift)) | ((u32)b << shift);
            pm = 1;
        } else if (o < sizeof M.cfg && cfg_writable(o)) {
            M.cfg[o] = b;
        }
    }
    if (pm)
        pmcsr_write(pmcsr);
}

u32 model_pci_read32(unsigned off)
{
    return cfg_get(off, 4);
}

int model_decode_off_rd(u32 reg, int bar1, u32 *val)
{
    if (cfg_get(0x04, 2) & E1K_PCI_COMMAND_MEMORY)
        return 0;
    M.decode_off_reads++;
    *val = (!bar1 && M.foreign_on && reg == 4096 * M.foreign_page) ? M.foreign_val : 0xFFFFFFFFu;
    return 1;
}

unsigned os_pci_read(struct e1k_hw *hw, unsigned off, void *buf, unsigned len)
{
    u8 *p = buf;
    unsigned i;

    (void)hw;
    if (off + len > sizeof M.cfg || (len != 1 && len != 2 && len != 4)) {
        printf("model: configuration read of %u bytes at %#x\n", len, off);
        abort();
    }
    for (i = 0; i < len; i++)
        p[i] = M.cfg[off + i];
    return len;
}

unsigned os_pci_write(struct e1k_hw *hw, unsigned off, const void *buf, unsigned len)
{
    const u8 *p = buf;
    u32 v = 0;
    unsigned i;

    (void)hw;
    if (off + len > sizeof M.cfg || (len != 1 && len != 2 && len != 4)) {
        printf("model: configuration write of %u bytes at %#x\n", len, off);
        abort();
    }
    for (i = 0; i < len; i++)
        v |= (u32)p[i] << (8 * i);
    model_trace_add(MODEL_PCI_TRACE + off, v);
    model_pci_write(off, v, len);
    return len;
}

void model_power_on(const u8 *mac)
{
    memset(&M, 0, sizeof M);
    cfg_power_on();
    M.eeprom[0] = (u16)(mac[0] | (mac[1] << 8));
    M.eeprom[1] = (u16)(mac[2] | (mac[3] << 8));
    M.eeprom[2] = (u16)(mac[4] | (mac[5] << 8));
    M.phy[E1K_PHY_CTRL_REG] = E1K_MII_CR_AN_ENABLE | E1K_MII_CR_SPEED_1000 | E1K_MII_CR_FULL_DUPLEX;
    M.phy[E1K_PHY_STATUS_REG] = 0x7949;
    M.phy[E1K_PHY_ID1] = 0x0141;
    M.phy[E1K_PHY_ID2] = 0x0CB1;
    M.speed = 1000;
    M.full_duplex = 1;
    reset_regs();
}

void model_set_link(int up, unsigned speed, int full_duplex)
{
    int changed = up != M.link_up;

    M.link_up = up;
    M.speed = speed;
    M.full_duplex = full_duplex;
    if (changed)
        R(E1K_ICR) |= E1K_ICR_LSC;
}

static u32 status_read(void)
{
    u32 s = 0;

    if (M.link_up) {
        s |= E1K_STATUS_LU;
        if (M.full_duplex)
            s |= E1K_STATUS_FD;
        s |= (M.speed == 1000 ? 2u : M.speed == 100 ? 1u : 0u) << E1K_STATUS_SPEED_SHIFT;
    }
    if (!(R(E1K_CTRL) & E1K_CTRL_GIO_MASTER_DISABLE) || M.gio_stuck)
        s |= E1K_STATUS_GIO_MASTER_ENABLE;
    return s;
}

static int is_stat(u32 reg)
{
    return reg >= 0x04000 && reg < 0x04100;
}

unsigned os_rd32(struct e1k_hw *hw, unsigned reg)
{
    u32 v;

    (void)hw;
    if (reg >= sizeof M.reg || (reg & 3)) {
        printf("model: read of bad register %#x\n", reg);
        abort();
    }
    if (model_decode_off_rd(reg, 0, &v))
        return v;
    if (M.pch2 && model_pch2_rd(reg, &v))
        return v;
    switch (reg) {
    case E1K_STATUS:
        return status_read();
    case E1K_ICR:
        v = R(E1K_ICR);
        /* the 82574 in legacy interrupt mode: INT_ASSERTED when a cause is
         * enabled; the read clears ICR */
        if (v & M.ims)
            v |= E1K_ICR_INT_ASSERTED;
        R(E1K_ICR) = 0;
        return v;
    case E1K_IMS:
        return M.ims;
    default:
        v = R(reg);
        if (is_stat(reg))
            R(reg) = 0;
        return v;
    }
}

static void mdic_write(u32 v)
{
    unsigned phy = (v >> E1K_MDIC_PHY_SHIFT) & 31, reg = (v >> E1K_MDIC_REG_SHIFT) & 31;
    u16 data = (u16)(v & E1K_MDIC_DATA_MASK);

    if (M.mdic_stuck) {
        R(E1K_MDIC) = v & ~(E1K_MDIC_READY | E1K_MDIC_ERROR);
        return;
    }
    if (phy != E1K_PHY_ADDR_82574) {
        R(E1K_MDIC) = v | E1K_MDIC_READY | E1K_MDIC_ERROR;
        return;
    }
    if (v & E1K_MDIC_OP_READ) {
        R(E1K_MDIC) = (v & ~E1K_MDIC_DATA_MASK) | M.phy[reg] | E1K_MDIC_READY;
        return;
    }
    /* reset and restart-autonegotiation bits clear themselves */
    if (reg == E1K_PHY_CTRL_REG)
        data &= (u16)~(E1K_MII_CR_RESET | E1K_MII_CR_RESTART_AN);
    if (reg != E1K_PHY_STATUS_REG && reg != E1K_PHY_ID1 && reg != E1K_PHY_ID2)
        M.phy[reg] = data;
    R(E1K_MDIC) = v | E1K_MDIC_READY;
}

void os_wr32(struct e1k_hw *hw, unsigned reg, unsigned v)
{
    (void)hw;
    if (reg >= sizeof M.reg || (reg & 3)) {
        printf("model: write of bad register %#x\n", reg);
        abort();
    }
    model_trace_add(reg, v);
    if (M.pch2 && model_pch2_wr(reg, v))
        return;
    switch (reg) {
    case E1K_CTRL:
        if (v & E1K_CTRL_RST) {
            M.resets++;
            reset_regs();
        } else {
            R(E1K_CTRL) = v;
        }
        break;
    case E1K_STATUS:
        break;
    case E1K_MDIC:
        mdic_write(v);
        break;
    case E1K_EERD:
        if ((v & E1K_EERD_START) && !M.eerd_stuck) {
            unsigned a = (v >> E1K_EERD_ADDR_SHIFT) & 63;
            R(E1K_EERD) = ((u32)M.eeprom[a] << E1K_EERD_DATA_SHIFT) | (a << E1K_EERD_ADDR_SHIFT) |
                          E1K_EERD_DONE;
        } else {
            R(E1K_EERD) = v & ~E1K_EERD_DONE;
        }
        break;
    case E1K_ICS:
        R(E1K_ICR) |= v;
        break;
    case E1K_IMS:
        M.ims |= v;
        break;
    case E1K_IMC:
        M.ims &= ~v;
        break;
    case E1K_ICR:
        R(E1K_ICR) &= ~v; /* write 1 to clear */
        break;
    default:
        R(reg) = v;
        break;
    }
}

void os_udelay(unsigned us)
{
    M.now_us += us;
}

void os_msleep(unsigned ms)
{
    M.now_us += 1000ull * ms;
}

void os_log(char level, const char *fmt, ...)
{
    char *line = M.log[M.nlog % MODEL_LOG_MAX];
    va_list ap;
    int n;

    line[0] = level;
    line[1] = ' ';
    va_start(ap, fmt);
    n = vsnprintf(line + 2, sizeof M.log[0] - 2, fmt, ap);
    va_end(ap);
    (void)n;
    M.nlog++;
    if (getenv("E1K_TEST_VERBOSE"))
        printf("  log: %s\n", line);
}

void model_trace_add(u32 reg, u32 val)
{
    if (M.ntrace < MODEL_TRACE_MAX) {
        M.trace[M.ntrace].reg = reg;
        M.trace[M.ntrace].val = val;
        M.trace[M.ntrace].t = M.now_us;
        M.ntrace++;
    }
}

int model_trace_find(int from, u32 reg, u32 mask, u32 want)
{
    unsigned i;

    for (i = from < 0 ? 0 : (unsigned)from; i < M.ntrace; i++)
        if (M.trace[i].reg == reg && (M.trace[i].val & mask) == want)
            return (int)i;
    return -1;
}

unsigned model_trace_count(u32 reg)
{
    unsigned i, n = 0;

    for (i = 0; i < M.ntrace; i++)
        n += M.trace[i].reg == reg;
    return n;
}

u32 model_last_write(u32 reg)
{
    unsigned i = M.ntrace;

    while (i--)
        if (M.trace[i].reg == reg)
            return M.trace[i].val;
    return 0xDEADBEEFu;
}

int model_log_has(const char *text)
{
    unsigned i, n = M.nlog < MODEL_LOG_MAX ? M.nlog : MODEL_LOG_MAX;

    for (i = 0; i < n; i++)
        if (strstr(M.log[i], text))
            return 1;
    return 0;
}

void model_clear_trace(void)
{
    M.ntrace = 0;
    M.nlog = 0;
}
