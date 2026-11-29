/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * os.h - what core/ needs from the operating system (design direction 4,
 * core/design.md "The OS interface"). ndis/os_ndis.c implements it for
 * Windows 98 (MMIO on the mapped BAR0, TSC delays, the driver's log);
 * core/tests/model.c implements it for the host tests (a register model,
 * a virtual clock, a captured log).
 *
 * Every function may be called at any IRQL the caller of core/ runs at,
 * except where noted; none of them may sleep (os_msleep busy-waits in the
 * driver).
 */
#ifndef E1K_OS_H
#define E1K_OS_H

struct e1k_hw;

/* 32-bit register access at a BAR0 offset of the adapter */
unsigned os_rd32(struct e1k_hw *hw, unsigned reg);
void os_wr32(struct e1k_hw *hw, unsigned reg, unsigned val);

/* the PCH's flash registers at a BAR1 offset (hw->bar1; pch2 only,
 * docs/hw/pch2.md section 6.3): HSFSTS and HSFCTL are 16-bit registers and
 * are accessed as such, the others with 32 bits */
unsigned os_flash_rd16(struct e1k_hw *hw, unsigned reg);
void os_flash_wr16(struct e1k_hw *hw, unsigned reg, unsigned val);
unsigned os_flash_rd32(struct e1k_hw *hw, unsigned reg);
void os_flash_wr32(struct e1k_hw *hw, unsigned reg, unsigned val);

/* the adapter's PCI configuration space: len bytes (1, 2 or 4) at off;
 * returns the bytes transferred. Only from MiniportInitialize (core/pci.c,
 * the pch2 probe): the driver's version makes NDIS calls, which the
 * shutdown handler may not */
unsigned os_pci_read(struct e1k_hw *hw, unsigned off, void *buf, unsigned len);
unsigned os_pci_write(struct e1k_hw *hw, unsigned off, const void *buf, unsigned len);

/* busy-waits: at least us microseconds (up to one second), ms milliseconds */
void os_udelay(unsigned us);
void os_msleep(unsigned ms);

/* the log: level 'E', 'W', 'I' or 'D' (ndis/log.h) */
void os_log(char level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

/* Memory barriers between descriptor memory (cached, coherent DMA memory)
 * and register writes. x86 keeps stores in order and loads in order, so a
 * compiler barrier would do for most uses; a locked add is a full barrier
 * on every i686 without touching SSE state (direction 2). */
#if defined(__i386__)
#define os_mb() __asm__ __volatile__("lock; addl $0,0(%%esp)" ::: "memory", "cc")
#else /* the host tests */
#define os_mb() __sync_synchronize()
#endif
#define os_wmb() os_mb()
#define os_rmb() os_mb()

#endif
