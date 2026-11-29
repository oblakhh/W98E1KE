/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * io.h - port I/O, memory-mapped registers and the time stamp counter,
 * without the HAL (ndis/design.md "I/O without the HAL"). The NT DDK's
 * NdisRaw* port macros and NdisReadRegister* call READ_PORT_UCHAR,
 * READ_REGISTER_ULONG and friends in HAL.DLL, which a Windows 98 miniport
 * cannot import (design direction 2); the driver runs in ring 0, where the
 * instructions themselves are allowed.
 */
#ifndef E1K_IO_H
#define E1K_IO_H

static __inline__ unsigned char e1k_inb(unsigned short port)
{
    unsigned char v;
    __asm__ __volatile__("inb %w1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static __inline__ void e1k_outb(unsigned short port, unsigned char v)
{
    __asm__ __volatile__("outb %0, %w1" : : "a"(v), "Nd"(port));
}

/* MMIO: one 32-bit access each; the "memory" clobber keeps the compiler
 * from moving other memory accesses across a register access */
static __inline__ unsigned e1k_mmio_rd32(volatile void *base, unsigned reg)
{
    unsigned v;
    __asm__ __volatile__("movl (%1), %0"
                         : "=r"(v)
                         : "r"((volatile unsigned char *)base + reg)
                         : "memory");
    return v;
}

static __inline__ void e1k_mmio_wr32(volatile void *base, unsigned reg, unsigned v)
{
    __asm__ __volatile__("movl %0, (%1)"
                         :
                         : "r"(v), "r"((volatile unsigned char *)base + reg)
                         : "memory");
}

/* 16-bit MMIO for the PCH's flash registers HSFSTS and HSFCTL
 * (docs/hw/pch2.md section 6.3) */
static __inline__ unsigned short e1k_mmio_rd16(volatile void *base, unsigned reg)
{
    unsigned short v;
    __asm__ __volatile__("movw (%1), %0"
                         : "=r"(v)
                         : "r"((volatile unsigned char *)base + reg)
                         : "memory");
    return v;
}

static __inline__ void e1k_mmio_wr16(volatile void *base, unsigned reg, unsigned short v)
{
    __asm__ __volatile__("movw %0, (%1)"
                         :
                         : "r"(v), "r"((volatile unsigned char *)base + reg)
                         : "memory");
}

static __inline__ unsigned long long e1k_rdtsc(void)
{
    unsigned lo, hi;
    __asm__ __volatile__("rdtsc" : "=a"(lo), "=d"(hi));
    return ((unsigned long long)hi << 32) | lo;
}

static __inline__ void e1k_cpu_pause(void)
{
    __asm__ __volatile__("pause" ::: "memory");
}

#endif
