/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * ndis5.h - the NDIS 5.0 miniport interface as this driver uses it on
 * Windows 98 SE (design direction 11, ndis/design.md "The NDIS header").
 *
 * Our own header instead of MinGW-w64's ddk/ndis.h, which does not compile
 * as an NDIS 5.0 miniport header (docs/toolchain.md). It declares only what
 * the driver uses:
 *
 *  - every NDIS call as the function NDIS.SYS exports, never as one of the
 *    NT DDK's macros that reach into NDIS's or the kernel's structures; each
 *    name is in Windows 98 SE's export list (tools/gen/exports/win98se/
 *    ndis.txt), which the import audit enforces;
 *  - structure layouts and constants as MinGW's ddk/ndis.h has them (the
 *    Windows 2000 DDK's), checked against it by ndis/tests/xcheck.py
 *    (make test);
 *  - the few NT structures NDIS fills in for us (interrupt, timer) as
 *    opaque, generously sized storage.
 *
 * The table of calls, what Windows 98 SE provides for each and the offsets
 * used is docs/windows98-ndis.md "Calls and structures".
 */
#ifndef E1K_NDIS5_H
#define E1K_NDIS5_H

/* ---- calling conventions ---------------------------------------------- */

/* NDIS's functions and our handlers are __stdcall; imports go through the
 * import address table (libndis.a: __imp__Name@N from NDIS.SYS). */
#define NTAPI   __attribute__((__stdcall__))
#define NDISAPI __declspec(dllimport) __attribute__((__stdcall__))

/* ---- basic types (ILP32) ---------------------------------------------- */

typedef void VOID, *PVOID;
typedef unsigned char UCHAR, *PUCHAR;
typedef unsigned char BOOLEAN, *PBOOLEAN;
typedef char CHAR, *PCHAR;
typedef unsigned short USHORT, *PUSHORT;
typedef unsigned short WCHAR, *PWSTR;
typedef unsigned int UINT, *PUINT;
typedef long LONG;
typedef unsigned long ULONG, *PULONG;
typedef long long LONGLONG;
typedef LONG NTSTATUS;

#define FALSE 0
#ifndef NULL
#define NULL ((void *)0)
#endif
#define TRUE 1

typedef union _LARGE_INTEGER {
    struct {
        ULONG LowPart;
        LONG HighPart;
    };
    LONGLONG QuadPart;
} LARGE_INTEGER, *PLARGE_INTEGER;

/* Counted UTF-16 string. NDIS_STRING is Unicode for NT miniports and for
 * an NDIS 5.0 .SYS miniport on Windows 98 SE (docs/windows98-ndis.md
 * "Strings and configuration"). */
/* Counted 8-bit string: the second form NdisReadConfiguration's keyword
 * is tried in (docs/windows98-ndis.md) */
typedef struct _ANSI_STRING {
    USHORT Length;
    USHORT MaximumLength;
    PCHAR Buffer;
} ANSI_STRING, *PANSI_STRING;

typedef struct _UNICODE_STRING {
    USHORT Length;        /* bytes, without a terminator */
    USHORT MaximumLength; /* bytes */
    PWSTR Buffer;
} UNICODE_STRING, *PUNICODE_STRING, NDIS_STRING, *PNDIS_STRING;

/* the I/O manager's objects DriverEntry receives; never looked into */
typedef struct _DRIVER_OBJECT DRIVER_OBJECT, *PDRIVER_OBJECT;

typedef int NDIS_STATUS, *PNDIS_STATUS;
typedef PVOID NDIS_HANDLE, *PNDIS_HANDLE;
typedef ULONG NDIS_OID, *PNDIS_OID;
typedef LARGE_INTEGER NDIS_PHYSICAL_ADDRESS, *PNDIS_PHYSICAL_ADDRESS;
typedef ULONG NDIS_ERROR_CODE;

#define NDIS_PHYSICAL_ADDRESS_CONST(low, high) \
    { { (ULONG)(low), (LONG)(high) } }

/* ---- status codes ----------------------------------------------------- */

#define NDIS_STATUS_SUCCESS             ((NDIS_STATUS)0x00000000L)
#define NDIS_STATUS_PENDING             ((NDIS_STATUS)0x00000103L)
#define NDIS_STATUS_NOT_ACCEPTED        ((NDIS_STATUS)0x00010003L)
#define NDIS_STATUS_RESET_START         ((NDIS_STATUS)0x40010004L)
#define NDIS_STATUS_RESET_END           ((NDIS_STATUS)0x40010005L)
#define NDIS_STATUS_MEDIA_CONNECT       ((NDIS_STATUS)0x4001000BL)
#define NDIS_STATUS_MEDIA_DISCONNECT    ((NDIS_STATUS)0x4001000CL)
#define NDIS_STATUS_NOT_RESETTABLE      ((NDIS_STATUS)0x80010001L)
#define NDIS_STATUS_SOFT_ERRORS         ((NDIS_STATUS)0x80010003L)
#define NDIS_STATUS_HARD_ERRORS         ((NDIS_STATUS)0x80010004L)
#define NDIS_STATUS_FAILURE             ((NDIS_STATUS)0xC0000001L)
#define NDIS_STATUS_RESOURCES           ((NDIS_STATUS)0xC000009AL)
#define NDIS_STATUS_NOT_SUPPORTED       ((NDIS_STATUS)0xC00000BBL)
#define NDIS_STATUS_ADAPTER_NOT_FOUND   ((NDIS_STATUS)0xC0010006L)
#define NDIS_STATUS_DEVICE_FAILED       ((NDIS_STATUS)0xC0010008L)
#define NDIS_STATUS_MULTICAST_FULL      ((NDIS_STATUS)0xC0010009L)
#define NDIS_STATUS_RESET_IN_PROGRESS   ((NDIS_STATUS)0xC001000DL)
#define NDIS_STATUS_INVALID_LENGTH      ((NDIS_STATUS)0xC0010014L)
#define NDIS_STATUS_INVALID_DATA        ((NDIS_STATUS)0xC0010015L)
#define NDIS_STATUS_BUFFER_TOO_SHORT    ((NDIS_STATUS)0xC0010016L)
#define NDIS_STATUS_INVALID_OID         ((NDIS_STATUS)0xC0010017L)
#define NDIS_STATUS_ADAPTER_REMOVED     ((NDIS_STATUS)0xC0010018L)
#define NDIS_STATUS_UNSUPPORTED_MEDIA   ((NDIS_STATUS)0xC0010019L)
#define NDIS_STATUS_RESOURCE_CONFLICT   ((NDIS_STATUS)0xC001001EL)

/* error log codes (NdisWriteErrorLogEntry) */
#define NDIS_ERROR_CODE_RESOURCE_CONFLICT  0xC0001388L
#define NDIS_ERROR_CODE_OUT_OF_RESOURCES   0xC0001389L
#define NDIS_ERROR_CODE_HARDWARE_FAILURE   0xC000138AL
#define NDIS_ERROR_CODE_ADAPTER_NOT_FOUND  0xC000138BL
#define NDIS_ERROR_CODE_INTERRUPT_CONNECT  0xC000138CL
#define NDIS_ERROR_CODE_DRIVER_FAILURE     0xC000138DL

/* ---- enumerations ----------------------------------------------------- */

typedef enum _NDIS_MEDIUM {
    NdisMedium802_3 = 0
} NDIS_MEDIUM, *PNDIS_MEDIUM;

typedef enum _NDIS_INTERFACE_TYPE {
    NdisInterfaceInternal = 0,
    NdisInterfaceIsa = 1,
    NdisInterfacePci = 5
} NDIS_INTERFACE_TYPE;

typedef enum _NDIS_INTERRUPT_MODE {
    NdisInterruptLevelSensitive = 0,
    NdisInterruptLatched = 1
} NDIS_INTERRUPT_MODE;

typedef enum _NDIS_PARAMETER_TYPE {
    NdisParameterInteger = 0,
    NdisParameterHexInteger = 1,
    NdisParameterString = 2,
    NdisParameterMultiString = 3,
    NdisParameterBinary = 4
} NDIS_PARAMETER_TYPE;

typedef enum _NDIS_HARDWARE_STATUS {
    NdisHardwareStatusReady = 0,
    NdisHardwareStatusInitializing = 1,
    NdisHardwareStatusReset = 2,
    NdisHardwareStatusClosing = 3,
    NdisHardwareStatusNotReady = 4
} NDIS_HARDWARE_STATUS;

/* NdisMAllocateMapRegisters */
typedef enum _NDIS_DMA_SIZE {
    NDIS_DMA_24BITS = 0,
    NDIS_DMA_32BITS = 1,
    NDIS_DMA_64BITS = 2
} NDIS_DMA_SIZE;

typedef enum _NDIS_MEDIA_STATE {
    NdisMediaStateConnected = 0,
    NdisMediaStateDisconnected = 1
} NDIS_MEDIA_STATE;

/* NdisMSetAttributesEx */
#define NDIS_ATTRIBUTE_IGNORE_PACKET_TIMEOUT   0x00000001
#define NDIS_ATTRIBUTE_IGNORE_REQUEST_TIMEOUT  0x00000002
#define NDIS_ATTRIBUTE_BUS_MASTER              0x00000008
#define NDIS_ATTRIBUTE_DESERIALIZE             0x00000020

/* OID_GEN_CURRENT_PACKET_FILTER */
#define NDIS_PACKET_TYPE_DIRECTED       0x00000001
#define NDIS_PACKET_TYPE_MULTICAST      0x00000002
#define NDIS_PACKET_TYPE_ALL_MULTICAST  0x00000004
#define NDIS_PACKET_TYPE_BROADCAST      0x00000008
#define NDIS_PACKET_TYPE_PROMISCUOUS    0x00000020
#define NDIS_PACKET_TYPE_SOURCE_ROUTING 0x00000010
#define NDIS_PACKET_TYPE_ALL_LOCAL      0x00000080

/* OID_GEN_MAC_OPTIONS */
#define NDIS_MAC_OPTION_COPY_LOOKAHEAD_DATA  0x00000001
#define NDIS_MAC_OPTION_RECEIVE_SERIALIZED   0x00000002
#define NDIS_MAC_OPTION_TRANSFERS_NOT_PEND   0x00000004
#define NDIS_MAC_OPTION_NO_LOOPBACK          0x00000008
#define NDIS_MAC_OPTION_FULL_DUPLEX          0x00000010

/* ---- OIDs (the general and 802.3 set, ndis/design.md section 7) -------- */

#define OID_GEN_SUPPORTED_LIST          0x00010101
#define OID_GEN_HARDWARE_STATUS         0x00010102
#define OID_GEN_MEDIA_SUPPORTED         0x00010103
#define OID_GEN_MEDIA_IN_USE            0x00010104
#define OID_GEN_MAXIMUM_LOOKAHEAD       0x00010105
#define OID_GEN_MAXIMUM_FRAME_SIZE      0x00010106
#define OID_GEN_LINK_SPEED              0x00010107
#define OID_GEN_TRANSMIT_BUFFER_SPACE   0x00010108
#define OID_GEN_RECEIVE_BUFFER_SPACE    0x00010109
#define OID_GEN_TRANSMIT_BLOCK_SIZE     0x0001010A
#define OID_GEN_RECEIVE_BLOCK_SIZE      0x0001010B
#define OID_GEN_VENDOR_ID               0x0001010C
#define OID_GEN_VENDOR_DESCRIPTION      0x0001010D
#define OID_GEN_CURRENT_PACKET_FILTER   0x0001010E
#define OID_GEN_CURRENT_LOOKAHEAD       0x0001010F
#define OID_GEN_DRIVER_VERSION          0x00010110
#define OID_GEN_MAXIMUM_TOTAL_SIZE      0x00010111
#define OID_GEN_PROTOCOL_OPTIONS        0x00010112
#define OID_GEN_MAC_OPTIONS             0x00010113
#define OID_GEN_MEDIA_CONNECT_STATUS    0x00010114
#define OID_GEN_MAXIMUM_SEND_PACKETS    0x00010115
#define OID_GEN_VENDOR_DRIVER_VERSION   0x00010116
#define OID_GEN_XMIT_OK                 0x00020101
#define OID_GEN_RCV_OK                  0x00020102
#define OID_GEN_XMIT_ERROR              0x00020103
#define OID_GEN_RCV_ERROR               0x00020104
#define OID_GEN_RCV_NO_BUFFER           0x00020105
#define OID_802_3_PERMANENT_ADDRESS     0x01010101
#define OID_802_3_CURRENT_ADDRESS       0x01010102
#define OID_802_3_MULTICAST_LIST        0x01010103
#define OID_802_3_MAXIMUM_LIST_SIZE     0x01010104
#define OID_802_3_RCV_ERROR_ALIGNMENT   0x01020101
#define OID_802_3_XMIT_ONE_COLLISION    0x01020102
#define OID_802_3_XMIT_MORE_COLLISIONS  0x01020103
#define OID_PNP_CAPABILITIES            0xFD010100
#define OID_PNP_SET_POWER               0xFD010101
#define OID_PNP_QUERY_POWER             0xFD010102

/* ---- resources (NdisMQueryAdapterResources) --------------------------- */

#define CmResourceTypeNull       0
#define CmResourceTypePort       1
#define CmResourceTypeInterrupt  2
#define CmResourceTypeMemory     3
#define CmResourceTypeDma        4

/* NT's CM_* resource structures are packed to 4 bytes (LARGE_INTEGER at
 * offset 4 of the union) */
#pragma pack(push, 4)
typedef struct _CM_PARTIAL_RESOURCE_DESCRIPTOR {
    UCHAR Type;
    UCHAR ShareDisposition;
    USHORT Flags;
    union {
        struct {
            NDIS_PHYSICAL_ADDRESS Start;
            ULONG Length;
        } Generic, Port, Memory;
        struct {
            ULONG Level;
            ULONG Vector;
            ULONG Affinity;
        } Interrupt;
        struct {
            ULONG Channel;
            ULONG Port;
            ULONG Reserved1;
        } Dma;
    } u;
} CM_PARTIAL_RESOURCE_DESCRIPTOR, *PCM_PARTIAL_RESOURCE_DESCRIPTOR;

typedef struct _CM_PARTIAL_RESOURCE_LIST {
    USHORT Version;
    USHORT Revision;
    ULONG Count;
    CM_PARTIAL_RESOURCE_DESCRIPTOR PartialDescriptors[1];
} CM_PARTIAL_RESOURCE_LIST, NDIS_RESOURCE_LIST, *PNDIS_RESOURCE_LIST;
#pragma pack(pop)

/* ---- configuration (NdisReadConfiguration) ---------------------------- */

typedef struct _BINARY_DATA {
    USHORT Length;
    PVOID Buffer;
} BINARY_DATA;

typedef struct _NDIS_CONFIGURATION_PARAMETER {
    NDIS_PARAMETER_TYPE ParameterType;
    union {
        ULONG IntegerData;
        NDIS_STRING StringData;
        BINARY_DATA BinaryData;
    } ParameterData;
} NDIS_CONFIGURATION_PARAMETER, *PNDIS_CONFIGURATION_PARAMETER;

/* ---- packets and buffers ---------------------------------------------- */

/* NDIS_PACKET is opaque: the driver reaches it only through exported
 * functions (NdisGetFirstBufferFromPacket). */
typedef struct _NDIS_PACKET NDIS_PACKET, *PNDIS_PACKET, **PPNDIS_PACKET;

/* NDIS_BUFFER: only its first field, the link to the next buffer of a
 * packet, which NdisGetNextBuffer (a macro, not exported) reads. On NT it
 * is MDL.Next at offset 0, and at offset 0 on Windows 98 SE too
 * (docs/windows98-ndis.md "Calls and structures"). */
typedef struct _NDIS_BUFFER {
    struct _NDIS_BUFFER *Next;
} NDIS_BUFFER, *PNDIS_BUFFER;

#define NdisGetNextBuffer(cur, next) (*(next) = (cur)->Next)

/* ---- interrupt and timer: NDIS's storage, opaque to the driver -------- */

/* NT's NDIS_MINIPORT_INTERRUPT is 80 bytes and NDIS_MINIPORT_TIMER 88
 * (MinGW's ndis.h); 256 leaves room for a Windows 98 NDIS.VXD that keeps
 * more. The driver allocates them and never reads them. */
#define E1K_NDIS_OPAQUE_SIZE 256

typedef struct _NDIS_MINIPORT_INTERRUPT {
    unsigned char opaque[E1K_NDIS_OPAQUE_SIZE];
} __attribute__((aligned(8))) NDIS_MINIPORT_INTERRUPT, *PNDIS_MINIPORT_INTERRUPT;

typedef struct _NDIS_MINIPORT_TIMER {
    unsigned char opaque[E1K_NDIS_OPAQUE_SIZE];
} __attribute__((aligned(8))) NDIS_MINIPORT_TIMER, *PNDIS_MINIPORT_TIMER;

typedef VOID (NTAPI *PNDIS_TIMER_FUNCTION)(PVOID SystemSpecific1,
                                           PVOID FunctionContext,
                                           PVOID SystemSpecific2,
                                           PVOID SystemSpecific3);

typedef VOID (NTAPI *ADAPTER_SHUTDOWN_HANDLER)(PVOID ShutdownContext);

/* NdisMSynchronizeWithInterrupt's function (NT's KSYNCHRONIZE_ROUTINE) */
typedef BOOLEAN (NTAPI *PSYNCHRONIZE_ROUTINE)(PVOID SynchronizeContext);

/* ---- the miniport's characteristics (NDIS 5.0) ------------------------ */

typedef BOOLEAN (NTAPI *W_CHECK_FOR_HANG_HANDLER)(NDIS_HANDLE MiniportAdapterContext);
typedef VOID (NTAPI *W_DISABLE_INTERRUPT_HANDLER)(NDIS_HANDLE MiniportAdapterContext);
typedef VOID (NTAPI *W_ENABLE_INTERRUPT_HANDLER)(NDIS_HANDLE MiniportAdapterContext);
typedef VOID (NTAPI *W_HALT_HANDLER)(NDIS_HANDLE MiniportAdapterContext);
typedef VOID (NTAPI *W_HANDLE_INTERRUPT_HANDLER)(NDIS_HANDLE MiniportAdapterContext);
typedef NDIS_STATUS (NTAPI *W_INITIALIZE_HANDLER)(PNDIS_STATUS OpenErrorStatus,
                                                  PUINT SelectedMediumIndex,
                                                  PNDIS_MEDIUM MediumArray,
                                                  UINT MediumArraySize,
                                                  NDIS_HANDLE MiniportAdapterHandle,
                                                  NDIS_HANDLE WrapperConfigurationContext);
typedef VOID (NTAPI *W_ISR_HANDLER)(PBOOLEAN InterruptRecognized,
                                    PBOOLEAN QueueMiniportHandleInterrupt,
                                    NDIS_HANDLE MiniportAdapterContext);
typedef NDIS_STATUS (NTAPI *W_QUERY_INFORMATION_HANDLER)(NDIS_HANDLE MiniportAdapterContext,
                                                         NDIS_OID Oid,
                                                         PVOID InformationBuffer,
                                                         ULONG InformationBufferLength,
                                                         PULONG BytesWritten,
                                                         PULONG BytesNeeded);
typedef NDIS_STATUS (NTAPI *W_RECONFIGURE_HANDLER)(PNDIS_STATUS OpenErrorStatus,
                                                   NDIS_HANDLE MiniportAdapterContext,
                                                   NDIS_HANDLE WrapperConfigurationContext);
typedef NDIS_STATUS (NTAPI *W_RESET_HANDLER)(PBOOLEAN AddressingReset,
                                             NDIS_HANDLE MiniportAdapterContext);
typedef NDIS_STATUS (NTAPI *W_SEND_HANDLER)(NDIS_HANDLE MiniportAdapterContext,
                                            PNDIS_PACKET Packet, UINT Flags);
typedef NDIS_STATUS (NTAPI *W_SET_INFORMATION_HANDLER)(NDIS_HANDLE MiniportAdapterContext,
                                                       NDIS_OID Oid,
                                                       PVOID InformationBuffer,
                                                       ULONG InformationBufferLength,
                                                       PULONG BytesRead,
                                                       PULONG BytesNeeded);
typedef NDIS_STATUS (NTAPI *W_TRANSFER_DATA_HANDLER)(PNDIS_PACKET Packet,
                                                     PUINT BytesTransferred,
                                                     NDIS_HANDLE MiniportAdapterContext,
                                                     NDIS_HANDLE MiniportReceiveContext,
                                                     UINT ByteOffset,
                                                     UINT BytesToTransfer);
typedef VOID (NTAPI *W_RETURN_PACKET_HANDLER)(NDIS_HANDLE MiniportAdapterContext,
                                              PNDIS_PACKET Packet);
typedef VOID (NTAPI *W_SEND_PACKETS_HANDLER)(NDIS_HANDLE MiniportAdapterContext,
                                             PPNDIS_PACKET PacketArray,
                                             UINT NumberOfPackets);
typedef VOID (NTAPI *W_ALLOCATE_COMPLETE_HANDLER)(NDIS_HANDLE MiniportAdapterContext,
                                                  PVOID VirtualAddress,
                                                  PNDIS_PHYSICAL_ADDRESS PhysicalAddress,
                                                  ULONG Length, PVOID Context);

/* NDIS50_MINIPORT_CHARACTERISTICS, flattened: the 3.0 part, the 4.0
 * additions, then the six connection-oriented handlers of 5.0, which an
 * Ethernet miniport leaves NULL. 96 bytes. */
typedef struct _NDIS_MINIPORT_CHARACTERISTICS {
    UCHAR MajorNdisVersion;
    UCHAR MinorNdisVersion;
    UINT Reserved;
    W_CHECK_FOR_HANG_HANDLER CheckForHangHandler;
    W_DISABLE_INTERRUPT_HANDLER DisableInterruptHandler;
    W_ENABLE_INTERRUPT_HANDLER EnableInterruptHandler;
    W_HALT_HANDLER HaltHandler;
    W_HANDLE_INTERRUPT_HANDLER HandleInterruptHandler;
    W_INITIALIZE_HANDLER InitializeHandler;
    W_ISR_HANDLER ISRHandler;
    W_QUERY_INFORMATION_HANDLER QueryInformationHandler;
    W_RECONFIGURE_HANDLER ReconfigureHandler;
    W_RESET_HANDLER ResetHandler;
    W_SEND_HANDLER SendHandler;
    W_SET_INFORMATION_HANDLER SetInformationHandler;
    W_TRANSFER_DATA_HANDLER TransferDataHandler;
    /* NDIS 4.0 */
    W_RETURN_PACKET_HANDLER ReturnPacketHandler;
    W_SEND_PACKETS_HANDLER SendPacketsHandler;
    W_ALLOCATE_COMPLETE_HANDLER AllocateCompleteHandler;
    /* NDIS 5.0, connection-oriented */
    PVOID CoCreateVcHandler;
    PVOID CoDeleteVcHandler;
    PVOID CoActivateVcHandler;
    PVOID CoDeactivateVcHandler;
    PVOID CoSendPacketsHandler;
    PVOID CoRequestHandler;
} NDIS_MINIPORT_CHARACTERISTICS, *PNDIS_MINIPORT_CHARACTERISTICS;

_Static_assert(sizeof(NDIS_MINIPORT_CHARACTERISTICS) == 96,
               "NDIS50_MINIPORT_CHARACTERISTICS is 96 bytes");
_Static_assert(sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR) == 16,
               "CM_PARTIAL_RESOURCE_DESCRIPTOR is 16 bytes");
_Static_assert(sizeof(NDIS_CONFIGURATION_PARAMETER) == 12,
               "NDIS_CONFIGURATION_PARAMETER is 12 bytes");
_Static_assert(sizeof(NDIS_PHYSICAL_ADDRESS) == 8,
               "NDIS_PHYSICAL_ADDRESS is 8 bytes");

/* ---- NDIS_MINIPORT_BLOCK: the three fields NdisMEthIndicateReceive reads
 *
 * NdisMEthIndicateReceive and NdisMEthIndicateReceiveComplete are macros in
 * the NT DDK that call Block->EthRxIndicateHandler(Block->EthDB, ...) and
 * Block->EthRxCompleteHandler(Block->EthDB); Windows 98 SE exports no
 * function of either name, but exports the filter functions those
 * handlers point to on NT (EthFilterDprIndicateReceive, ...Complete). The
 * driver calls the exported functions with Block->EthDB, after checking
 * once that Block->EthRxIndicateHandler is the imported
 * EthFilterDprIndicateReceive (ndis/design.md "Receive indication").
 * Offsets: NT's NDIS 5.0 layout as in MinGW's ndis.h, checked by
 * ndis/tests/xcheck.py; Windows 98 SE's NDIS.VXD uses the same
 * (docs/windows98-ndis.md "The miniport block").
 */
#define E1K_MB_ETH_DB                0x0D8
#define E1K_MB_ETH_RX_INDICATE       0x164
#define E1K_MB_ETH_RX_COMPLETE       0x170

static __inline__ PVOID e1k_mb_field(NDIS_HANDLE block, unsigned offset)
{
    return *(PVOID volatile *)((PUCHAR)block + offset);
}

/* ---- the C library functions NDIS's memory macros map to -------------- */

/* NdisMoveMemory and NdisZeroMemory are macros for RtlCopyMemory and
 * RtlZeroMemory (ntoskrnl); ours go to ndis/crt.c. */
void *memcpy(void *dst, const void *src, unsigned n);
void *memset(void *dst, int c, unsigned n);
#define NdisMoveMemory(d, s, n) memcpy((d), (s), (n))
#define NdisZeroMemory(d, n) memset((d), 0, (n))

/* ---- NDIS.SYS functions ----------------------------------------------- */

/* driver and adapter registration */
NDISAPI VOID NdisInitializeWrapper(PNDIS_HANDLE NdisWrapperHandle,
                                   PVOID SystemSpecific1, PVOID SystemSpecific2,
                                   PVOID SystemSpecific3);
/* NdisMInitializeWrapper is the NT DDK's macro for NdisInitializeWrapper */
#define NdisMInitializeWrapper(h, s1, s2, s3) NdisInitializeWrapper((h), (s1), (s2), (s3))
NDISAPI VOID NdisTerminateWrapper(NDIS_HANDLE NdisWrapperHandle, PVOID SystemSpecific);
NDISAPI NDIS_STATUS NdisMRegisterMiniport(NDIS_HANDLE NdisWrapperHandle,
                                          PNDIS_MINIPORT_CHARACTERISTICS MiniportCharacteristics,
                                          UINT CharacteristicsLength);
NDISAPI VOID NdisMSetAttributesEx(NDIS_HANDLE MiniportAdapterHandle,
                                  NDIS_HANDLE MiniportAdapterContext,
                                  UINT CheckForHangTimeInSeconds, ULONG AttributeFlags,
                                  NDIS_INTERFACE_TYPE AdapterType);
NDISAPI VOID NdisMRegisterAdapterShutdownHandler(NDIS_HANDLE MiniportHandle,
                                                 PVOID ShutdownContext,
                                                 ADAPTER_SHUTDOWN_HANDLER ShutdownHandler);
NDISAPI VOID NdisMDeregisterAdapterShutdownHandler(NDIS_HANDLE MiniportHandle);

/* memory */
NDISAPI NDIS_STATUS NdisAllocateMemory(PVOID *VirtualAddress, UINT Length,
                                       UINT MemoryFlags,
                                       NDIS_PHYSICAL_ADDRESS HighestAcceptableAddress);
NDISAPI NDIS_STATUS NdisAllocateMemoryWithTag(PVOID *VirtualAddress, UINT Length, ULONG Tag);
NDISAPI VOID NdisFreeMemory(PVOID VirtualAddress, UINT Length, UINT MemoryFlags);
NDISAPI VOID NdisMAllocateSharedMemory(NDIS_HANDLE MiniportAdapterHandle, ULONG Length,
                                       BOOLEAN Cached, PVOID *VirtualAddress,
                                       PNDIS_PHYSICAL_ADDRESS PhysicalAddress);
/* the DMA adapter of a bus master (NT needs it before shared memory;
 * Windows 98 SE: docs/windows98-ndis.md "DMA memory") */
NDISAPI NDIS_STATUS NdisMAllocateMapRegisters(NDIS_HANDLE MiniportAdapterHandle,
                                              UINT DmaChannel, NDIS_DMA_SIZE DmaSize,
                                              ULONG PhysicalMapRegistersNeeded,
                                              ULONG MaximumPhysicalMapping);
NDISAPI VOID NdisMFreeMapRegisters(NDIS_HANDLE MiniportAdapterHandle);
NDISAPI VOID NdisMFreeSharedMemory(NDIS_HANDLE MiniportAdapterHandle, ULONG Length,
                                   BOOLEAN Cached, PVOID VirtualAddress,
                                   NDIS_PHYSICAL_ADDRESS PhysicalAddress);

/* resources and bus access */
NDISAPI VOID NdisMQueryAdapterResources(PNDIS_STATUS Status,
                                        NDIS_HANDLE WrapperConfigurationContext,
                                        PNDIS_RESOURCE_LIST ResourceList, PUINT BufferSize);
NDISAPI ULONG NdisReadPciSlotInformation(NDIS_HANDLE NdisAdapterHandle, ULONG SlotNumber,
                                         ULONG Offset, PVOID Buffer, ULONG Length);
NDISAPI ULONG NdisWritePciSlotInformation(NDIS_HANDLE NdisAdapterHandle, ULONG SlotNumber,
                                          ULONG Offset, PVOID Buffer, ULONG Length);
NDISAPI NDIS_STATUS NdisMMapIoSpace(PVOID *VirtualAddress, NDIS_HANDLE MiniportAdapterHandle,
                                    NDIS_PHYSICAL_ADDRESS PhysicalAddress, UINT Length);
NDISAPI VOID NdisMUnmapIoSpace(NDIS_HANDLE MiniportAdapterHandle, PVOID VirtualAddress,
                               UINT Length);

/* interrupt */
NDISAPI NDIS_STATUS NdisMRegisterInterrupt(PNDIS_MINIPORT_INTERRUPT Interrupt,
                                           NDIS_HANDLE MiniportAdapterHandle,
                                           UINT InterruptVector, UINT InterruptLevel,
                                           BOOLEAN RequestIsr, BOOLEAN SharedInterrupt,
                                           NDIS_INTERRUPT_MODE InterruptMode);
NDISAPI VOID NdisMDeregisterInterrupt(PNDIS_MINIPORT_INTERRUPT Interrupt);
NDISAPI BOOLEAN NdisMSynchronizeWithInterrupt(PNDIS_MINIPORT_INTERRUPT Interrupt,
                                              PSYNCHRONIZE_ROUTINE SynchronizeFunction,
                                              PVOID SynchronizeContext);

/* timers and time */
NDISAPI VOID NdisMInitializeTimer(PNDIS_MINIPORT_TIMER Timer,
                                  NDIS_HANDLE MiniportAdapterHandle,
                                  PNDIS_TIMER_FUNCTION TimerFunction, PVOID FunctionContext);
/* NDIS declares NdisSetTimer with a PNDIS_TIMER; NT's NdisMSetTimer macro
 * passes the miniport timer cast to it */
NDISAPI VOID NdisSetTimer(PNDIS_MINIPORT_TIMER Timer, UINT MillisecondsToDelay);
#define NdisMSetTimer(t, ms) NdisSetTimer((t), (ms))
NDISAPI VOID NdisMSetPeriodicTimer(PNDIS_MINIPORT_TIMER Timer, UINT MillisecondPeriod);
NDISAPI VOID NdisMCancelTimer(PNDIS_MINIPORT_TIMER Timer, PBOOLEAN TimerCancelled);
NDISAPI VOID NdisMSleep(ULONG MicrosecondsToSleep);
NDISAPI VOID NdisGetCurrentSystemTime(PLARGE_INTEGER SystemTime);
NDISAPI VOID NdisGetSystemUpTime(PULONG SystemUpTime);

/* configuration */
NDISAPI VOID NdisOpenConfiguration(PNDIS_STATUS Status, PNDIS_HANDLE ConfigurationHandle,
                                   NDIS_HANDLE WrapperConfigurationContext);
NDISAPI VOID NdisReadConfiguration(PNDIS_STATUS Status,
                                   PNDIS_CONFIGURATION_PARAMETER *ParameterValue,
                                   NDIS_HANDLE ConfigurationHandle, PNDIS_STRING Keyword,
                                   NDIS_PARAMETER_TYPE ParameterType);
NDISAPI VOID NdisWriteConfiguration(PNDIS_STATUS Status, NDIS_HANDLE ConfigurationHandle,
                                    PNDIS_STRING Keyword,
                                    PNDIS_CONFIGURATION_PARAMETER ParameterValue);
NDISAPI VOID NdisCloseConfiguration(NDIS_HANDLE ConfigurationHandle);
NDISAPI VOID NdisReadNetworkAddress(PNDIS_STATUS Status, PVOID *NetworkAddress,
                                    PUINT NetworkAddressLength,
                                    NDIS_HANDLE ConfigurationHandle);

/* packets and buffers (NT: macros over the MDL; Windows 98: functions) */
NDISAPI VOID NdisQueryBuffer(PNDIS_BUFFER Buffer, PVOID *VirtualAddress, PUINT Length);
NDISAPI VOID NdisQueryBufferOffset(PNDIS_BUFFER Buffer, PUINT Offset, PUINT Length);
NDISAPI VOID NdisGetFirstBufferFromPacket(PNDIS_PACKET Packet, PNDIS_BUFFER *FirstBuffer,
                                          PVOID *FirstBufferVA, PUINT FirstBufferLength,
                                          PUINT TotalBufferLength);

/* completions and indications (NT: macros through NDIS_MINIPORT_BLOCK) */
NDISAPI VOID NdisMSendComplete(NDIS_HANDLE MiniportAdapterHandle, PNDIS_PACKET Packet,
                               NDIS_STATUS Status);
NDISAPI VOID NdisMSendResourcesAvailable(NDIS_HANDLE MiniportAdapterHandle);
NDISAPI VOID NdisMTransferDataComplete(NDIS_HANDLE MiniportAdapterHandle,
                                       PNDIS_PACKET Packet, NDIS_STATUS Status,
                                       UINT BytesTransferred);
NDISAPI VOID NdisMResetComplete(NDIS_HANDLE MiniportAdapterHandle, NDIS_STATUS Status,
                                BOOLEAN AddressingReset);
NDISAPI VOID NdisMQueryInformationComplete(NDIS_HANDLE MiniportAdapterHandle,
                                           NDIS_STATUS Status);
NDISAPI VOID NdisMSetInformationComplete(NDIS_HANDLE MiniportAdapterHandle,
                                         NDIS_STATUS Status);
NDISAPI VOID NdisMIndicateStatus(NDIS_HANDLE MiniportAdapterHandle, NDIS_STATUS GeneralStatus,
                                 PVOID StatusBuffer, UINT StatusBufferSize);
NDISAPI VOID NdisMIndicateStatusComplete(NDIS_HANDLE MiniportAdapterHandle);

/* the Ethernet filter's receive entry points; the driver passes the
 * block's EthDB (see E1K_MB_ETH_DB above) */
NDISAPI VOID EthFilterDprIndicateReceive(PVOID Filter, NDIS_HANDLE MacReceiveContext,
                                         PCHAR Address, PVOID HeaderBuffer,
                                         UINT HeaderBufferSize, PVOID LookaheadBuffer,
                                         UINT LookaheadBufferSize, UINT PacketSize);
NDISAPI VOID EthFilterDprIndicateReceiveComplete(PVOID Filter);

/* NdisWriteErrorLogEntry is __cdecl and variadic; libndis.a names its
 * import slot with an @0 suffix, which a C declaration cannot produce, so
 * the slot is declared directly. */
extern VOID (__cdecl *const e1k_imp_NdisWriteErrorLogEntry)(NDIS_HANDLE NdisAdapterHandle,
                                                            NDIS_ERROR_CODE ErrorCode,
                                                            ULONG NumberOfErrorValues, ...)
    __asm__("__imp__NdisWriteErrorLogEntry@0");
#define NdisWriteErrorLogEntry (*e1k_imp_NdisWriteErrorLogEntry)

#endif
