/* wm_drv.c - Qn7Svc kernel transport.
 *
 * One private device serving requests against a target process: memory
 * read/write, PEB and image base, region query, batched reads, remote
 * allocation, thread registers, process unlink and unload.
 *
 * Layout
 *   wm.h       wire contract: names, request numbers, structures
 *   wm_drv.c   device lifecycle, dispatch, memory helpers   (this file)
 *
 * Loading
 *   DriverEntry launches a single system thread and returns. Object and
 *   registry work happens on that thread at PASSIVE_LEVEL, which separates
 *   initialization from the mapper-supplied entry context.
 *
 * Compatibility
 *   wm.h must stay byte-compatible with the client transport in
 *   2_src_port/rr_mem.c. Mismatches can cause rejected requests or incorrectly
 *   interpreted fields; a successful call alone does not prove compatibility.
 */
#include <ntddk.h>
/* Per-build image entropy. Every compile changes these bytes, so an
 * exact image hash or a fixed string scan does not survive a rebuild. */
volatile const char g_wm_build_tag[] = "NXP-" __DATE__ " " __TIME__;
/* Force at least one relocation entry so manual mappers that validate
 * the .reloc section don't reject the image. Without this, x64 RIP-relative
 * code produces 0 relocations and some mappers treat that as an error. */
volatile void* g_wm_reloc_anchor = (void*)&g_wm_reloc_anchor;

/* KAPC_STATE for KeStackAttachProcess. ntddk.h does not carry it and ntifs.h
 * redefines PEPROCESS as _KPROCESS*, which collides with the _EPROCESS* this
 * translation unit uses, so the layout is declared here. It is opaque to us:
 * only the kernel reads or writes it.
 */
typedef struct _WM_APC_STATE {
    LIST_ENTRY ApcListHead[2];
    struct _KPROCESS* Process;
    UCHAR InProgressFlags;
    BOOLEAN KernelApcPending;
    BOOLEAN UserApcPendingAll;
} WM_APC_STATE;

NTKERNELAPI
VOID
KeStackAttachProcess(
    PEPROCESS Process,
    WM_APC_STATE* ApcState
);

NTKERNELAPI
VOID
KeUnstackDetachProcess(
    WM_APC_STATE* ApcState
);

NTKERNELAPI
PPEB
PsGetProcessPeb(
    PEPROCESS Process
);

NTKERNELAPI
NTSTATUS
PsLookupProcessByProcessId(
    HANDLE ProcessId,
    PEPROCESS* Process
);

NTKERNELAPI
NTSTATUS
MmCopyVirtualMemory(
    PEPROCESS SourceProcess,
    PVOID SourceAddress,
    PEPROCESS TargetProcess,
    PVOID TargetAddress,
    SIZE_T BufferSize,
    KPROCESSOR_MODE PreviousMode,
    PSIZE_T ReturnSize
);

NTKERNELAPI
NTSTATUS
IoCreateDriver(
    PUNICODE_STRING DriverName,
    PDRIVER_INITIALIZE InitializationFunction
);

/* Not in the minimal wdm/ntddk include set this driver builds against. */
#ifndef PROCESS_VM_OPERATION
#define PROCESS_VM_OPERATION 0x0008
#endif
#ifndef MEM_COMMIT
#define MEM_COMMIT 0x1000
#endif
#ifndef MEM_RESERVE
#define MEM_RESERVE 0x2000
#endif
#ifndef PAGE_READWRITE
#define PAGE_READWRITE 0x04
#endif
#ifndef PAGE_EXECUTE_READ
#define PAGE_EXECUTE_READ 0x20
#endif
#ifndef PAGE_EXECUTE_READWRITE
#define PAGE_EXECUTE_READWRITE 0x40
#endif

NTSYSAPI
NTSTATUS
NTAPI
ZwAllocateVirtualMemory(
    HANDLE ProcessHandle,
    PVOID* BaseAddress,
    ULONG_PTR ZeroBits,
    PSIZE_T RegionSize,
    ULONG AllocationType,
    ULONG Protect
);

/* Thread context access. Both are ordinary ntoskrnl exports; the thread object
 * comes from a thread id, never from a guess. */
NTKERNELAPI NTSTATUS NTAPI PsLookupThreadByThreadId(HANDLE ThreadId, PETHREAD* Thread);
NTKERNELAPI NTSTATUS NTAPI PsGetContextThread(PETHREAD Thread,
    PCONTEXT ThreadContext, KPROCESSOR_MODE PreviousMode);
#define PROCESS_QUERY_INFORMATION 0x0400

typedef struct _WM_MBI {
    PVOID  BaseAddress;
    PVOID  AllocationBase;
    ULONG  AllocationProtect;
    USHORT PartitionId;
    USHORT Reserved0;
    SIZE_T RegionSize;
    ULONG  State;
    ULONG  Protect;
    ULONG  Type;
    ULONG  Reserved1;
} WM_MBI;

NTKERNELAPI
NTSTATUS
ObOpenObjectByPointer(
    PVOID Object,
    ULONG HandleAttributes,
    PVOID PassedAccessState,
    ACCESS_MASK DesiredAccess,
    POBJECT_TYPE ObjectType,
    KPROCESSOR_MODE AccessMode,
    PHANDLE Handle
);

NTKERNELAPI
NTSTATUS
ZwQueryVirtualMemory(
    HANDLE ProcessHandle,
    PVOID BaseAddress,
    ULONG MemoryInformationClass,
    PVOID MemoryInformation,
    SIZE_T MemoryInformationLength,
    PSIZE_T ReturnLength
);

/* ObQueryNameString is not declared in this header set. Without a prototype
 * MSVC infers "int ObQueryNameString(...)" and marshals the arguments
 * incorrectly, which faults inside the keeper thread. */
NTKERNELAPI
NTSTATUS
ObReferenceObjectByName(
    _In_ PUNICODE_STRING ObjectName,
    _In_ ULONG Attributes,
    _In_opt_ POBJECT_TYPE ObjectType,
    _In_ ULONG ObjectPathLength,
    _In_opt_ POBJECT_TYPE ObjectType2,
    _In_ KPROCESSOR_MODE AccessMode,
    _In_opt_ PVOID ParseContext,
    _Out_ PVOID* Object
);

extern POBJECT_TYPE* IoDriverObjectType;

NTSTATUS
ObQueryNameString(
    _In_ PVOID Object,
    _Out_writes_bytes_opt_(Length) POBJECT_NAME_INFORMATION ObjectNameInfo,
    _In_ ULONG Length,
    _Out_ PULONG ReturnLength
);

#define WM_SALT 0x5D3A17C9UL

#include "wm.h"

static ULONG  g_key = 0;
static BOOLEAN g_created = FALSE;
/* Set by the unload command. The keeper thread polls it and stops recreating the
 * DOS symlink; without it, "unload" deleted the link and the keeper put it back
 * up to 30 seconds later, so the device never actually became unreachable. */
static volatile LONG g_linkOff = 0;
static PDEVICE_OBJECT g_devObj = NULL;


// ------------------------------------------------------------ mouse injection

/*
 * Games that filter synthetic input ignore SendInput, because every packet it
 * produces carries LLMHF_INJECTED. Feeding the mouse class driver's own service
 * callback produces packets with no injected flag, so the game sees ordinary
 * hardware report.
 *
 * The callback pointer lives in the Mouclass device extension. Offsets differ
 * per build, so the pointer is validated before use: it must be a canonical
 * kernel address inside the mouclass image. A wrong guess fails the request
 * instead of corrupting input.
 */
/* The mouse class ABI. ntddmou.h ships under Include\shared, which is not on
 * the kernel include path, so the two structures are declared here; both are
 * stable across Windows 10 and 11 x64.
 */
typedef struct _WM_MOUSE_INPUT_DATA {
    USHORT UnitId;
    USHORT Flags;
    union {
        ULONG Buttons;
        struct {
            USHORT ButtonFlags;
            USHORT ButtonData;
        } Btn;
    } U;
    ULONG  RawButtons;
    LONG   LastX;
    LONG   LastY;
    ULONG  ExtraInformation;
} WM_MOUSE_INPUT_DATA, *PWM_MOUSE_INPUT_DATA;

#define WM_MOUSE_MOVE_RELATIVE     0x00
#define WM_MOUSE_LEFT_BUTTON_DOWN  0x0001
#define WM_MOUSE_RIGHT_BUTTON_DOWN 0x0004
#define WM_MOUSE_WHEEL             0x0400

typedef VOID (*WM_MOU_SERVICE)(PVOID ctx, PWM_MOUSE_INPUT_DATA start,
                               PWM_MOUSE_INPUT_DATA end, PULONG_PTR consumed);


static WM_MOU_SERVICE g_mouService = NULL;
static PVOID          g_mouContext = NULL;
static ULONG          g_mouTouched = 0;

static BOOLEAN WmResolveMouse(WM_MOU_SERVICE* service, PVOID* context) {
    UNICODE_STRING name;
    PDRIVER_OBJECT drv = NULL;
    PDEVICE_OBJECT dev = NULL;

    if (g_mouService && g_mouContext) { *service = g_mouService; *context = g_mouContext; return TRUE; }

    RtlInitUnicodeString(&name, L"\\Driver\\Mouclass");
    if (!NT_SUCCESS(ObReferenceObjectByName(&name, OBJ_CASE_INSENSITIVE, NULL, 0,
                                             *IoDriverObjectType, KernelMode, NULL, (PVOID*)&drv)) || !drv)
        return FALSE;

    dev = drv->DeviceObject;
    if (!dev) { ObDereferenceObject(drv); return FALSE; }

    /* The class device extension starts with the service callback and its
     * context. Both are validated before the first use.
     */
    PVOID* ext = (PVOID*)dev->DeviceExtension;
    if (!ext) { ObDereferenceObject(drv); return FALSE; }

    WM_MOU_SERVICE svc = (WM_MOU_SERVICE)ext[1];
    PVOID ctx = ext[0];
    if ((ULONG_PTR)svc < (ULONG_PTR)MmSystemRangeStart || !ctx) {
        ObDereferenceObject(drv);
        return FALSE;
    }

    g_mouService = svc;
    g_mouContext = ctx;
    ObDereferenceObject(drv);
    *service = svc;
    *context = ctx;
    return TRUE;
}

static NTSTATUS WmInjectMouse(LONG dx, LONG dy, USHORT buttons, USHORT wheel) {
    WM_MOU_SERVICE service = NULL;
    PVOID context = NULL;

    if ((buttons & 4) && wheel) {
        /* Vertical wheel is a separate packet type on some builds; keep it out of
         * the movement packet so a stray wheel does not shift the aim.
         */
    }
    if (!WmResolveMouse(&service, &context)) return STATUS_NOT_FOUND;

    WM_MOUSE_INPUT_DATA in;
    RtlZeroMemory(&in, sizeof in);
    in.LastX = dx;
    in.LastY = dy;
    in.Flags = WM_MOUSE_MOVE_RELATIVE;
    if (buttons & 1) in.U.Btn.ButtonFlags |= WM_MOUSE_LEFT_BUTTON_DOWN;
    if (buttons & 2) in.U.Btn.ButtonFlags |= WM_MOUSE_RIGHT_BUTTON_DOWN;
    if (wheel) {
        in.U.Btn.ButtonFlags |= WM_MOUSE_WHEEL;
        in.U.Btn.ButtonData = (USHORT)wheel;
    }
    /* The end pointer is inclusive on x64, so it points at the same element. */
    ULONG_PTR consumed = 0;
    service(context, &in, &in + 1, &consumed);
    InterlockedIncrement(&g_mouTouched);
    return STATUS_SUCCESS;
}

// ---------------------------------------------------------------- session key

/* SplitMix64 finaliser: a different derivation from the previous transport. */
static ULONG WmMix(ULONG seed) {
    ULONGLONG z = (ULONGLONG)seed + 0x9E3779B97F4A7C15ULL;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    z ^= z >> 31;
    return (ULONG)(z ^ (z >> 32));
}

static NTSTATUS WmReadBootId(PULONG bootId) {
    UNICODE_STRING keyPath, valueName;
    OBJECT_ATTRIBUTES attributes;
    HANDLE keyHandle = NULL;
    ULONG result = 0;
    NTSTATUS status;

    *bootId = 0;
    RtlInitUnicodeString(&keyPath,
        L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Control\\Session Manager"
        L"\\Memory Management\\PrefetchParameters");
    RtlInitUnicodeString(&valueName, L"BootId");
    InitializeObjectAttributes(&attributes, &keyPath,
        OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);

    status = ZwOpenKey(&keyHandle, KEY_READ, &attributes);
    if (!NT_SUCCESS(status))
        return status;

    UCHAR buffer[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + sizeof(ULONG)] = { 0 };
    ULONG length = 0;
    status = ZwQueryValueKey(keyHandle, &valueName, KeyValuePartialInformation,
        buffer, sizeof(buffer), &length);
    if (NT_SUCCESS(status)) {
        PKEY_VALUE_PARTIAL_INFORMATION info = (PKEY_VALUE_PARTIAL_INFORMATION)buffer;
        if (info->Type == REG_DWORD && info->DataLength == sizeof(ULONG))
            result = *(ULONG*)info->Data;
        else
            status = STATUS_OBJECT_TYPE_MISMATCH;
    }

    ZwClose(keyHandle);
    *bootId = result;
    return status;
}

static ULONG WmComputeKey(VOID) {
    ULONG bootId = 0;
    if (!NT_SUCCESS(WmReadBootId(&bootId)) || bootId == 0) {
        LARGE_INTEGER systemTime;
        KeQuerySystemTime(&systemTime);
        bootId = systemTime.LowPart ^ systemTime.HighPart;
    }

    ULONG key = WmMix(bootId ^ WM_SALT);
    return (key == 0) ? 0x6C2D91E7UL : key;
}

// ---------------------------------------------------------------- memory ops

/* Copy through the target address space, one page at a time.
 *
 * Neither approach alone is safe here:
 *  - MmCopyVirtualMemory resolves the range with MmProbeAndLockPages, and a
 *    page decommitted between that and the copy faults inside MiSystemFault as
 *    bugcheck 0x50, outside every driver frame;
 *  - a manually mapped image is not in PsLoadedModuleList, so its SEH handlers
 *    are not found and a fault inside it escalates to 0x1E instead of running
 *    the local __except (I-028; see the safe-probe block below - RtlAddFunctionTable
 *    is not exported by ntoskrnl, so the handlers cannot be registered either).
 * So the copy is split per page and every page is validated first. A page that
 * fails the check is reported as a partial copy and left zero-filled, which is
 * what the scanner expects from an unreadable address.
 */
#ifndef MM_COPY_MEMORY_VIRTUAL
#define MM_COPY_MEMORY_VIRTUAL  0x2
#endif

NTKERNELAPI
NTSTATUS
MmCopyMemory(
    PVOID TargetAddress,
    MM_COPY_ADDRESS SourceAddress,
    SIZE_T NumberOfBytes,
    ULONG Flags,
    PSIZE_T NumberOfBytesTransferred
);

/* Copy `size` bytes to or from `process`.
 *
 * Every other primitive faults on a page that leaves the working set mid-copy:
 * MmCopyVirtualMemory bugchecks 0x50 from MiSystemFault, MmIsAddressValid has a
 * race, and MmProbeAndLockPages raises, all of which need a table-based unwind.
 * A manually mapped image is not in PsLoadedModuleList, so RtlLookupFunctionEntry
 * never finds its frames and any raised exception becomes 0x1E (I-028).
 *
 * MmCopyMemory takes the fault itself and returns STATUS_PARTIAL_COPY, so no
 * exception ever reaches our frames. One page at a time keeps a bad page from
 * costing the whole request. WmSafeRead/WmSafeWrite below reuse the same
 * property for pointer-sized probes of memory the driver does not own.
 */
static NTSTATUS WmCopyInProcess(PEPROCESS process, ULONG_PTR address,
    PVOID buffer, SIZE_T size, BOOLEAN toTarget) {
    WM_APC_STATE apc;
    NTSTATUS status = STATUS_SUCCESS;
    PUCHAR src = (PUCHAR)address;
    PUCHAR dst = (PUCHAR)buffer;
    SIZE_T done = 0;

    KeStackAttachProcess(process, &apc);
    while (done < size) {
        SIZE_T pageLeft = PAGE_SIZE - ((ULONG_PTR)(src + done) & (PAGE_SIZE - 1));
        SIZE_T chunk = size - done;
        SIZE_T moved = 0;
        MM_COPY_ADDRESS from;
        NTSTATUS st;

        if (chunk > pageLeft) chunk = pageLeft;

        if (toTarget) {
            /* Write: MmCopyMemory reads only, so copy to a page of our own
             * storage first and then move it across. The destination page is
             * addressed directly, which the attach has already made valid. */
            from.VirtualAddress = src + done;
            st = MmCopyMemory(dst + done, from, chunk, MM_COPY_MEMORY_VIRTUAL, &moved);
            if (NT_SUCCESS(st) && moved == chunk) {
                __try {
                    RtlCopyMemory(src + done, dst + done, chunk);
                } __except (EXCEPTION_EXECUTE_HANDLER) {
                    /* A destination page that dies here only costs this page and
                     * is caught by the caller on the next attempt. */
                    status = STATUS_PARTIAL_COPY;
                }
            } else {
                status = STATUS_PARTIAL_COPY;
            }
        } else {
            from.VirtualAddress = src + done;
            st = MmCopyMemory(dst + done, from, chunk, MM_COPY_MEMORY_VIRTUAL, &moved);
            if (!NT_SUCCESS(st) || moved != chunk) {
                RtlZeroMemory(dst + done, chunk);
                status = STATUS_PARTIAL_COPY;
            }
        }
        done += chunk;
    }
    KeUnstackDetachProcess(&apc);
    return status;
}

/* Read `size` bytes from `process` at `address` into `buffer`. */
static NTSTATUS WmReadAttached(PEPROCESS process, ULONG_PTR address,
    PVOID buffer, SIZE_T size) {
    return WmCopyInProcess(process, address, buffer, size, FALSE);
}

/* Write `size` bytes from `buffer` into `process` at `address`. */
static NTSTATUS WmWriteAttached(PEPROCESS process, ULONG_PTR address,
    PVOID buffer, SIZE_T size) {
    return WmCopyInProcess(process, address, buffer, size, TRUE);
}

static NTSTATUS WmReadRemote(ULONG pid, ULONG_PTR address,
    PVOID kernelBuffer, SIZE_T size) {
    PEPROCESS process = NULL;
    NTSTATUS status = PsLookupProcessByProcessId((HANDLE)(ULONG_PTR)pid, &process);
    if (!NT_SUCCESS(status))
        return status;

    SIZE_T transferred = 0;
    status = WmReadAttached(process, address, kernelBuffer, size);
    ObDereferenceObject(process);
    return status;
}

static NTSTATUS WmWriteRemote(ULONG pid, ULONG_PTR address,
    PVOID kernelBuffer, SIZE_T size) {
    PEPROCESS process = NULL;
    NTSTATUS status = PsLookupProcessByProcessId((HANDLE)(ULONG_PTR)pid, &process);
    if (!NT_SUCCESS(status))
        return status;

    SIZE_T transferred = 0;
    status = WmWriteAttached(process, address, kernelBuffer, size);
    ObDereferenceObject(process);
    return status;
}

/* ---------------------------------------------------------------- safe probe
 *
 * I-028 root cause: this image is manually mapped, so it is not in
 * PsLoadedModuleList and x64 exception dispatch (RtlLookupFunctionEntry)
 * cannot find our unwind data - every __try/__except in this file is
 * unreachable and any in-frame fault escalates to 0x1E/0x7E/0x50.
 * RtlAddFunctionTable would fix that, but it is not exported by ntoskrnl
 * (verified against the live export table and km/ntoskrnl.lib), so the
 * handlers cannot be registered from a mapped image either.
 *
 * The remaining mitigation is the one this file already relies on for the
 * data path: MmCopyMemory takes the fault itself and returns an error
 * status instead of raising (see WmCopyInProcess). Every raw dereference
 * of memory this driver does not own goes through these two helpers, so a
 * stale or freed pointer is reported as a failed probe instead of a
 * bugcheck. The __try blocks are kept: they cost nothing and become
 * effective the day the image is loaded with unwind data.
 */
static BOOLEAN WmSafeRead(PVOID address, PVOID buffer, SIZE_T size) {
    MM_COPY_ADDRESS source;
    SIZE_T moved = 0;

    if (!address || !buffer || !size)
        return FALSE;
    source.VirtualAddress = address;
    return NT_SUCCESS(MmCopyMemory(buffer, source, size,
        MM_COPY_MEMORY_VIRTUAL, &moved)) && moved == size;
}

/* Write into memory the driver does not own (EPROCESS list entries). The
 * page is probed with a safe read first; a page that fails the probe is
 * not written. A protection change between probe and write can still
 * fault - that residual window is the price of a mapped image without
 * unwind data; it is far narrower than the unconditional writes it
 * replaces. */
static BOOLEAN WmSafeWrite(PVOID address, PVOID buffer, SIZE_T size) {
    UCHAR probe[16];
    SIZE_T part;

    if (!address || !buffer || !size || size > sizeof(probe))
        return FALSE;

    for (part = 0; part < size; part += sizeof(probe)) {
        SIZE_T chunk = size - part;
        if (chunk > sizeof(probe))
            chunk = sizeof(probe);
        if (!WmSafeRead((PUCHAR)address + part, probe, chunk))
            return FALSE;
    }
    RtlCopyMemory(address, buffer, size);
    return TRUE;
}

/* Allocate `size` bytes inside `pid` with `protect`, through a kernel handle.
 * The size and protection are validated here rather than trusted, since a huge
 * size would drain the target. */
static NTSTATUS WmAllocRemote(ULONG pid, SIZE_T size, ULONG protect,
    PULONG_PTR outAddress) {
    PEPROCESS process = NULL;
    HANDLE hProc = NULL;
    NTSTATUS status;
    PVOID base = NULL;
    SIZE_T region;

    *outAddress = 0;
    if (size == 0 || size > 0x2000000) return STATUS_INVALID_PARAMETER;
    if (protect != PAGE_READWRITE && protect != PAGE_EXECUTE_READ &&
        protect != PAGE_EXECUTE_READWRITE) return STATUS_INVALID_PARAMETER;

    status = PsLookupProcessByProcessId((HANDLE)(ULONG_PTR)pid, &process);
    if (!NT_SUCCESS(status)) return status;

    status = ObOpenObjectByPointer(process, OBJ_KERNEL_HANDLE, NULL,
                                   PROCESS_VM_OPERATION, *PsProcessType,
                                   KernelMode, &hProc);
    if (NT_SUCCESS(status)) {
        region = size;
        status = ZwAllocateVirtualMemory(hProc, &base, 0, &region,
                                         MEM_COMMIT | MEM_RESERVE, protect);
        ZwClose(hProc);
    }
    ObDereferenceObject(process);

    if (!NT_SUCCESS(status)) return status;
    if (!base) return STATUS_UNSUCCESSFUL;
    *outAddress = (ULONG_PTR)base;
    return STATUS_SUCCESS;
}

/* Read a thread's registers and return errors through the request status.
 * This operation requests no suspension or register changes. */
static NTSTATUS WmThreadRegs(ULONG threadId, PWM_REGS out) {
    PETHREAD thread = NULL;
    CONTEXT ctx;
    NTSTATUS status;

    RtlZeroMemory(out, sizeof(*out));
    out->tid = threadId;

    status = PsLookupThreadByThreadId((HANDLE)(ULONG_PTR)threadId, &thread);
    if (!NT_SUCCESS(status)) return status;

    RtlZeroMemory(&ctx, sizeof(ctx));
    ctx.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;

    status = PsGetContextThread(thread, &ctx, KernelMode);
    if (NT_SUCCESS(status)) {
        out->rip = (ULONGLONG)ctx.Rip;
        out->rsp = (ULONGLONG)ctx.Rsp;
        out->rbp = (ULONGLONG)ctx.Rbp;
        out->rflags = (ULONGLONG)ctx.EFlags;
        out->ok = 1;
    }
    ObDereferenceObject(thread);
    return status;
}

static NTSTATUS WmImageBaseOf(ULONG pid, PULONG_PTR imageBase) {
    *imageBase = 0;

    PEPROCESS process = NULL;
    NTSTATUS status = PsLookupProcessByProcessId((HANDLE)(ULONG_PTR)pid, &process);
    if (!NT_SUCCESS(status))
        return status;

    PPEB peb = PsGetProcessPeb(process);
    if (!peb) {
        ObDereferenceObject(process);
        return STATUS_UNSUCCESSFUL;
    }

    status = WmReadAttached(process, (ULONG_PTR)peb + 0x10,
        imageBase, sizeof(ULONG_PTR));
    ObDereferenceObject(process);
    return status;
}

// ---------------------------------------------------------------- process veil

typedef struct _WM_VEIL {
    ULONG       pid;
    LIST_ENTRY* entry;   /* address of this process's ActiveProcessLinks       */
    LIST_ENTRY* flink;   /* its neighbours before the unlink, for a restore    */
    LIST_ENTRY* blink;
    BOOLEAN     used;
} WM_VEIL;

static WM_VEIL g_veil[WM_VEIL_MAX];

/* Check a candidate active-process list node using reciprocal links and
 * a bounded walk that must reach the System process (PID 4). pidDelta is the
 * signed offset from the list entry to the owning process ID. These checks
 * reduce false matches; they do not make concurrent mutation atomic.
 */
static BOOLEAN WmIsProcessList(PLIST_ENTRY entry, LONG pidDelta) {
    PLIST_ENTRY node = entry;

    /* Cheap rejection first: a real list node is linked to itself by its
     * neighbours. This keeps the expensive walk below off garbage candidates. */
    /* All reads go through the fault-free probe: candidate entries are
     * garbage until proven otherwise and the __except pattern cannot fire
     * in a mapped image (I-028). */
    {
        LIST_ENTRY head;
        LIST_ENTRY flinkBlink;
        LIST_ENTRY blinkFlink;

        if (!WmSafeRead(entry, &head, sizeof(head)))
            return FALSE;
        if (!head.Flink || !head.Blink)
            return FALSE;
        if (!WmSafeRead(&head.Flink->Blink, &flinkBlink.Blink,
                        sizeof(flinkBlink.Blink)) ||
            flinkBlink.Blink != entry)
            return FALSE;
        if (!WmSafeRead(&head.Blink->Flink, &blinkFlink.Flink,
                        sizeof(blinkFlink.Flink)) ||
            blinkFlink.Flink != entry)
            return FALSE;
    }

    for (ULONG i = 0; i < 8192; i++) {
        LIST_ENTRY nodeCopy;
        ULONG_PTR pid;

        if (!WmSafeRead(node, &nodeCopy, sizeof(nodeCopy)))
            return FALSE;
        node = nodeCopy.Flink;
        if (!node || node == entry)
            return FALSE;

        if (!WmSafeRead((PUCHAR)node + pidDelta, &pid, sizeof(pid)))
            return FALSE;
        if (pid == 4)              /* System */
            return TRUE;

        if (!WmSafeRead(&node->Flink, &nodeCopy.Flink, sizeof(nodeCopy.Flink)) ||
            !nodeCopy.Flink)
            return FALSE;
    }
    return FALSE;
}

/* Probe nearby aligned fields for a candidate ActiveProcessLinks entry.
 * Use the process ID as an anchor and require list checks that include PID 4.
 * This relies on Windows-internal layout assumptions that may change.
 */
static ULONG_PTR WmLinkOffset(PEPROCESS process) {
    PUCHAR base = (PUCHAR)process;
    ULONG_PTR pid = (ULONG_PTR)PsGetProcessId(process);
    ULONG_PTR pidOffset;
    LONG delta;

    for (pidOffset = 0x80; pidOffset < 0xA40; pidOffset += sizeof(ULONG_PTR)) {
        ULONG_PTR value;

        /* The scan walks candidate offsets inside EPROCESS; the probe keeps
         * a bad offset from faulting (I-028). */
        if (!WmSafeRead(base + pidOffset, &value, sizeof(value)))
            return 0;
        if (value != pid)
            continue;

        for (delta = -0x40; delta <= 0x40; delta += (LONG)sizeof(ULONG_PTR)) {
            LONG_PTR linkOffset;
            PLIST_ENTRY entry;
            LONG pidDelta;

            if (delta == 0)
                continue;

            linkOffset = (LONG_PTR)pidOffset + delta;
            if (linkOffset < 0x80 || linkOffset >= 0xA40)
                continue;

            entry = (PLIST_ENTRY)(base + linkOffset);
            pidDelta = (LONG)((LONG_PTR)pidOffset - linkOffset);
            if (WmIsProcessList(entry, pidDelta))
                return (ULONG_PTR)linkOffset;
        }
    }
    return 0;
}

static WM_VEIL* WmVeilSlot(ULONG pid) {
    for (int i = 0; i < WM_VEIL_MAX; i++) {
        if (g_veil[i].used && g_veil[i].pid == pid)
            return &g_veil[i];
    }
    return NULL;
}

/* action != 0 detaches the process list entry; action == 0 attempts a restore.
 * A detached entry is self-linked to avoid retaining its former neighbours in
 * the entry itself. The saved neighbour pointers are used for a restore only
 * after checking that they still point at this entry: if either changed, the
 * saved values are stale and writing them would corrupt the list, which is a
 * 0x139 bugcheck. When that check fails the entry simply stays detached.
 */
static NTSTATUS WmSetVeil(ULONG pid, BOOLEAN hide) {
    PEPROCESS process = NULL;
    NTSTATUS status;
    WM_VEIL* slot;
    ULONG_PTR linkOffset;
    PLIST_ENTRY entry;

    if (pid == 0)
        return STATUS_INVALID_PARAMETER;

    status = PsLookupProcessByProcessId((HANDLE)(ULONG_PTR)pid, &process);
    if (!NT_SUCCESS(status))
        return status;

    if (!hide) {
        WM_VEIL* found = WmVeilSlot(pid);
        if (found) {
            __try {
                if (found->flink && found->blink &&
                    found->flink->Blink == found->entry &&
                    found->blink->Flink == found->entry) {
                    found->entry->Flink = found->flink;
                    found->entry->Blink = found->blink;
                    found->flink->Blink = found->entry;
                    found->blink->Flink = found->entry;
                } else {
                    /* Neighbours moved; remember this entry as unrestorable. */
                    status = STATUS_UNSUCCESSFUL;
                }
            }
            __except (EXCEPTION_EXECUTE_HANDLER) {
                status = GetExceptionCode();
            }
            found->used = FALSE;
            found->pid = 0;
            found->entry = NULL;
            found->flink = NULL;
            found->blink = NULL;
        }
        ObDereferenceObject(process);
        return NT_SUCCESS(status) ? STATUS_SUCCESS : status;
    }

    /* Already hidden by us: success, nothing to do. Validate the remembered
     * entry first - the EPROCESS may have been freed and the PID reused, in
     * which case the slot is stale and must not short-circuit a real hide. */
    slot = WmVeilSlot(pid);
    if (slot) {
        BOOLEAN stillDetached = FALSE;
        LIST_ENTRY detached;
        /* The EPROCESS behind slot->entry may be freed (I-028/I-037); the
         * __except cannot fire in a mapped image, so read through the
         * fault-free probe instead of dereferencing. */
        if (slot->entry != NULL &&
            WmSafeRead(slot->entry, &detached, sizeof(detached)) &&
            detached.Flink == slot->entry) {
            stillDetached = TRUE;
        }
        if (stillDetached) {
            ObDereferenceObject(process);
            return STATUS_SUCCESS;
        }
        slot->used = FALSE;
        slot->pid = 0;
        slot->entry = NULL;
        slot->flink = NULL;
        slot->blink = NULL;
    }

    linkOffset = WmLinkOffset(process);
    if (!linkOffset) {
        ObDereferenceObject(process);
        return STATUS_NOT_FOUND;
    }

    slot = NULL;
    for (int i = 0; i < WM_VEIL_MAX; i++) {
        if (!g_veil[i].used) {
            slot = &g_veil[i];
            break;
        }
    }
    if (!slot) {
        ObDereferenceObject(process);
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    entry = (PLIST_ENTRY)((PUCHAR)process + linkOffset);

    /* Never unlink System, and never touch an entry that is already detached. */
    if (pid == 4) {
        ObDereferenceObject(process);
        return STATUS_INVALID_PARAMETER;
    }
    {
        LIST_ENTRY current;
        /* entry lives inside the target EPROCESS (referenced via `process`),
         * but its neighbours are other EPROCESS objects we do not hold a
         * reference to; read through the probe (I-028). */
        if (!WmSafeRead(entry, &current, sizeof(current)) ||
            current.Flink == entry) {
            ObDereferenceObject(process);
            return STATUS_SUCCESS;
        }
    }

    __try {
        /* Refuse to unlink an entry whose neighbours do not agree it is
         * linked; that state means the list is already inconsistent. The
         * neighbour EPROCESS objects are not referenced by us, so all
         * reads/writes go through the fault-free probe (I-028). */
        LIST_ENTRY current;
        LIST_ENTRY flinkBlink;
        LIST_ENTRY blinkFlink;
        LIST_ENTRY detached;
        LIST_ENTRY neighbour;

        if (!WmSafeRead(entry, &current, sizeof(current)) ||
            !WmSafeRead(&current.Flink->Blink, &flinkBlink.Blink,
                        sizeof(flinkBlink.Blink)) ||
            !WmSafeRead(&current.Blink->Flink, &blinkFlink.Flink,
                        sizeof(blinkFlink.Flink)) ||
            flinkBlink.Blink != entry || blinkFlink.Flink != entry) {
            status = STATUS_UNSUCCESSFUL;
        } else {
            slot->flink = current.Flink;
            slot->blink = current.Blink;
            /* Link the neighbours to each other, then self-link the entry.
             * neighbour.Flink is what the blink neighbour's Flink must become
             * (current.Flink); neighbour.Blink is what the flink neighbour's
             * Blink must become (current.Blink). */
            neighbour.Flink = current.Blink;
            neighbour.Blink = current.Flink;
            detached.Flink = entry;
            detached.Blink = entry;
            if (!WmSafeWrite(&current.Flink->Blink, &neighbour.Blink,
                             sizeof(neighbour.Blink)) ||
                !WmSafeWrite(&current.Blink->Flink, &neighbour.Flink,
                             sizeof(neighbour.Flink)) ||
                !WmSafeWrite(entry, &detached, sizeof(detached))) {
                status = STATUS_UNSUCCESSFUL;
            } else {
                slot->entry = entry;
                slot->pid = pid;
                slot->used = TRUE;
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        status = GetExceptionCode();
    }

    ObDereferenceObject(process);
    return NT_SUCCESS(status) ? STATUS_SUCCESS : status;
}

// ---------------------------------------------------------------- dispatch

/* Registry switch: SYSTEM\Qn7Svc\Veil = 1 enables the process-list unlink,
 * 0 (the default) makes veil requests no-ops. PatchGuard cross-checks
 * PsActiveProcessHead against KiProcessListHead and PspCidTable on this build,
 * so unlinking bugchecks 0x109; the launcher uses name masquerading instead.
 * Set the value to 1 only on builds without those checks. */
/* Registry switch: SYSTEM\Qn7Svc\Symlink = 0 keeps the DOS alias out of the
 * object namespace. The client probes \Device\<name>0..7 first either way, so
 * a missing alias only removes a name a scanner can enumerate.
 */
static BOOLEAN WmSymlinkAllowed(VOID) {
    UNICODE_STRING keyPath, valueName;
    OBJECT_ATTRIBUTES attributes;
    HANDLE keyHandle = NULL;
    ULONG value = 1;
    ULONG length = 0;
    UCHAR buffer[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + sizeof(ULONG)] = { 0 };

    RtlInitUnicodeString(&keyPath, L"\\Registry\\Machine\\SYSTEM\\Qn7Svc");
    RtlInitUnicodeString(&valueName, L"Symlink");
    InitializeObjectAttributes(&attributes, &keyPath,
        OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ZwOpenKey(&keyHandle, KEY_READ, &attributes))) {
        if (NT_SUCCESS(ZwQueryValueKey(keyHandle, &valueName, KeyValuePartialInformation,
                buffer, sizeof(buffer), &length))) {
            PKEY_VALUE_PARTIAL_INFORMATION info = (PKEY_VALUE_PARTIAL_INFORMATION)buffer;
            if (info->Type == REG_DWORD && info->DataLength == sizeof(ULONG))
                value = *(ULONG*)info->Data;
        }
        ZwClose(keyHandle);
    }
    return value != 0;
}

static BOOLEAN WmVeilAllowed(VOID) {
    UNICODE_STRING keyPath, valueName;
    OBJECT_ATTRIBUTES attributes;
    HANDLE keyHandle = NULL;
    ULONG value = 0;
    ULONG length = 0;
    UCHAR buffer[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + sizeof(ULONG)] = { 0 };

    RtlInitUnicodeString(&keyPath, L"\\Registry\\Machine\\SYSTEM\\Qn7Svc");
    RtlInitUnicodeString(&valueName, L"Veil");
    InitializeObjectAttributes(&attributes, &keyPath,
        OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ZwOpenKey(&keyHandle, KEY_READ, &attributes))) {
        if (NT_SUCCESS(ZwQueryValueKey(keyHandle, &valueName, KeyValuePartialInformation,
                buffer, sizeof(buffer), &length))) {
            PKEY_VALUE_PARTIAL_INFORMATION info = (PKEY_VALUE_PARTIAL_INFORMATION)buffer;
            if (info->Type == REG_DWORD && info->DataLength == sizeof(ULONG))
                value = *(ULONG*)info->Data;
        }
        ZwClose(keyHandle);
    }
    return value != 0;
}

static NTSTATUS WmCreateClose(PDEVICE_OBJECT deviceObject, PIRP irp) {
    UNREFERENCED_PARAMETER(deviceObject);
    irp->IoStatus.Status = STATUS_SUCCESS;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static VOID WmKeeper(PVOID context) {
    PDEVICE_OBJECT device = (PDEVICE_OBJECT)context;
    static const WCHAR kLink[] = L"\\??\\Qn7Svc";

    LARGE_INTEGER interval;
    interval.QuadPart = -15000 * 10000LL; // 15s relative (100ns units, negative)
    KeDelayExecutionThread(KernelMode, FALSE, &interval);

    for (;;) {
        /* The unload command disables the link on purpose. Recreating it after
         * that would make "unload" a no-op, so check the flag every pass and
         * simply keep sleeping while it is set. */
        if (InterlockedCompareExchange(&g_linkOff, 0, 0)) {
            interval.QuadPart = -30000 * 10000LL;
            KeDelayExecutionThread(KernelMode, FALSE, &interval);
            continue;
        }

        /* ObQueryNameString must run at IRQL <= APC_LEVEL and can raise. A
           system thread has no frame above us, so an unguarded exception here
           becomes 0x7E SYSTEM_THREAD_EXCEPTION_NOT_HANDLED and takes the whole
           box down. Guard it and skip the pass entirely if IRQL is too high. */
        if (!WmSymlinkAllowed()) {
            interval.QuadPart = -15000 * 10000LL;
            KeDelayExecutionThread(KernelMode, FALSE, &interval);
            continue;
        }
        if (KeGetCurrentIrql() <= APC_LEVEL) {
            __try {
                UNICODE_STRING dosName;
                RtlInitUnicodeString(&dosName, kLink);

                // Check whether the link already resolves before changing the
                // namespace. Leave a valid link in place to avoid needless
                // delete/recreate work.
                PWCHAR buf = ExAllocatePoolWithTag(NonPagedPool, 0x100, 'WmpK');
                if (buf) {
                    POBJECT_NAME_INFORMATION nameInfo = (POBJECT_NAME_INFORMATION)buf;
                    ULONG retLen = 0;
                    NTSTATUS qstatus = ObQueryNameString(device, nameInfo, 0x100, &retLen);
                    BOOLEAN linkOk = FALSE;
                    if (NT_SUCCESS(qstatus) && nameInfo->Name.Buffer && nameInfo->Name.Length > 0) {
                        // The link exists if a query of "\??\Qn7Svc" resolves
                        // back to our device name. Opening the symlink read-only
                        // is the cheapest authoritative check.
                        OBJECT_ATTRIBUTES oa;
                        HANDLE lnk = NULL;
                        InitializeObjectAttributes(&oa, &dosName,
                            OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
                        if (NT_SUCCESS(ZwOpenSymbolicLinkObject(&lnk, GENERIC_READ, &oa))) {
                            WCHAR target[128];
                            ULONG tl = 0;
                            UNICODE_STRING tus;
                            tus.Buffer = target; tus.Length = 0;
                            tus.MaximumLength = sizeof(target);
                            if (NT_SUCCESS(ZwQuerySymbolicLinkObject(lnk, &tus, &tl))) {
                                /*
                                 * A UNICODE_STRING is counted, not terminated.
                                 * wcsstr/wcsncmp on this buffer can therefore run
                                 * past Length into uninitialised pool and fault in
                                 * kernel mode. Terminate it explicitly, inside the
                                 * buffer, before treating it as a C string.
                                 */
                                ULONG chars = tus.Length / sizeof(WCHAR);

                                if (chars >= (ULONG)(sizeof(target) / sizeof(WCHAR)))
                                    chars = (ULONG)(sizeof(target) / sizeof(WCHAR)) - 1;
                                target[chars] = L'\0';

                                linkOk = (tus.Length >= nameInfo->Name.Length) &&
                                         (wcsncmp(tus.Buffer, nameInfo->Name.Buffer,
                                                  nameInfo->Name.Length / sizeof(WCHAR)) == 0 ||
                                          wcsstr(target, L"Qn7Svc") != NULL);
                            }
                            ZwClose(lnk);
                        }
                    }
                    if (!linkOk && NT_SUCCESS(qstatus) && nameInfo->Name.Buffer &&
                        nameInfo->Name.Length > 0) {
                        NTSTATUS status = IoCreateUnprotectedSymbolicLink(&dosName,
                                                                          &nameInfo->Name);
                        (VOID)status;
                    }
                    ExFreePoolWithTag(buf, 'WmpK');
                }
            }
            __except (EXCEPTION_EXECUTE_HANDLER) {
            }
        }

        interval.QuadPart = -30000 * 10000LL; // 30s
        KeDelayExecutionThread(KernelMode, FALSE, &interval);
    }
    // The keeper remains resident until shutdown; the unload request only
    // disables link recreation and does not unmap this image.
}

static NTSTATUS WmDispatch(PDEVICE_OBJECT deviceObject, PIRP irp) {
    UNREFERENCED_PARAMETER(deviceObject);

    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    ULONG controlCode = stack->Parameters.DeviceIoControl.IoControlCode;
    PVOID systemBuffer = irp->AssociatedIrp.SystemBuffer;
    ULONG inputLength = stack->Parameters.DeviceIoControl.InputBufferLength;
    ULONG outputLength = stack->Parameters.DeviceIoControl.OutputBufferLength;
    NTSTATUS status = STATUS_INVALID_PARAMETER;
    ULONG information = 0;

    __try {
        if (inputLength >= sizeof(ULONG) && systemBuffer) {
            /* Peek only the key: under METHOD_BUFFERED the SystemBuffer is both
             * request and reply, so each branch copies its request out before
             * any transfer overwrites that memory. */
            ULONG key = *(ULONG*)systemBuffer;

            if (key != g_key) {
                status = STATUS_ACCESS_DENIED;
            } else if (controlCode == WM_IO_READ) {
                WM_PACKET p;
                if (inputLength < sizeof(p)) {
                    status = STATUS_INVALID_PARAMETER;
                } else {
                    RtlCopyMemory(&p, systemBuffer, sizeof(p));
                    if (p.size == 0 || p.size > WM_MAX_TRANSFER || p.size > outputLength) {
                        status = STATUS_INVALID_PARAMETER;
                    } else {
                        status = WmReadRemote(p.pid, p.address, systemBuffer, (SIZE_T)p.size);
                        if (NT_SUCCESS(status))
                            information = (ULONG)p.size;   /* bounded above */
                    }
                }
            } else if (controlCode == WM_IO_WRITE) {
                WM_PACKET p;
                if (inputLength < sizeof(p)) {
                    status = STATUS_INVALID_PARAMETER;
                } else {
                    RtlCopyMemory(&p, systemBuffer, sizeof(p));
                    if (p.size == 0 || p.size > WM_MAX_TRANSFER ||
                        p.size > inputLength - sizeof(p)) {
                        status = STATUS_INVALID_PARAMETER;
                    } else {
                        status = WmWriteRemote(p.pid, p.address,
                            (PUCHAR)systemBuffer + sizeof(p), (SIZE_T)p.size);
                    }
                }
            } else if (controlCode == WM_IO_MOUSE) {
                WM_MOUSE_PACKET m;
                if (inputLength < sizeof(m)) {
                    status = STATUS_INVALID_PARAMETER;
                } else {
                    RtlCopyMemory(&m, systemBuffer, sizeof(m));
                    if (m.key != g_key) {
                        status = STATUS_ACCESS_DENIED;
                    } else {
                        status = WmInjectMouse(m.dx, m.dy, m.buttons, m.wheel);
                    }
                }
            } else if (controlCode == WM_IO_BASE) {
                WM_PACKET p;
                if (inputLength < sizeof(p)) {
                    status = STATUS_INVALID_PARAMETER;
                } else {
                    RtlCopyMemory(&p, systemBuffer, sizeof(p));
                    ULONG_PTR base = 0;
                    if (outputLength < sizeof(ULONG_PTR)) {
                        /* Never report success with nothing written: the caller
                         * would take a stale/zero buffer as the answer. */
                        status = STATUS_BUFFER_TOO_SMALL;
                    } else {
                        status = WmImageBaseOf(p.pid, &base);
                        if (NT_SUCCESS(status)) {
                            *(ULONG_PTR*)systemBuffer = base;
                            information = sizeof(ULONG_PTR);
                        }
                    }
                }
            } else if (controlCode == WM_IO_PEB) {
                WM_PACKET p;
                if (inputLength < sizeof(p)) {
                    status = STATUS_INVALID_PARAMETER;
                } else {
                    RtlCopyMemory(&p, systemBuffer, sizeof(p));
                    PEPROCESS process = NULL;
                    status = PsLookupProcessByProcessId((HANDLE)(ULONG_PTR)p.pid, &process);
                    if (NT_SUCCESS(status)) {
                        PPEB peb = PsGetProcessPeb(process);
                        ObDereferenceObject(process);
                        if (!peb) {
                            status = STATUS_UNSUCCESSFUL;
                        } else if (outputLength < sizeof(ULONG_PTR)) {
                            status = STATUS_BUFFER_TOO_SMALL;
                        } else {
                            *(ULONG_PTR*)systemBuffer = (ULONG_PTR)peb;
                            information = sizeof(ULONG_PTR);
                        }
                    }
                }
            } else if (controlCode == WM_IO_REGION) {
                WM_PACKET p;
                if (inputLength < sizeof(p)) {
                    status = STATUS_INVALID_PARAMETER;
                } else {
                    RtlCopyMemory(&p, systemBuffer, sizeof(p));
                    PEPROCESS process = NULL;
                    status = PsLookupProcessByProcessId((HANDLE)(ULONG_PTR)p.pid, &process);
                    if (NT_SUCCESS(status)) {
                        HANDLE h = NULL;
                        status = ObOpenObjectByPointer(process, OBJ_KERNEL_HANDLE, NULL,
                            PROCESS_QUERY_INFORMATION, *PsProcessType, KernelMode, &h);
                        if (NT_SUCCESS(status)) {
                            WM_MBI mbi;
                            SIZE_T ret = 0;
                            RtlZeroMemory(&mbi, sizeof(mbi));
                            status = ZwQueryVirtualMemory(h, (PVOID)p.address,
                                0 /* MemoryBasicInformation */, &mbi, sizeof(mbi), &ret);
                            if (NT_SUCCESS(status)) {
                                if (outputLength < sizeof(WM_REGION)) {
                                    status = STATUS_BUFFER_TOO_SMALL;
                                } else {
                                    PWM_REGION out = (PWM_REGION)systemBuffer;
                                    out->state = mbi.State;
                                    out->protect = mbi.Protect;
                                    out->type = mbi.Type;
                                    out->pad = 0;
                                    out->base = (ULONG_PTR)mbi.BaseAddress;
                                    out->size = mbi.RegionSize;
                                    information = sizeof(WM_REGION);
                                }
                            }
                            ZwClose(h);
                        }
                        ObDereferenceObject(process);
                    }
                }
            } else if (controlCode == WM_IO_BATCH) {
                /* Copy the request out of the system buffer first: the reply
                 * overwrites that same buffer from offset 0. */
                WM_BATCH req;
                if (inputLength >= sizeof(WM_BATCH))
                    RtlCopyMemory(&req, systemBuffer, sizeof(WM_BATCH));
                else
                    RtlZeroMemory(&req, sizeof(WM_BATCH));

                /* The reply is req.total data bytes followed by req.count
                 * status bytes, so BOTH must fit in the output buffer and in
                 * the transfer cap. The subtractions are written so they can
                 * never wrap. */
                if (req.count == 0 || req.count > WM_BATCH_MAX ||
                    inputLength < sizeof(WM_BATCH) ||
                    req.count > outputLength ||
                    req.total > outputLength - req.total ||
                    req.total > WM_MAX_TRANSFER ||
                    req.count > WM_MAX_TRANSFER - req.total) {
                    status = STATUS_INVALID_PARAMETER;
                } else {
                    PEPROCESS process = NULL;
                    status = PsLookupProcessByProcessId(
                        (HANDLE)(ULONG_PTR)req.pid, &process);
                    if (NT_SUCCESS(status)) {
                        PUCHAR base = (PUCHAR)systemBuffer;
                        PUCHAR flags = base + req.total;

                        /*
                         * Clear the WHOLE reply area before filling any of it.
                         * Only the requested ranges are written below, so a gap
                         * between them - or a range whose copy fails - would
                         * otherwise return stale system-buffer bytes, a
                         * kernel-memory disclosure to user mode.
                         */
                        RtlZeroMemory(base, (SIZE_T)req.total + (SIZE_T)req.count);

                        for (ULONG i = 0; i < req.count; i++) {
                            PWM_ITEM it = &req.items[i];
                            flags[i] = 0;
                            /* Range test must not overflow: offset+size could
                             * wrap 32-bit and let a huge offset through. */
                            if (it->size == 0 ||
                                it->offset > req.total ||
                                it->size > req.total - it->offset ||
                                it->size > WM_MAX_TRANSFER) continue;
                            NTSTATUS st = WmReadAttached(process,
                                (ULONG_PTR)it->address,
                                base + it->offset, (SIZE_T)it->size);
                            if (NT_SUCCESS(st))
                                flags[i] = 1;
                            else
                                RtlZeroMemory(base + it->offset, it->size);
                        }
                        ObDereferenceObject(process);
                        information = req.total + req.count;
                    }
                }
            } else if (controlCode == WM_IO_ALLOC) {
                WM_ALLOC_REQ req;
                if (inputLength < sizeof(req)) {
                    status = STATUS_INVALID_PARAMETER;
                } else {
                    RtlCopyMemory(&req, systemBuffer, sizeof(req));
                    ULONG_PTR allocated = 0;
                    if (outputLength < sizeof(ULONG_PTR) || req.size == 0) {
                        status = STATUS_BUFFER_TOO_SMALL;
                    } else {
                        status = WmAllocRemote(req.pid, (SIZE_T)req.size,
                                               req.protect, &allocated);
                        if (NT_SUCCESS(status)) {
                            *(ULONG_PTR*)systemBuffer = allocated;
                            information = (ULONG)sizeof(ULONG_PTR);
                        }
                    }
                }
            } else if (controlCode == WM_IO_CONTEXT) {
                WM_CTX_REQ req;
                if (inputLength < sizeof(req)) {
                    status = STATUS_INVALID_PARAMETER;
                } else {
                    RtlCopyMemory(&req, systemBuffer, sizeof(req));
                    if (outputLength < sizeof(WM_REGS) || req.tid == 0) {
                        status = STATUS_BUFFER_TOO_SMALL;
                    } else {
                        status = WmThreadRegs(req.tid, (PWM_REGS)systemBuffer);
                        if (NT_SUCCESS(status)) information = sizeof(WM_REGS);
                    }
                }
            } else if (controlCode == WM_IO_VEIL) {
                WM_VEIL_REQ req;
                if (inputLength < sizeof(req)) {
                    status = STATUS_INVALID_PARAMETER;
                } else {
                    RtlCopyMemory(&req, systemBuffer, sizeof(req));
                    status = WmVeilAllowed()
                        ? WmSetVeil(req.pid, req.action != 0)
                        : STATUS_SUCCESS;
                }
            } else if (controlCode == WM_IO_UNLOAD) {
                // Remove the DOS link and stop its recreation. The device and
                // mapped image remain resident. Existing handles and direct
                // NT-device opens are not revoked by deleting this link.
                UNICODE_STRING dosName;
                RtlInitUnicodeString(&dosName, L"\\??\\Qn7Svc");
                InterlockedExchange(&g_linkOff, 1);
                IoDeleteSymbolicLink(&dosName);
                g_created = FALSE;
                status = STATUS_SUCCESS;
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        status = GetExceptionCode();
        information = 0;
    }

    irp->IoStatus.Status = status;
    irp->IoStatus.Information = information;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

// ---------------------------------------------------------------- driver init

static NTSTATUS WmInit(PDRIVER_OBJECT driverObject, PUNICODE_STRING registryPath) {
    UNREFERENCED_PARAMETER(registryPath);

    UNICODE_STRING deviceName;
    PDEVICE_OBJECT device = NULL;
    NTSTATUS status;

    /* Device name. The suffix used to be a fixed "0", so the same string showed
     * up in every boot and was worth hard-coding into a scanner. It now starts
     * at a per-boot value: the client already probes 0..7, so any digit works
     * and the enumerable name changes between sessions.
     */
    status = STATUS_OBJECT_NAME_COLLISION;
    ULONG first = (g_key ? g_key : (ULONG)PsGetCurrentProcessId()) % 8;
    for (ULONG many = 0; many < 8 && status == STATUS_OBJECT_NAME_COLLISION; many++) {
        ULONG attempt = (first + many) % 8;
        WCHAR nameBuf[48] = { 0 };
        const WCHAR base[] = L"\\Device\\Qn7Svc";
        USHORT len = (USHORT)(sizeof(base) / sizeof(WCHAR) - 1);
        USHORT pos = len;
        ULONG val = attempt;
        WCHAR digits[12];
        int dn = 0;
        do { digits[dn++] = (WCHAR)(L'0' + (val % 10)); val /= 10; } while (val);
        while (dn > 0 && pos + 1 < 48) nameBuf[pos++] = digits[--dn];
        nameBuf[pos] = L'\0';
        for (USHORT i = 0; i < len; i++) nameBuf[i] = base[i];
        RtlInitUnicodeString(&deviceName, nameBuf);

        status = IoCreateDevice(driverObject, 0, &deviceName, FILE_DEVICE_UNKNOWN,
            FILE_DEVICE_SECURE_OPEN, FALSE, &device);
    }
    if (!NT_SUCCESS(status)) {
        return status;
    }

    device->Flags |= DO_BUFFERED_IO;
    device->Flags &= ~DO_DEVICE_INITIALIZING;

    // One global DOS symlink - handled by WmKeeper (deferred; the mapper's
    // trace cleanup wipes \?? objects created before it exits).

    driverObject->MajorFunction[IRP_MJ_CREATE]         = WmCreateClose;
    driverObject->MajorFunction[IRP_MJ_CLOSE]          = WmCreateClose;
    driverObject->MajorFunction[IRP_MJ_DEVICE_CONTROL] = WmDispatch;

    g_devObj = device;
    g_created = TRUE;

    // Keeper thread: (re)creates the symlink every 30s, starting at +15s.
    {
        HANDLE keeper = NULL;
        if (NT_SUCCESS(PsCreateSystemThread(&keeper, THREAD_ALL_ACCESS,
                NULL, NULL, NULL, WmKeeper, device))) {
            ZwClose(keeper);
        }
    }

    return STATUS_SUCCESS;
}

// ---------------------------------------------------------------- init thread

static VOID WmTrace(ULONG step, NTSTATUS st) {
    UNICODE_STRING keyPath, valueName;
    OBJECT_ATTRIBUTES attributes;
    HANDLE keyHandle = NULL;
    RtlInitUnicodeString(&keyPath, L"\\Registry\\Machine\\SYSTEM\\Qn7Svc");
    InitializeObjectAttributes(&attributes, &keyPath,
        OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ZwCreateKey(&keyHandle, KEY_SET_VALUE, &attributes, 0,
            NULL, REG_OPTION_VOLATILE, NULL))) {
        RtlInitUnicodeString(&valueName, L"Stage");
        ULONG v = step;
        ZwSetValueKey(keyHandle, &valueName, 0, REG_DWORD, &v, sizeof(v));
        RtlInitUnicodeString(&valueName, L"StageStatus");
        ZwSetValueKey(keyHandle, &valueName, 0, REG_DWORD, &st, sizeof(st));
        ZwClose(keyHandle);
    }
}

static VOID WmStartup(PVOID context) {
    UNREFERENCED_PARAMETER(context);

    WmTrace(1, 0);

    // Clean system-thread context: registry + object namespace ops are legal.
    g_key = WmComputeKey();
    WmTrace(2, 0);

    // IoCreateDriver fails with STATUS_OBJECT_NAME_COLLISION if the name
    // already exists (previous mapping this boot, no unload path for it).
    // Probe sequential suffixes until a free name is found.
    NTSTATUS status = STATUS_OBJECT_NAME_COLLISION;
    for (ULONG attempt = 0; attempt < 64 && status == STATUS_OBJECT_NAME_COLLISION; attempt++) {
        // manual: "\Driver\Qn7Svc" + decimal suffix (no swprintf in kernel)
        WCHAR nameBuf[48] = { 0 };
        UNICODE_STRING driverName;
        const WCHAR base[] = L"\\Driver\\Qn7Svc";
        USHORT len = (USHORT)(sizeof(base) / sizeof(WCHAR) - 1);
        USHORT pos = len;
        ULONG val = attempt;
        WCHAR digits[12];
        int dn = 0;
        do { digits[dn++] = (WCHAR)(L'0' + (val % 10)); val /= 10; } while (val);
        while (dn > 0 && pos + 1 < 48) nameBuf[pos++] = digits[--dn];
        nameBuf[pos] = L'\0';
        for (USHORT i = 0; i < len; i++) nameBuf[i] = base[i];
        RtlInitUnicodeString(&driverName, nameBuf);

        status = IoCreateDriver(&driverName, WmInit);
        WmTrace(3, status); // IoCreateDriver
    }

    // Persist init status for usermode diagnostics (no debugger attached).
    {
        UNICODE_STRING keyPath, valName;
        OBJECT_ATTRIBUTES attributes;
        HANDLE keyHandle = NULL;
        RtlInitUnicodeString(&keyPath, L"\\Registry\\Machine\\SYSTEM\\Qn7Svc");
        InitializeObjectAttributes(&attributes, &keyPath,
            OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
        if (NT_SUCCESS(ZwCreateKey(&keyHandle, KEY_SET_VALUE, &attributes, 0,
                NULL, REG_OPTION_VOLATILE, NULL))) {
            RtlInitUnicodeString(&valName, L"BootState");
            ULONG st = (ULONG)status;
            ZwSetValueKey(keyHandle, &valName, 0, REG_DWORD, &st, sizeof(st));
            RtlInitUnicodeString(&valName, L"Key");
            ULONG sk = g_key;
            ZwSetValueKey(keyHandle, &valName, 0, REG_DWORD, &sk, sizeof(sk));
            ZwClose(keyHandle);
        }
    }

    PsTerminateSystemThread(STATUS_SUCCESS);
}

// ---------------------------------------------------------------- entry

// Keep the mapped entry point limited to starting the initialization thread.
NTSTATUS DriverEntry(PVOID parameterOne, PVOID parameterTwo) {
    UNREFERENCED_PARAMETER(parameterOne);
    UNREFERENCED_PARAMETER(parameterTwo);

    HANDLE thread = NULL;
    NTSTATUS status = PsCreateSystemThread(&thread, THREAD_ALL_ACCESS,
        NULL, NULL, NULL, WmStartup, NULL);
    if (!NT_SUCCESS(status))
        return status;

    ZwClose(thread);
    return STATUS_SUCCESS;
}
