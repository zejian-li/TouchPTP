// Portable prototype. One reviewed touchscreen collection, one
// controller, no input reports in the user-facing interface.
#include <ntifs.h>
#include <wdf.h>
#include <hidusage.h>
#include <hidport.h>
#include <hidclass.h>
#include <hidpi.h>
#include "TouchPtpIo.h"
#include "ServiceName.h"
#include "TouchFrame.h"
#include "Rotation.h"
#include "../hid/TouchParser.h"
#include "TouchVhf.h"
#include "TouchProfile.h"
#include "Bindings.h"

extern "C" DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD TpAdd;
EVT_WDF_OBJECT_CONTEXT_CLEANUP TpCleanup;
EVT_WDF_DEVICE_PREPARE_HARDWARE TpPrepare;
EVT_WDF_DEVICE_RELEASE_HARDWARE TpRelease;
EVT_WDF_DEVICE_D0_ENTRY TpEnter;
EVT_WDF_DEVICE_D0_EXIT TpExit;
EVT_WDF_IO_QUEUE_IO_READ TpRead;
EVT_WDF_REQUEST_COMPLETION_ROUTINE TpReadDone;
EVT_WDF_DEVICE_FILE_CREATE TpOpen;
EVT_WDF_FILE_CLEANUP TpClose;
EVT_WDF_IO_QUEUE_IO_DEVICE_CONTROL TpControl;
EVT_WDF_TIMER TpWatchdog;

struct FILTER {
    WDFDEVICE control;
    WDFFILEOBJECT owner;
    WDFTIMER watch;
    PHIDP_PREPARSED_DATA ppd;
    TP_PARSER parser;
    TP_VHF pad;
    TP_ROTATION rotation;
    UCHAR transform;
    BOOLEAN powered, layoutOk, vhfCreated, enabled, partial, seen, hidden;
    ULONG fingers, reads;
    NTSTATUS error;
    ULONGLONG frames, expiry, escape, drain;
};
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(FILTER, FilterState)

// The reviewed hardware IDs and exclusive single-device endpoint intentionally
// support only one controller. The gate serializes reads, controls, timer
// and publication/retirement of device state. Nothing waits under it.
static KSPIN_LOCK gate;
static FILTER* current;
constexpr ULONGLONG ticksPerMs=10000;
constexpr ULONGLONG escapeMs=1200;
constexpr ULONGLONG maxDrainMs=1500;
constexpr ULONGLONG heldCheckMs=64;
constexpr ULONG poolTag='pTcT';
static_assert(sizeof(TP_STATUS)==24,"Unexpected controller ABI");

static bool outputReady(FILTER* f) {
    return f->powered && f->vhfCreated && TpVhfReady(&f->pad);
}

static void clearInputLocked(FILTER* f) {
    f->fingers=0;
    f->partial=FALSE;
    f->hidden=FALSE;
    f->seen=FALSE;
    if (f->layoutOk) TpParserReset(&f->parser);
}

static void stopLocked(FILTER* f, NTSTATUS reason, bool waitForUp=false) {
    if (f->enabled) {
        f->enabled=FALSE;
        f->seen=FALSE;
        TpVhfRelease(&f->pad);
        if (f->pad.failed && reason==STATUS_SUCCESS) reason=STATUS_DEVICE_NOT_READY;
        if (waitForUp && (f->fingers || f->partial)) {
            f->drain=KeQueryInterruptTime()+maxDrainMs*ticksPerMs;
            WdfTimerStart(f->watch,WDF_REL_TIMEOUT_IN_MS(maxDrainMs));
        }
    }
    f->expiry=0;
    f->escape=0;
    if (!waitForUp) f->drain=0;
    if (reason!=STATUS_SUCCESS) f->error=reason;
}

// A static five-finger hold must work without additional HID packets.
// Recheck the lease on input and control requests too, so a late ping
// cannot silently reactivate the pad after a UI stall.
static void expireLocked(FILTER* f,ULONGLONG t) {
    if (f->drain && t>=f->drain) {
        f->drain=0;
        if (!f->owner) clearInputLocked(f);
    }
    if (!f->enabled) return;
    if (t>=f->expiry) stopLocked(f,STATUS_IO_TIMEOUT,true);
    else if (!outputReady(f)) stopLocked(f,STATUS_DEVICE_NOT_READY,true);
    else if (f->escape && t>=f->escape) stopLocked(f,STATUS_CANCELLED,true);
}

// While a virtual contact is held, check for a host mode change even if the
// digitizer stays silent. The idle pad needs only the ordinary lease timer.
static void scheduleWatchLocked(FILTER* f,ULONGLONG t) {
    ULONGLONG due=f->enabled ? f->expiry : f->drain;
    if (f->enabled && f->escape && f->escape<due) due=f->escape;
    if (f->enabled && f->pad.active) {
        const ULONGLONG check=t+heldCheckMs*ticksPerMs;
        if (check<due) due=check;
    }
    if (due>t) WdfTimerStart(f->watch,-static_cast<LONGLONG>(due-t));
}

void TpWatchdog(WDFTIMER timer) {
    auto f=FilterState(WdfTimerGetParentObject(timer));
    KIRQL irql;
    KeAcquireSpinLock(&gate,&irql);
    ULONGLONG t=KeQueryInterruptTime();
    expireLocked(f,t);
    scheduleWatchLocked(f,t);
    KeReleaseSpinLock(&gate,irql);
}

// Incoming report ownership stays with HIDClass. Only the matching
// touchscreen report ID can be neutralized. An unsupported frame
// goes upstream untouched and cancels forwarding.
static void reportLocked(FILTER* f, PUCHAR buf, ULONG size) {
    if (!f->powered || !f->layoutOk || (!f->owner && !f->drain)) return;
    ULONGLONG t=KeQueryInterruptTime();
    expireLocked(f,t);
    // Enforce the deadline on the read path even if the timer runs late.
    if (!f->owner && !f->drain) return;
    // If we consumed the first packet of a hybrid frame, do not expose
    // an orphan continuation to HIDClass after a timeout or decode fault.
    // Never hide a fresh, unrelated or ambiguous packet on this path.
    bool tail=false;
    if (f->hidden && f->parser.hasScan && size==f->parser.reportBytes &&
        buf[0]==f->parser.reportId) {
        ULONG count=0,scan=0;
        tail=tp_hid_detail::value(&f->parser,buf,0,0x0d,0x54,&count) && count==0 &&
             tp_hid_detail::value(&f->parser,buf,0,0x0d,0x56,&scan) && scan==f->parser.scan;
    }
    f->rotation.begin(!f->fingers && !f->partial && !f->pad.active && !f->drain);
    TP_FRAME frame{};
    auto result=TpParseReport(&f->parser,buf,size,&frame);
    if (result==TpUnrelated) return;
    if (result==TpInvalid || frame.count>RTL_NUMBER_OF(frame.fingers)) {
        if (tail) TpNeutralize(&f->parser,buf,size);
        stopLocked(f,STATUS_DATA_ERROR);
        clearInputLocked(f);
        return;
    }
    f->partial=(result==TpPartial);
    f->hidden=f->partial && (f->enabled || f->drain || tail);
    if (!f->partial) {
        f->fingers=0;
        for (ULONG i=0;i<frame.count;i++)
            if (frame.fingers[i].down) ++f->fingers;
        if (f->fingers && !f->drain && !tail && !f->enabled) f->seen=TRUE;
    }
    if (f->drain) {
        TpNeutralize(&f->parser,buf,size);
        if (!f->partial && !f->fingers) {
            f->drain=0;
            if (!f->owner) clearInputLocked(f);
        }
        return;
    }
    if (!f->enabled) {
        if (tail) TpNeutralize(&f->parser,buf,size);
        return;
    }
    if (!f->partial) {
        const bool startEscape=f->fingers>=5 && !f->escape;
        if (startEscape) f->escape=t+escapeMs*ticksPerMs;
        else if (f->fingers<5) f->escape=0;
        const bool wasActive=f->pad.active!=FALSE;
        BOOLEAN submitted=FALSE;
        TpOrient(frame,f->transform);
        f->rotation.apply(frame,f->pad.width10,f->pad.height10);
        NTSTATUS status=TpVhfSubmit(&f->pad,&frame,&submitted);
        if (!NT_SUCCESS(status)) {
            // Host deselection can race report construction. In that case
            // don't turn an existing gesture into a fresh on-screen tap.
            const bool drain=status==STATUS_DEVICE_NOT_READY && (wasActive || tail);
            if (tail || drain) TpNeutralize(&f->parser,buf,size);
            stopLocked(f,status,drain);
            return;
        }
        if (submitted) ++f->frames;
        if (startEscape || (!wasActive && f->pad.active)) scheduleWatchLocked(f,t);
    }
    TpNeutralize(&f->parser,buf,size);
}

void TpReadDone(WDFREQUEST request, WDFIOTARGET, PWDF_REQUEST_COMPLETION_PARAMS params,
                WDFCONTEXT context) {
    const NTSTATUS status=params->IoStatus.Status;
    const ULONG_PTR n=params->IoStatus.Information;
    auto f=static_cast<FILTER*>(context);
    PVOID data=nullptr;
    NTSTATUS map=STATUS_INVALID_BUFFER_SIZE;
    if (NT_SUCCESS(status) && n && n<=1024)
        map=WdfRequestRetrieveOutputBuffer(request,n,&data,nullptr);
    KIRQL irql;
    KeAcquireSpinLock(&gate,&irql);
    if (f->owner) ++f->reads;
    if (NT_SUCCESS(status) && NT_SUCCESS(map) && data)
        reportLocked(f,static_cast<PUCHAR>(data),static_cast<ULONG>(n));
    else if (f->owner || f->drain) {
        stopLocked(f,NT_SUCCESS(status) ? map : status);
        clearInputLocked(f);
    }
    KeReleaseSpinLock(&gate,irql);
    WdfRequestCompleteWithInformation(request,status,n);
}

void TpRead(WDFQUEUE queue,WDFREQUEST request,size_t) {
    WDFDEVICE device=WdfIoQueueGetDevice(queue);
    WdfRequestFormatRequestUsingCurrentType(request);
    WdfRequestSetCompletionRoutine(request,TpReadDone,FilterState(device));
    if (!WdfRequestSend(request,WdfDeviceGetIoTarget(device),WDF_NO_SEND_OPTIONS)) {
        NTSTATUS status=WdfRequestGetStatus(request);
        KIRQL irql;
        KeAcquireSpinLock(&gate,&irql);
        auto f=FilterState(device);
        stopLocked(f,status);
        clearInputLocked(f);
        KeReleaseSpinLock(&gate,irql);
        WdfRequestComplete(request,status);
    }
}

// Neither other sessions nor a duplicated handle from another session may
// operate the pad. File operations run at PASSIVE_LEVEL.
static bool localConsole(WDFREQUEST request) {
    ULONG session=MAXULONG;
    return NT_SUCCESS(IoGetRequestorSessionId(WdfRequestWdmGetIrp(request),&session))
        && session!=MAXULONG && session==RtlGetActiveConsoleId();
}

void TpOpen(WDFDEVICE device,WDFREQUEST request,WDFFILEOBJECT file) {
    PCUNICODE_STRING suffix=WdfFileObjectGetFileName(file);
    if ((suffix && suffix->Length) || !localConsole(request)) {
        WdfRequestComplete(request,STATUS_ACCESS_DENIED);
        return;
    }
    NTSTATUS s=STATUS_DEVICE_NOT_CONNECTED;
    KIRQL irql;
    KeAcquireSpinLock(&gate,&irql);
    if (current && current->control==device) {
        if (current->owner) s=STATUS_DEVICE_BUSY;
        else {
            expireLocked(current,KeQueryInterruptTime());
            current->rotation.requested=0;
            current->owner=file;
            current->reads=0;
            s=STATUS_SUCCESS;
        }
    }
    KeReleaseSpinLock(&gate,irql);
    WdfRequestComplete(request,s);
}

void TpClose(WDFFILEOBJECT file) {
    KIRQL irql;
    KeAcquireSpinLock(&gate,&irql);
    if (current && current->owner==file) {
        // Release the virtual contacts immediately. Preserve a pending hybrid
        // frame and the existing lift deadline even if DISABLE preceded close.
        // A legacy enable needs a fresh finger after this drain ends.
        stopLocked(current,STATUS_SUCCESS,true);
        current->owner=nullptr;
        current->seen=FALSE;
        if (!current->drain) clearInputLocked(current);
    }
    KeReleaseSpinLock(&gate,irql);
}

static NTSTATUS commandLocked(FILTER* f,ULONG code,TP_STATUS* out) {
    const ULONGLONG t=KeQueryInterruptTime();
    expireLocked(f,t);
    switch (code) {
        case IOCTL_TP_ENABLE:
        case IOCTL_TP_ENABLE_MOUSE:
            // Mouse activation omits only the previous direct finger sample.
            // Both paths share the same readiness, lift and lease checks.
            if (!f->layoutOk || !outputReady(f) || !f->watch ||
                (code==IOCTL_TP_ENABLE && !f->seen)) return STATUS_DEVICE_NOT_READY;
            if (f->fingers || f->partial || f->drain) return STATUS_DEVICE_BUSY;
            if (!f->enabled) {
                f->frames=0;
                f->error=STATUS_SUCCESS;
                f->enabled=TRUE;
                f->escape=0;
                f->expiry=t+TP_LEASE_MS*ticksPerMs;
                WdfTimerStart(f->watch,WDF_REL_TIMEOUT_IN_MS(TP_LEASE_MS));
            }
            break;
        case IOCTL_TP_ROTATE_0:
        case IOCTL_TP_ROTATE_90:
        case IOCTL_TP_ROTATE_180:
        case IOCTL_TP_ROTATE_270:
            f->rotation.requested=static_cast<UCHAR>(code==IOCTL_TP_ROTATE_90 ? 1 :
                code==IOCTL_TP_ROTATE_180 ? 2 : code==IOCTL_TP_ROTATE_270 ? 3 : 0);
            break;
        case IOCTL_TP_DISABLE:
            stopLocked(f,STATUS_SUCCESS,true);
            break;
        case IOCTL_TP_PING:
            if (f->enabled) f->expiry=t+TP_LEASE_MS*ticksPerMs;
            break;
        case IOCTL_TP_STATUS:
            break;
        default: return STATUS_INVALID_DEVICE_REQUEST;
    }
    const bool ready=outputReady(f);
    out->version=TP_ABI_VERSION;
    out->flags=TP_MOUSE_OK | TP_ROTATION_OK | TP_SQUARE_OK
              | (f->layoutOk && ready && f->watch ? TP_READY : 0u)
              | (f->enabled ? TP_ENABLED : 0u)
              | (f->layoutOk ? TP_LAYOUT_OK : 0u)
              | (ready ? TP_OUTPUT_OK : 0u)
              | (f->powered ? TP_POWERED : 0u)
              | (f->seen ? TP_SEEN : 0u)
              | (f->fingers || f->partial || f->drain ? TP_CONTACTS : 0u);
    out->error=static_cast<ULONG>(f->error);
    out->reads=f->reads;
    out->frames=f->frames;
    return STATUS_SUCCESS;
}

void TpControl(WDFQUEUE queue,WDFREQUEST request,size_t,size_t input,ULONG code) {
    if (input || (code!=IOCTL_TP_ROTATE_0 && code!=IOCTL_TP_ROTATE_90 &&
                  code!=IOCTL_TP_ROTATE_180 && code!=IOCTL_TP_ROTATE_270 &&
                  code!=IOCTL_TP_STATUS && code!=IOCTL_TP_PING &&
                  code!=IOCTL_TP_ENABLE && code!=IOCTL_TP_ENABLE_MOUSE && code!=IOCTL_TP_DISABLE)) {
        WdfRequestComplete(request,STATUS_INVALID_DEVICE_REQUEST);
        return;
    }
    PVOID buffer=nullptr;
    NTSTATUS s=WdfRequestRetrieveOutputBuffer(request,sizeof(TP_STATUS),&buffer,nullptr);
    if (!NT_SUCCESS(s)) { WdfRequestComplete(request,s); return; }
    WDFFILEOBJECT file=WdfRequestGetFileObject(request);
    WDFDEVICE device=WdfIoQueueGetDevice(queue);
    bool console=localConsole(request);
    KIRQL irql;
    KeAcquireSpinLock(&gate,&irql);
    if (!current || current->control!=device) s=STATUS_DEVICE_NOT_CONNECTED;
    else if (!file || current->owner!=file) s=STATUS_ACCESS_DENIED;
    else if (!console) {
        stopLocked(current,STATUS_ACCESS_DENIED,true);
        s=STATUS_ACCESS_DENIED;
    } else s=commandLocked(current,code,static_cast<TP_STATUS*>(buffer));
    KeReleaseSpinLock(&gate,irql);
    WdfRequestCompleteWithInformation(request,s,NT_SUCCESS(s) ? sizeof(TP_STATUS) : 0);
}

static NTSTATUS makeController(WDFDRIVER driver,FILTER* f) {
    DECLARE_CONST_UNICODE_STRING(access,L"D:P(A;;GA;;;SY)(A;;GA;;;BA)");
    DECLARE_CONST_UNICODE_STRING(name,L"\\Device\\TouchPTPPortable");
    DECLARE_CONST_UNICODE_STRING(link,L"\\DosDevices\\Global\\TouchPTPPortable");
    PWDFDEVICE_INIT init=WdfControlDeviceInitAllocate(driver,&access);
    if (!init) return STATUS_INSUFFICIENT_RESOURCES;
    NTSTATUS s=WdfDeviceInitAssignName(init,&name);
    if (!NT_SUCCESS(s)) { WdfDeviceInitFree(init); return s; }
    WdfDeviceInitSetExclusive(init,TRUE);
    WdfDeviceInitSetCharacteristics(init,FILE_DEVICE_SECURE_OPEN,TRUE);
    WDF_FILEOBJECT_CONFIG fc;
    WDF_FILEOBJECT_CONFIG_INIT(&fc,TpOpen,WDF_NO_EVENT_CALLBACK,TpClose);
    WdfDeviceInitSetFileObjectConfig(init,&fc,WDF_NO_OBJECT_ATTRIBUTES);
    WDF_OBJECT_ATTRIBUTES attr;
    WDF_OBJECT_ATTRIBUTES_INIT(&attr);
    attr.ExecutionLevel=WdfExecutionLevelPassive;
    WDFDEVICE c=nullptr;
    s=WdfDeviceCreate(&init,&attr,&c);
    if (!NT_SUCCESS(s)) { if (init) WdfDeviceInitFree(init); return s; }
    WDF_IO_QUEUE_CONFIG q;
    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&q,WdfIoQueueDispatchSequential);
    q.PowerManaged=WdfFalse;
    q.EvtIoDeviceControl=TpControl;
    s=WdfIoQueueCreate(c,&q,WDF_NO_OBJECT_ATTRIBUTES,WDF_NO_HANDLE);
    if (NT_SUCCESS(s)) s=WdfDeviceCreateSymbolicLink(c,&link);
    if (!NT_SUCCESS(s)) { WdfObjectDelete(c); return s; }
    KIRQL irql;
    KeAcquireSpinLock(&gate,&irql);
    f->control=c;
    current=f;
    KeReleaseSpinLock(&gate,irql);
    WdfControlFinishInitializing(c);
    return STATUS_SUCCESS;
}

static const TP_PROFILE* bindingFor(WDFDEVICE device) {
    WCHAR ids[512]{};
    ULONG bytes=0;
    NTSTATUS s=IoGetDeviceProperty(WdfDeviceWdmGetPhysicalDevice(device),
        DevicePropertyHardwareID,sizeof(ids),ids,&bytes);
    if(!NT_SUCCESS(s) || bytes>sizeof(ids) || bytes%sizeof(WCHAR)) return nullptr;
    return TpFindBinding(ids,static_cast<ULONG>(bytes/sizeof(WCHAR)),TpBindings);
}

static NTSTATUS fetch(WDFDEVICE device,ULONG code,PVOID buffer,ULONG size) {
    WDF_MEMORY_DESCRIPTOR out;
    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&out,buffer,size);
    WDF_REQUEST_SEND_OPTIONS opt;
    WDF_REQUEST_SEND_OPTIONS_INIT(&opt,WDF_REQUEST_SEND_OPTION_IGNORE_TARGET_STATE);
    WDF_REQUEST_SEND_OPTIONS_SET_TIMEOUT(&opt,WDF_REL_TIMEOUT_IN_MS(1500));
    ULONG_PTR done=0;
    NTSTATUS s=WdfIoTargetSendIoctlSynchronously(WdfDeviceGetIoTarget(device),
        WDF_NO_HANDLE,code,nullptr,&out,&opt,&done);
    if (!NT_SUCCESS(s)) return s;
    return done==size ? STATUS_SUCCESS : STATUS_INFO_LENGTH_MISMATCH;
}

static NTSTATUS getLayout(WDFDEVICE device,FILTER* f,const TP_PROFILE* rule) {
    if (!rule) return STATUS_NO_SUCH_DEVICE;
    HID_COLLECTION_INFORMATION ci{};
    NTSTATUS s=fetch(device,IOCTL_HID_GET_COLLECTION_INFORMATION,&ci,sizeof(ci));
    if (!NT_SUCCESS(s)) return s;
    if (ci.VendorID!=rule->vid || (!rule->z13 && ci.ProductID!=rule->pid) || !ci.DescriptorSize || ci.DescriptorSize>65536)
        return STATUS_NOT_SUPPORTED;
    f->ppd=static_cast<PHIDP_PREPARSED_DATA>(
        ExAllocatePool2(POOL_FLAG_NON_PAGED,ci.DescriptorSize,poolTag));
    if (!f->ppd) return STATUS_INSUFFICIENT_RESOURCES;
    s=fetch(device,IOCTL_HID_GET_COLLECTION_DESCRIPTOR,f->ppd,ci.DescriptorSize);
    if (!NT_SUCCESS(s)) return s;
    s=TpParserInit(&f->parser,f->ppd);
    if(!NT_SUCCESS(s)) return s;
    return TpPrepareProfile(*rule,ci.VendorID,ci.ProductID,f->parser) ? STATUS_SUCCESS : STATUS_NOT_SUPPORTED;
}

NTSTATUS TpPrepare(WDFDEVICE device,WDFCMRESLIST,WDFCMRESLIST) {
    auto f=FilterState(device);
    // Do not publish readiness until the entire state has been initialized.
    // Preparation failures keep the filter in pass-through mode.
    if (!f->control || !f->watch) return STATUS_SUCCESS;
    const TP_PROFILE* rule=bindingFor(device);
    NTSTATUS s=getLayout(device,f,rule);
    const bool layout=rule && NT_SUCCESS(s);
    if (layout) s=TpVhfInit(&f->pad,device,rule->width10,rule->height10);
    KIRQL irql;
    KeAcquireSpinLock(&gate,&irql);
    f->layoutOk=layout;
    f->vhfCreated=layout && NT_SUCCESS(s);
    f->transform=layout ? rule->transform : 0;
    f->pad.elan32=static_cast<BOOLEAN>(f->vhfCreated && rule->z13);
    f->error=s;
    KeReleaseSpinLock(&gate,irql);
    return STATUS_SUCCESS;
}

NTSTATUS TpEnter(WDFDEVICE device,WDF_POWER_DEVICE_STATE) {
    auto f=FilterState(device);
    KIRQL irql;
    KeAcquireSpinLock(&gate,&irql);
    f->powered=TRUE;
    KeReleaseSpinLock(&gate,irql);
    return STATUS_SUCCESS;
}

static void quiesce(FILTER* f) {
    KIRQL irql;
    KeAcquireSpinLock(&gate,&irql);
    stopLocked(f,STATUS_SUCCESS);
    f->powered=FALSE;
    clearInputLocked(f);
    KeReleaseSpinLock(&gate,irql);
    if (f->watch) WdfTimerStop(f->watch,TRUE);
}

NTSTATUS TpExit(WDFDEVICE device,WDF_POWER_DEVICE_STATE) {
    quiesce(FilterState(device));
    return STATUS_SUCCESS;
}

NTSTATUS TpRelease(WDFDEVICE device,WDFCMRESLIST) {
    auto f=FilterState(device);
    quiesce(f);
    KIRQL irql;
    KeAcquireSpinLock(&gate,&irql);
    bool cleanup=f->vhfCreated!=FALSE;
    f->vhfCreated=FALSE;
    f->layoutOk=FALSE;
    f->transform=0;
    KeReleaseSpinLock(&gate,irql);
    if (cleanup) TpVhfCleanup(&f->pad);
    if (f->ppd) ExFreePoolWithTag(f->ppd,poolTag);
    f->ppd=nullptr;
    RtlZeroMemory(&f->parser,sizeof(f->parser));
    return STATUS_SUCCESS;
}

void TpCleanup(WDFOBJECT obj) {
    auto f=FilterState(obj);
    KIRQL irql;
    KeAcquireSpinLock(&gate,&irql);
    if (current==f) current=nullptr;
    WDFDEVICE c=f->control;
    f->control=nullptr;
    KeReleaseSpinLock(&gate,irql);
    if (c) WdfObjectDelete(c);
}

NTSTATUS TpAdd(WDFDRIVER driver,PWDFDEVICE_INIT init) {
    WdfFdoInitSetFilter(init);
    WDF_PNPPOWER_EVENT_CALLBACKS events;
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&events);
    events.EvtDevicePrepareHardware=TpPrepare;
    events.EvtDeviceReleaseHardware=TpRelease;
    events.EvtDeviceD0Entry=TpEnter;
    events.EvtDeviceD0Exit=TpExit;
    WdfDeviceInitSetPnpPowerEventCallbacks(init,&events);
    WDF_OBJECT_ATTRIBUTES attr;
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attr,FILTER);
    attr.EvtCleanupCallback=TpCleanup;
    WDFDEVICE device=nullptr;
    NTSTATUS s=WdfDeviceCreate(&init,&attr,&device);
    if (!NT_SUCCESS(s)) return s;
    auto f=FilterState(device);
    WDF_TIMER_CONFIG timer;
    WDF_TIMER_CONFIG_INIT(&timer,TpWatchdog);
    timer.AutomaticSerialization=FALSE;
    WDF_OBJECT_ATTRIBUTES_INIT(&attr);
    attr.ParentObject=device;
    s=WdfTimerCreate(&timer,&attr,&f->watch);
    if (!NT_SUCCESS(s)) return STATUS_SUCCESS;
    // Filter only IRP_MJ_READ. Other operations transparently pass through.
    WDF_IO_QUEUE_CONFIG q;
    WDF_IO_QUEUE_CONFIG_INIT(&q,WdfIoQueueDispatchParallel);
    q.PowerManaged=WdfFalse;
    q.EvtIoRead=TpRead;
    WDFQUEUE reads=nullptr;
    s=WdfIoQueueCreate(device,&q,WDF_NO_OBJECT_ATTRIBUTES,&reads);
    if (!NT_SUCCESS(s)) return STATUS_SUCCESS;
    s=WdfDeviceConfigureRequestDispatching(device,reads,WdfRequestTypeRead);
    if (!NT_SUCCESS(s)) return STATUS_SUCCESS;
    // With no control device there can never be an active lease.
    (void)makeController(driver,f);
    return STATUS_SUCCESS;
}

// A load-only SCM test uses the same signed file as the PnP extension.
// It creates no devices, queues, symbolic links, or HID registrations.
EVT_WDF_DRIVER_UNLOAD TpProbeUnload;
void TpProbeUnload(WDFDRIVER) {}

extern "C" NTSTATUS DriverEntry(PDRIVER_OBJECT driver,PUNICODE_STRING registry) {
    if (!registry || registry->Length%sizeof(WCHAR)) return STATUS_INVALID_PARAMETER;
    const auto role=TpRole(registry->Buffer,registry->Length/sizeof(WCHAR));
    WDF_DRIVER_CONFIG config;
    if (role==TpEntryRole::Probe) {
        WDF_DRIVER_CONFIG_INIT(&config,WDF_NO_EVENT_CALLBACK);
        config.DriverInitFlags |= WdfDriverInitNonPnpDriver;
        config.EvtDriverUnload=TpProbeUnload;
    } else if (role==TpEntryRole::Filter) {
        KeInitializeSpinLock(&gate);
        WDF_DRIVER_CONFIG_INIT(&config,TpAdd);
    } else {
        return STATUS_INVALID_DEVICE_REQUEST;
    }
    return WdfDriverCreate(driver,registry,WDF_NO_OBJECT_ATTRIBUTES,&config,WDF_NO_HANDLE);
}
