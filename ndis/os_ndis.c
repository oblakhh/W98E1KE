/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * os_ndis.c - core/os.h for Windows 98 (ndis/design.md "The OS interface
 * of core/"): registers through the mapped BAR0 (and BAR1, the PCH's
 * flash registers), the PCI configuration space through NDIS, delays on
 * the TSC, the driver's log. Nothing here sleeps: os_msleep busy-waits,
 * because core/ runs from MiniportReset and the shutdown handler too,
 * where NdisMSleep is not allowed.
 */
#include <stdarg.h>
#include "adapter.h"
#include "e1k.h"
#include "os.h"
#include "io.h"
#include "delay.h"
#include "log.h"
#include "crumbs.h"

/* the last register touched goes into the breadcrumbs first (a CPU that
 * hangs on a register access leaves it there; the ISR keeps its own) */
unsigned os_rd32(struct e1k_hw *hw, unsigned reg)
{
    e1k_cr->mmio_last = reg;
    return e1k_mmio_rd32(hw->bar0, reg);
}

void os_wr32(struct e1k_hw *hw, unsigned reg, unsigned val)
{
    e1k_cr->mmio_last = reg | 0x80000000u;
    e1k_mmio_wr32(hw->bar0, reg, val);
}

/* BAR1, mapped only for the pch2 family (ndis/design.md section 2) */
unsigned os_flash_rd16(struct e1k_hw *hw, unsigned reg)
{
    return e1k_mmio_rd16(hw->bar1, reg);
}

void os_flash_wr16(struct e1k_hw *hw, unsigned reg, unsigned val)
{
    e1k_mmio_wr16(hw->bar1, reg, (unsigned short)val);
}

unsigned os_flash_rd32(struct e1k_hw *hw, unsigned reg)
{
    return e1k_mmio_rd32(hw->bar1, reg);
}

void os_flash_wr32(struct e1k_hw *hw, unsigned reg, unsigned val)
{
    e1k_mmio_wr32(hw->bar1, reg, val);
}

/* the adapter's configuration space (slot 0: NDIS knows the adapter by its
 * handle); MiniportInitialize only (core/os.h) */
unsigned os_pci_read(struct e1k_hw *hw, unsigned off, void *buf, unsigned len)
{
    adapter_t *a = hw->os;

    return (unsigned)NdisReadPciSlotInformation(a->handle, 0, off, buf, len);
}

unsigned os_pci_write(struct e1k_hw *hw, unsigned off, const void *buf, unsigned len)
{
    adapter_t *a = hw->os;

    return (unsigned)NdisWritePciSlotInformation(a->handle, 0, off, (PVOID)buf, len);
}

void os_udelay(unsigned us)
{
    delay_us(us);
}

void os_msleep(unsigned ms)
{
    while (ms > 500) {
        delay_us(500000);
        ms -= 500;
    }
    delay_us(ms * 1000);
}

void os_log(char level, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    log_vline(level, fmt, ap);
    va_end(ap);
}
