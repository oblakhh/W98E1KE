/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * model_pch2.h - a register model of the PCH LAN controller with the 82579
 * PHY for the host tests (core/design.md "Host tests"), behind model.c's
 * family switch (M.pch2). It models what core/hw/pch2*.c depends on: the
 * software flag (EXTCNF_CTRL.SWFLAG) with firmware holding it, FWSM, the
 * global reset with CTRL.RST self-clearing and the PHY reset with it,
 * STATUS.LAN_INIT_DONE and PHYRA, the LANPHYPC toggle, MDIC on a paged
 * PHY register file (page select in register 31, EMI through 0.16/0.17),
 * Kumeran registers, and the flash registers of BAR1 (GFPREG, HSFSTS,
 * HSFCTL, FADDR, FDATA0) over a GbE region of two NVM banks; while the
 * PCI function is not in D0 the NVM-loaded registers read 0 and
 * EXTCNF_CTRL takes no write, and a D3hot -> D0 transition resets the MAC
 * as a power-on does (the PHY keeps its state). The PHY
 * answers at address 2 for page 0 and at address 1 for the port pages
 * 768 and up, whose page register is register 31 at address 1. It counts
 * what the driver must never do: a PHY access without the flag, a PHY
 * reset while FWSM blocks it, a flash write or erase cycle.
 */
#ifndef E1K_MODEL_PCH2_H
#define E1K_MODEL_PCH2_H

#include "types.h"

#define MP_PAGES        1024
#define MP_EMI_SIZE     0x5000
#define MP_FLASH_SIZE   0x3000   /* sectors 0-2; the GbE region is 1-2 */
#define MP_REGION_BASE  0x1000
#define MP_BANK_BYTES   0x1000   /* 2048 words per bank */
#define MP_FLASH_TRACE  0x100000 /* trace "register" of a BAR1 write: + offset */

struct model_pch2 {
    u16 phy[MP_PAGES][32];       /* page.reg; registers 0-15 of page 0 are the IEEE ones */
    unsigned page;               /* register 31 at address 1, >> 5 (0 selects 768) */
    u16 emi_addr;
    u16 emi[MP_EMI_SIZE];
    u16 kmrn[32];
    u8 flash[MP_FLASH_SIZE];
    u32 gfpreg;
    u16 hsfsts, hsfctl;
    u32 faddr, fdata0;
    u32 status_bits;             /* STATUS.LAN_INIT_DONE and PHYRA as latched */
    int sw_flag;                 /* SWFLAG as the software set it */
    int sw_request;              /* the software asked for it (granted when firmware lets go) */
    int override_low;            /* CTRL.LANPHYPC_OVERRIDE set with VALUE 0 */
    int an_complete;             /* 0.1 and 0.26 show autonegotiation complete with link
                                    (only while 0.0 AN_ENABLE is set) */

    /* faults and conditions */
    int phy_accessible;          /* 0: MDIC answers with ERROR (SMBus mode) */
    int phy_dead;                /* a LANPHYPC toggle does not help */
    int needs_slow_mode;         /* PHY reads give 0xFFFF until 769.16 bit 10 */
    int swflag_stuck;            /* SWFLAG reads 1 whatever is written */
    unsigned long long fw_flag_until_us; /* firmware holds the flag until then */
    unsigned long long pcim2pci_until_us; /* FWSM.PCIM2PCI reads 1 until then (the ME
                                            accesses the MAC registers) */
    unsigned drop_tail_reg;      /* the next write to this register (RDT0, TDT0) is lost */
    int flash_err_n;             /* the next n cycles end with FLCERR */
    int flash_busy;              /* HSFSTS.FLCINPROG stays set */
    int flash_no_fdv;            /* HSFSTS.FLDESVALID clear */
    int lan_init_stuck;          /* STATUS.LAN_INIT_DONE never set */
    unsigned mac_speed;          /* not 0: STATUS shows this speed (10, 100) and
                                    mac_full duplex while CTRL does not force it,
                                    whatever the PHY runs */
    int mac_full;
    int swflag_ignored;          /* SWFLAG writes are ignored: the flag never sticks */
    int swflag_flaky;            /* SWFLAG sticks for one read, then the hardware drops it */
    int broken_always;           /* a function reset does not clear the two above */
    int flag_dropped;            /* the hardware dropped the flag the software set */
    unsigned flag_reads;         /* EXTCNF_CTRL reads since the flag was set */
    unsigned function_resets;    /* D3hot -> D0 resets of the function */

    /* what happened */
    unsigned toggles;            /* LANPHYPC toggles */
    unsigned phy_resets;         /* PHY resets (CTRL.PHY_RST, with or without RST) */
    unsigned phy_resets_gated;   /* of those with EXTCNF_CTRL.GATE_PHY_CFG set */
    unsigned phy_resets_blocked; /* of those while FWSM.RSPCIPHY was 0: never allowed */
    unsigned unlocked_access;    /* MDIC, KMRNCTRLSTA or SHRA writes without the flag */
    unsigned flag_sets;          /* the software set SWFLAG */
    unsigned flash_cycles;       /* read cycles */
    unsigned flash_writes;       /* write or erase cycles, FDATA0 writes: never allowed */
    unsigned mdic_ops;
    unsigned page_errors;        /* page-0 registers above 15 without page 0 selected */
    unsigned writes_during_pcim2pci; /* register writes while FWSM.PCIM2PCI read 1 */
};

extern struct model_pch2 P;

/* power-on of an 82579 board with the ME disabled: FWSM.RSPCIPHY 1,
 * FW_VALID 0; the NVM in bank 0 with mac, a good checksum; the PHY
 * accessible */
void model_pch2_power_on(const u8 *mac);
/* the NVM of one bank: a word, the signature byte, the checksum fixed */
void model_pch2_nvm_word(unsigned bank, unsigned word, u16 val);
u16 model_pch2_nvm_get(unsigned bank, unsigned word);
void model_pch2_nvm_valid(unsigned bank, int valid);
void model_pch2_nvm_fix_checksum(unsigned bank);
/* a PHY register by page and number */
#define MP_PHY(page, reg) (P.phy[(page)][(reg)])

#endif
