/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * main.c - DriverEntry: the NDIS wrapper and the miniport's
 * characteristics (ndis/design.md "Entry points"). The handlers are in
 * init.c, datapath.c and oid.c.
 */
#include "adapter.h"
#include "delay.h"
#include "log.h"
#include "version.h"

NDIS_HANDLE e1k_wrapper = NULL;

/* the image's base as loaded (the linker's symbol for the DOS header) */
extern char __ImageBase[] __asm__("___ImageBase");

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path);

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    NDIS_MINIPORT_CHARACTERISTICS ch;
    NDIS_STATUS st;

    log_init();
    LOGI("%s %s%s DriverEntry, image at %p", E1K_NAME_STR, E1K_VERSION_STR,
         E1K_BUILD_STR, (void *)__ImageBase);
    delay_init();

    NdisMInitializeWrapper(&e1k_wrapper, driver, path, NULL);
    if (!e1k_wrapper) {
        LOGE("NdisMInitializeWrapper failed");
        return NDIS_STATUS_FAILURE;
    }

    /* NDIS 5.0, serialized, NDIS 3 style sends (direction 1) */
    NdisZeroMemory(&ch, sizeof ch);
    ch.MajorNdisVersion = 5;
    ch.MinorNdisVersion = 0;
    ch.CheckForHangHandler = e1k_check_for_hang;
    ch.HaltHandler = e1k_halt;
    ch.HandleInterruptHandler = e1k_handle_interrupt;
    ch.InitializeHandler = e1k_initialize;
    ch.ISRHandler = e1k_isr;
    ch.QueryInformationHandler = e1k_query;
    ch.ResetHandler = e1k_reset;
    ch.SendHandler = e1k_send;
    ch.SetInformationHandler = e1k_set;
    ch.TransferDataHandler = e1k_transfer_data;

    st = NdisMRegisterMiniport(e1k_wrapper, &ch, sizeof ch);
    LOGI("NdisMRegisterMiniport (5.0, %u bytes): %08x", (unsigned)sizeof ch, (unsigned)st);
    if (st != NDIS_STATUS_SUCCESS) {
        NdisTerminateWrapper(e1k_wrapper, NULL);
        return st;
    }
    return NDIS_STATUS_SUCCESS;
}
