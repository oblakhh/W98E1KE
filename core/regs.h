/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * regs.h - the MAC registers and bits the driver uses, common to the
 * 82574L and the PCH LAN controller (pch2) unless marked. Offsets into
 * BAR0. Names follow Intel's datasheets and shared code; the facts and
 * their sources are in docs/hw/.
 */
#ifndef E1K_REGS_H
#define E1K_REGS_H

/* PCI */
#define E1K_VENDOR_INTEL     0x8086
#define E1K_DEV_82574L       0x10D3
#define E1K_DEV_82579LM      0x1502
#define E1K_DEV_82579V       0x1503

/* PCI configuration space (PCI Local Bus 3.0, PCI Power Management 1.2) */
#define E1K_PCI_COMMAND      0x04    /* 16 bits */
#define E1K_PCI_COMMAND_MEMORY 0x0002 /* memory space decoding */
#define E1K_PCI_STATUS       0x06    /* 16 bits */
#define E1K_PCI_STATUS_CAP_LIST 0x0010
#define E1K_PCI_CACHE_LINE   0x0C    /* with the latency timer: 16 bits */
#define E1K_PCI_BAR0         0x10    /* BAR0..BAR5: 0x10..0x24 */
#define E1K_PCI_ROM          0x30
#define E1K_PCI_CAP_PTR      0x34
#define E1K_PCI_INT_LINE     0x3C    /* 8 bits */
#define E1K_PCI_CAP_ID_PM    0x01
#define E1K_PCI_PM_PMC       2       /* capability offset: PMC, 16 bits */
#define E1K_PCI_PM_PMCSR     4       /* capability offset: PMCSR, 16 bits */
#define E1K_PCI_PMCSR_STATE_MASK  0x0003 /* 0 D0 .. 3 D3hot */
#define E1K_PCI_PMCSR_NO_SOFT_RESET 0x0008
#define E1K_PCI_PMCSR_PME_EN      0x0100
#define E1K_PCI_PMCSR_PME_STATUS  0x8000 /* write 1 to clear */
#define E1K_PCI_PM_D3HOT_MS  10      /* D3hot -> D0 recovery time; 10 ms in D3hot first */

/* general */
#define E1K_CTRL             0x00000
#define E1K_STATUS           0x00008
#define E1K_EECD             0x00010
#define E1K_EERD             0x00014 /* 82574 */
#define E1K_CTRL_EXT         0x00018
#define E1K_FLA              0x0001C
#define E1K_MDIC             0x00020
#define E1K_FEXTNVM          0x00028 /* pch */
#define E1K_FEXTNVM4         0x00024 /* pch */
#define E1K_FCAL             0x00028 /* 82574 */
#define E1K_FCAH             0x0002C
#define E1K_FCT              0x00030
#define E1K_VET              0x00038
#define E1K_ICR              0x000C0
#define E1K_ITR              0x000C4
#define E1K_ICS              0x000C8
#define E1K_IMS              0x000D0
#define E1K_IMC              0x000D8
#define E1K_IAM              0x000E0
#define E1K_EXTCNF_CTRL      0x00F00
#define E1K_PHY_CTRL         0x00F10 /* pch */
#define E1K_GCR              0x05B00 /* 82574 */
#define E1K_GCR2             0x05B64 /* 82574 */
#define E1K_PBA              0x01000
#define E1K_PBS              0x01008 /* pch */
#define E1K_FCTTV            0x00170
#define E1K_FCRTL            0x02160
#define E1K_FCRTH            0x02168

/* receive */
#define E1K_RCTL             0x00100
#define E1K_RDTR             0x02820
#define E1K_RADV             0x0282C
#define E1K_RDBAL0           0x02800
#define E1K_RDBAH0           0x02804
#define E1K_RDLEN0           0x02808
#define E1K_RDH0             0x02810
#define E1K_RDT0             0x02818
#define E1K_RXDCTL0          0x02828
#define E1K_RXCSUM           0x05000
#define E1K_RFCTL            0x05008
#define E1K_RFCTL_EXTEN      (1u << 15) /* extended receive descriptors */
#define E1K_MTA              0x05200 /* 128 dwords */
#define E1K_RAL0             0x05400
#define E1K_RAH0             0x05404
#define E1K_RAH_AV           0x80000000u
#define E1K_RAL(n)           (0x05400 + 8 * (n))
#define E1K_RAH(n)           (0x05404 + 8 * (n))
#define E1K_RAR_ENTRIES_82574 15
#define E1K_MTA_REGS         128
#define E1K_VFTA             0x05600 /* 128 dwords */
#define E1K_VFTA_REGS        128

/* transmit */
#define E1K_TCTL             0x00400
#define E1K_TIPG             0x00410
#define E1K_TDBAL0           0x03800
#define E1K_TDBAH0           0x03804
#define E1K_TDLEN0           0x03808
#define E1K_TDH0             0x03810
#define E1K_TDT0             0x03818
#define E1K_TIDV             0x03820
#define E1K_TXDCTL0          0x03828
#define E1K_TADV             0x0382C
#define E1K_TARC0            0x03840
#define E1K_TXDCTL1          0x03928

/* management */
#define E1K_FWSM             0x05B54
#define E1K_KABGTXD          0x03004 /* pch */

/* statistics (clear on read) */
#define E1K_CRCERRS          0x04000
#define E1K_ALGNERRC         0x04004
#define E1K_RXERRC           0x0400C
#define E1K_MPC              0x04010
#define E1K_SCC              0x04014
#define E1K_ECOL             0x04018
#define E1K_MCC              0x0401C
#define E1K_LATECOL          0x04020
#define E1K_COLC             0x04028
#define E1K_GPRC             0x04074
#define E1K_GPTC             0x04080
#define E1K_GORCL            0x04088
#define E1K_GOTCL            0x04090
#define E1K_RNBC             0x040A0
#define E1K_RUC              0x040A4
#define E1K_ROC              0x040AC
#define E1K_TPR              0x040D0
#define E1K_TPT              0x040D4

/* CTRL */
#define E1K_CTRL_FD          (1u << 0)
#define E1K_CTRL_GIO_MASTER_DISABLE (1u << 2)
#define E1K_CTRL_ASDE        (1u << 5)
#define E1K_CTRL_SLU         (1u << 6)
#define E1K_CTRL_FRCSPD      (1u << 11)
#define E1K_CTRL_FRCDPX      (1u << 12)
#define E1K_CTRL_LANPHYPC_OVERRIDE (1u << 16) /* pch */
#define E1K_CTRL_LANPHYPC_VALUE    (1u << 17) /* pch */
#define E1K_CTRL_RST         (1u << 26)
#define E1K_CTRL_RFCE        (1u << 27)
#define E1K_CTRL_TFCE        (1u << 28)
#define E1K_CTRL_PHY_RST     (1u << 31)

#define E1K_CTRL_SPD_SEL     (3u << 8)  /* forced speed: 0 10, 1 100, 2 1000 */
#define E1K_CTRL_SPD_10      (0u << 8)
#define E1K_CTRL_SPD_100     (1u << 8)
#define E1K_CTRL_SPD_1000    (2u << 8)

/* EECD, EERD (82574) */
#define E1K_EECD_AUTO_RD     (1u << 9)
#define E1K_EERD_START       (1u << 0)
#define E1K_EERD_DONE        (1u << 1)
#define E1K_EERD_ADDR_SHIFT  2
#define E1K_EERD_DATA_SHIFT  16

/* CTRL_EXT */
#define E1K_CTRL_EXT_DRV_LOAD (1u << 28)

/* STATUS */
#define E1K_STATUS_FD        (1u << 0)
#define E1K_STATUS_LU        (1u << 1)
#define E1K_STATUS_SPEED_SHIFT 6
#define E1K_STATUS_SPEED_MASK  (3u << 6) /* 0: 10, 1: 100, 2/3: 1000 */
#define E1K_STATUS_GIO_MASTER_ENABLE (1u << 19)

/* MDIC */
#define E1K_MDIC_DATA_MASK   0x0000FFFFu
#define E1K_MDIC_REG_SHIFT   16
#define E1K_MDIC_PHY_SHIFT   21
#define E1K_MDIC_OP_WRITE    (1u << 26)
#define E1K_MDIC_OP_READ     (2u << 26)
#define E1K_MDIC_READY       (1u << 28)
#define E1K_MDIC_ERROR       (1u << 30)

/* interrupt causes (ICR, IMS, IMC) */
#define E1K_ICR_TXDW         (1u << 0)
#define E1K_ICR_TXQE         (1u << 1)
#define E1K_ICR_LSC          (1u << 2)
#define E1K_ICR_RXSEQ        (1u << 3)
#define E1K_ICR_RXDMT0       (1u << 4)
#define E1K_ICR_RXO          (1u << 6)
#define E1K_ICR_RXT0         (1u << 7)
#define E1K_ICR_INT_ASSERTED (1u << 31)

#define E1K_ICR_MASK_USED    (E1K_ICR_TXDW | E1K_ICR_LSC | E1K_ICR_RXSEQ | E1K_ICR_RXDMT0 | \
                              E1K_ICR_RXO | E1K_ICR_RXT0)

/* RCTL */
#define E1K_RCTL_EN          (1u << 1)
#define E1K_RCTL_SBP         (1u << 2)
#define E1K_RCTL_UPE         (1u << 3)
#define E1K_RCTL_MPE         (1u << 4)
#define E1K_RCTL_LPE         (1u << 5)
#define E1K_RCTL_BAM         (1u << 15)
#define E1K_RCTL_SZ_2048     (0u << 16)
#define E1K_RCTL_SECRC       (1u << 26)
#define E1K_RCTL_MO_MASK     (3u << 12)

/* TXDCTL */
#define E1K_TXDCTL_WTHRESH_MASK (0x3Fu << 16)
#define E1K_TXDCTL_GRAN      (1u << 24)
#define E1K_TXDCTL_COUNT_DESC (1u << 22) /* 82571 and later */
#define E1K_TXDCTL_FULL_TX_DESC_WB (E1K_TXDCTL_GRAN | (1u << 16)) /* WTHRESH 1 */

/* TIPG for copper: IPGT 8, IPGR1 8, IPGR2 6 */
#define E1K_TIPG_COPPER      (8u | (8u << 10) | (6u << 20))

/* TCTL */
#define E1K_TCTL_EN          (1u << 1)
#define E1K_TCTL_PSP         (1u << 3)
#define E1K_TCTL_CT_SHIFT    4
#define E1K_TCTL_COLD_SHIFT  12
#define E1K_TCTL_RTLC        (1u << 24)

/* EXTCNF_CTRL: bit 5 is the PCH's software flag and the 82574's MDIO
 * software ownership */
#define E1K_EXTCNF_CTRL_SWFLAG (1u << 5)
#define E1K_EXTCNF_CTRL_MDIO_SW_OWNERSHIP E1K_EXTCNF_CTRL_SWFLAG
#define E1K_EXTCNF_CTRL_GATE_PHY_CFG (1u << 7)

/* FWSM */
#define E1K_FWSM_RSPCIPHY    (1u << 6)
#define E1K_FWSM_FW_VALID    (1u << 15)
#define E1K_FWSM_PCIM2PCI    (1u << 24)  /* pch2: the ME is accessing the MAC registers */

/* PHY registers (IEEE 802.3 clause 22), PHY address 1 on the 82574L */
#define E1K_PHY_ADDR_82574   1
#define E1K_PHY_CTRL_REG     0
#define E1K_PHY_STATUS_REG   1
#define E1K_PHY_ID1          2
#define E1K_PHY_ID2          3
#define E1K_PHY_AUTONEG_ADV  4
#define E1K_PHY_LP_ABILITY   5
#define E1K_PHY_1000T_CTRL   9
#define E1K_PHY_1000T_STATUS 10
#define E1K_M88_PHY_SPEC_CTRL 16   /* BM PHY: specific control */
#define E1K_BM_PHY_PAGE_SELECT 22
#define E1K_M88_PSCR_POLARITY_REVERSAL 0x0002u
#define E1K_M88_PSCR_AUTO_X_MODE 0x0060u  /* MDI/MDI-X automatic */
#define E1K_BME1000_PSCR_DOWNSHIFT 0x0800u
#define E1K_BME1000_E_PHY_ID_R2 0x01410CB1u
#define E1K_MII_CR_SPEED_1000 (1u << 6)
#define E1K_MII_CR_FULL_DUPLEX (1u << 8)
#define E1K_MII_CR_RESTART_AN (1u << 9)
#define E1K_MII_CR_AN_ENABLE (1u << 12)
#define E1K_MII_CR_SPEED_100 (1u << 13)
#define E1K_MII_CR_RESET     (1u << 15)
#define E1K_MII_SR_LINK      (1u << 2)
#define E1K_MII_SR_AN_DONE   (1u << 5)
#define E1K_NWAY_AR_SELECTOR 0x0001u
#define E1K_NWAY_AR_10T_HD   0x0020u
#define E1K_NWAY_AR_10T_FD   0x0040u
#define E1K_NWAY_AR_100TX_HD 0x0080u
#define E1K_NWAY_AR_100TX_FD 0x0100u
#define E1K_NWAY_AR_PAUSE    0x0400u
#define E1K_NWAY_AR_ASM_DIR  0x0800u
#define E1K_CR_1000T_HD_CAPS 0x0100u
#define E1K_CR_1000T_FD_CAPS 0x0200u

/* flow control (802.3x) */
#define E1K_FC_TYPE          0x8808u
#define E1K_FC_DA_LOW        0x00C28001u /* 01:80:C2:00:00:01 */
#define E1K_FC_DA_HIGH       0x00000100u
#define E1K_FC_PAUSE_TIME    0xFFFFu

#endif
