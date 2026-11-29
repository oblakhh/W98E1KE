/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * model.h - a register model of the 82574L for the host tests, and the
 * host's core/os.h (core/design.md "Host tests"). It models what the
 * sequences of core/ depend on: the self-clearing global reset with the
 * NVM auto-read, master disable, MDIC completion and the PHY's registers,
 * EERD, STATUS's link bits, ICR read-to-clear with IMS/IMC/ICS, the
 * clear-on-read statistics. Time is virtual: os_udelay and os_msleep
 * advance a clock. Every register write is traced, every log line kept.
 */
#ifndef E1K_MODEL_H
#define E1K_MODEL_H

#include "types.h"

#define MODEL_TRACE_MAX 32768
#define MODEL_PCI_PM    0xC8      /* the power management capability */
#define MODEL_PCI_TRACE 0x200000u /* trace "register" of a configuration write: + offset */
#define MODEL_LOG_MAX   256

struct model {
    u32 reg[0x20000 / 4];
    u16 phy[32];
    u16 eeprom[64];
    u32 ims;
    int link_up;
    unsigned speed;        /* 10, 100, 1000 */
    int full_duplex;
    /* faults */
    int mdic_stuck;        /* MDIC never sets READY */
    int auto_rd_stuck;     /* EECD.AUTO_RD never set after a reset */
    int eerd_stuck;        /* EERD never sets DONE */
    int gio_stuck;         /* STATUS.GIO_MASTER_ENABLE never clears */
    int rar_invalid;       /* the reset leaves RAR0 without AV */
    /* the family: 0 the 82574L, 1 the pch2 model of model_pch2.c, which
     * then handles the BAR0 registers it knows (model_pch2.h) */
    int pch2;
    /* PCI configuration space with the power management capability at
     * MODEL_PCI_PM; os_pci_* read and write it, writes are traced at
     * MODEL_PCI_TRACE + offset */
    u8 cfg[256];
    unsigned pm_state;     /* PMCSR's power state: 0 D0 .. 3 D3hot */
    int no_soft_reset;     /* PMCSR.No_Soft_Reset: D3hot -> D0 resets nothing */
    unsigned d3_entries;   /* transitions into D3hot */
    unsigned d0_resets;    /* D3hot -> D0 with the function reset */
    /* with the command register's memory decoding off, BAR reads find no
     * one (all ones), except another device's register at BAR0 page
     * foreign_page (its offset 0 reads foreign_val) when foreign_on */
    int foreign_on;
    unsigned foreign_page;
    u32 foreign_val;
    unsigned decode_off_reads; /* BAR reads made with decoding off */
    /* observation */
    unsigned long long now_us;
    unsigned resets;
    unsigned ntrace;
    struct { u32 reg, val; unsigned long long t; } trace[MODEL_TRACE_MAX];
    unsigned nlog;
    char log[MODEL_LOG_MAX][200];
};

extern struct model M;

/* power-on: registers at their defaults, the NVM with mac, link down */
void model_power_on(const u8 *mac);
/* the cable: link state as the PHY resolves it; LSC raised on a change */
void model_set_link(int up, unsigned speed, int full_duplex);
/* index of the first traced write to reg at or after from whose value
 * has (val & mask) == want; -1 if none */
int model_trace_find(int from, u32 reg, u32 mask, u32 want);
/* number of traced writes to reg */
unsigned model_trace_count(u32 reg);
/* the last value written to reg, or 0xDEADBEEF if never */
u32 model_last_write(u32 reg);
/* 1 if a log line contains text */
int model_log_has(const char *text);
void model_clear_trace(void);
/* a write into the trace (the flash registers of model_pch2.c use it) */
void model_trace_add(u32 reg, u32 val);
/* the OS's side of the configuration space (Windows assigning resources,
 * changing the power state): a write as the hardware takes it, untraced */
void model_pci_write(unsigned off, u32 val, unsigned len);
u32 model_pci_read32(unsigned off);
/* a BAR read with the memory decoding off: 1 and *val if so (model.c) */
int model_decode_off_rd(u32 reg, int bar1, u32 *val);
/* the pch2 model's function reset (D3hot -> D0 with No_Soft_Reset clear) */
void model_pch2_function_reset(void);
/* the pch2 model's hooks: 1 if it handled the BAR0 access */
int model_pch2_rd(u32 reg, u32 *val);
int model_pch2_wr(u32 reg, u32 val);

#endif
