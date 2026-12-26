// VHF output for a Windows Precision Touchpad. The HID class driver
// negotiates mode 3. No mouse emulation, haptic feedback or mechanical button.
// Protocol: learn.microsoft.com/windows-hardware/design/component-guidelines/
// touchpad-windows-precision-touchpad-collection and touchpad-configuration-collection.
#include "TouchVhf.h"
#include "TouchReport.h"
#if !defined(TP_VHF_TEST) || defined(_KERNEL_MODE)
#include <vhf.h>
#endif

namespace {
constexpr UCHAR Pad=TpPadReportId, Capabilities=2, Certification=3, Mode=4, Selective=5;
static_assert(TpMaxContacts==5, "Adjust the five Finger collections and capabilities together");
static_assert(__is_trivially_copyable(Mapper), "Unexpected mapping ABI");

// Each Finger is a 5-byte logical collection: confidence, tip, six bits
// of ID, then little-endian X and Y. Each axis is normalized to 0..65535.
// The 288 x 288 mm reference template is patched in each device's own copy.
// The physical ranges use hundredths of a centimetre. PUSH/POP delimit units.
#define TP_CONTACT \
    0x09,0x22, 0xA1,0x02, 0xA4, \
    0x15,0x00, 0x25,0x01, 0x09,0x47, 0x09,0x42, 0x75,0x01, 0x95,0x02, 0x81,0x02, \
    0x09,0x51, 0x25,0x04, 0x75,0x06, 0x95,0x01, 0x81,0x02, \
    0x05,0x01, 0x27,0xFF,0xFF,0x00,0x00, 0x35,0x00, 0x65,0x11, 0x55,0x0E, \
    0x75,0x10, 0x09,0x30, 0x46,0x40,0x0B, 0x81,0x02, \
    0x09,0x31, 0x46,0x40,0x0B, 0x81,0x02, 0xB4,0xC0

constexpr UCHAR descriptorTemplate[] = {
    0x05,0x0D, 0x09,0x05, 0xA1,0x01, 0x85,Pad, 0x15,0x00,
    TP_CONTACT, TP_CONTACT, TP_CONTACT, TP_CONTACT, TP_CONTACT,
    // Scan Time in 100 us units, Contact Count includes lifts. Buttons stay up.
    0xA4, 0x09,0x56, 0x27,0xFF,0xFF,0x00,0x00, 0x47,0xFF,0xFF,0x00,0x00,
    0x66,0x01,0x10, 0x55,0x0C, 0x75,0x10, 0x95,0x01, 0x81,0x02, 0xB4,
    0x09,0x54, 0x25,0x05, 0x75,0x08, 0x95,0x01, 0x81,0x02,
    0x05,0x09, 0x19,0x01, 0x29,0x03, 0x25,0x01, 0x75,0x01, 0x95,0x03,
    0x81,0x02, 0x95,0x05, 0x81,0x03,
    // Capabilities: Contact Count Maximum, Button Type.
    0x05,0x0D, 0x85,Capabilities, 0x09,0x55, 0x09,0x59, 0x25,0x0F, 0x75,0x04,
    0x95,0x02, 0xB1,0x02,
    // 256-byte certification-status feature, explicitly uncertified.
    0x06,0x00,0xFF, 0x85,Certification, 0x09,0xC5, 0x26,0xFF,0x00,
    0x75,0x08, 0x96,0x00,0x01, 0xB1,0x02, 0xC0,
    // Configuration TLC. Input Mode and Selective Reporting each use one byte.
    0x05,0x0D, 0x09,0x0E, 0xA1,0x01, 0x85,Mode, 0x09,0x22, 0xA1,0x02,
    0x09,0x52, 0x15,0x00, 0x25,0x0A, 0x75,0x08, 0x95,0x01, 0xB1,0x02, 0xC0,
    0x09,0x22, 0xA1,0x00, 0x85,Selective, 0x09,0x57, 0x09,0x58, 0x25,0x01,
    0x75,0x01, 0x95,0x02, 0xB1,0x02, 0x95,0x06, 0xB1,0x03, 0xC0,0xC0
};
#undef TP_CONTACT

// Only replace the two little-endian Physical Maximum payloads in each
// finger collection. Check the item boundaries and the original values
// at compile time so changes to the report template cannot shift a write.
constexpr unsigned firstX=57, firstY=64, contactStride=60;
constexpr bool geometryMatchesTemplate() {
    for(unsigned i=0;i<TpMaxContacts;++i) {
        const unsigned x=firstX+contactStride*i, y=firstY+contactStride*i;
        if(descriptorTemplate[x-3]!=0x09 || descriptorTemplate[x-2]!=0x30 ||
           descriptorTemplate[x-1]!=0x46 || descriptorTemplate[x]!=0x40 ||
           descriptorTemplate[x+1]!=0x0B || descriptorTemplate[y-3]!=0x09 ||
           descriptorTemplate[y-2]!=0x31 || descriptorTemplate[y-1]!=0x46 ||
           descriptorTemplate[y]!=0x40 || descriptorTemplate[y+1]!=0x0B) return false;
    }
    return true;
}
static_assert(sizeof(TP_VHF::descriptor)==sizeof(descriptorTemplate), "Update descriptor storage size");
static_assert(geometryMatchesTemplate(), "Review Physical Maximum offsets for all fingers");

// Bits 0-1: mode, 2: surface, 3: buttons, 4-30: disable epoch.
// A quick host disable/re-enable must never reconnect two contact lifetimes.
constexpr ULONG EpochMask=0x7ffffff0u;
ULONG snapshot(TP_VHF* s) {
    return static_cast<ULONG>(InterlockedCompareExchange(&s->host,0,0));
}
bool ready(const TP_VHF* s, ULONG word) {
    return s->handle && !s->failed && (word & 7u)==7u &&
           (!s->active || (word & EpochMask)==s->streamEpoch);
}
void configure(TP_VHF* s, UCHAR id, UCHAR value) {
    for(;;) {
        ULONG old=snapshot(s);
        ULONG bits=old & 15u;
        if(id==Mode) bits=(bits & 12u) | (value==3 ? 3u : 0u);
        else bits=(bits & 3u) | ((value & 3u)<<2);
        ULONG epoch=old & EpochMask;
        if((old & 7u)==7u && (bits & 7u)!=7u) epoch=(epoch+16u)&EpochMask;
        LONG was=InterlockedCompareExchange(&s->host,static_cast<LONG>(bits|epoch),
                                            static_cast<LONG>(old));
        if(static_cast<ULONG>(was)==old) return;
    }
}

EVT_VHF_ASYNC_OPERATION getFeature;
EVT_VHF_ASYNC_OPERATION setFeature;

_Use_decl_annotations_
void getFeature(PVOID context, VHFOPERATIONHANDLE operation, PVOID, PHID_XFER_PACKET packet) {
    auto s=static_cast<TP_VHF*>(context);
    NTSTATUS status=STATUS_NOT_SUPPORTED;
    const UCHAR id=packet->reportId;
    if(id==Capabilities || id==Certification || id==Mode || id==Selective) {
        const ULONG required=(id==Certification ? 257u : 2u);
        PUCHAR p=packet->reportBuffer;
        if(!p || packet->reportBufferLen<required) status=STATUS_BUFFER_TOO_SMALL;
        else {
            // The caller can supply a TLC-sized buffer for a shorter report.
            // No vendor credentials or private data are provided.
            RtlZeroMemory(p,packet->reportBufferLen);
            p[0]=id;
            if(id==Capabilities) p[1]=0x25; // five contacts, discrete (non-clicking) pad
            else if(id==Mode) p[1]=static_cast<UCHAR>(snapshot(s)&3u);
            else if(id==Selective) p[1]=static_cast<UCHAR>((snapshot(s)>>2)&3u);
            status=STATUS_SUCCESS;
        }
    }
    VhfAsyncOperationComplete(operation,status);
}

_Use_decl_annotations_
void setFeature(PVOID context, VHFOPERATIONHANDLE operation, PVOID, PHID_XFER_PACKET packet) {
    const UCHAR id=packet->reportId;
    NTSTATUS status=STATUS_NOT_SUPPORTED;
    if(id==Mode || id==Selective) {
        if(!packet->reportBuffer || packet->reportBufferLen<2u) status=STATUS_BUFFER_TOO_SMALL;
        else if(packet->reportBuffer[0]!=id) status=STATUS_INVALID_PARAMETER;
        else {
            // Never take the filter lock from VHF. The input path and watchdog
            // see a disabled host via Ready, release all slots and disarm.
            configure(static_cast<TP_VHF*>(context),id,packet->reportBuffer[1]);
            status=STATUS_SUCCESS;
        }
    }
    VhfAsyncOperationComplete(operation,status);
}

NTSTATUS send(TP_VHF* s, ULONG epoch, const TP_FRAME* sensor, BOOLEAN* submitted) {
    Mapper m{};
    RtlCopyMemory(&m,s->mapping,sizeof(m));
    // Commit the clock and slot mapping together, only after VHF accepts
    // the report. A rejected or empty frame cannot shift the next delta.
    TP_SCAN_CLOCK next=s->clock;
    ULONGLONG arrival=0;
    if(sensor && !(sensor->hasScan && sensor->useSensorTime)) {
        ULONG64 qpc;
        const ULONGLONG host=KeQueryInterruptTimePrecise(&qpc);
        arrival=next.next(sensor->scan,host,s->elan32 && sensor->hasScan)*1000u;
    } else next.idle();
    TP_REPORT out{};
    if(!TpBuildReport(m,sensor,s->clock.ticks,arrival,out)) return STATUS_INVALID_PARAMETER;
    if(out.bytes[28]) {
        // A feature callback can disable the surface while we encode the
        // frame, even before the first finger has been committed. Recheck
        // just before submission. A forced all-up must still be allowed.
        if(sensor) {
            const ULONG word=snapshot(s);
            if(!ready(s,word) || (word & EpochMask)!=epoch)
                return STATUS_DEVICE_NOT_READY;
        }
        // VHF handles buffering. This report storage may be reused on return.
        HID_XFER_PACKET packet{out.bytes,TpReportBytes,Pad};
        NTSTATUS status=VhfReadReportSubmit(s->handle,&packet);
        if(!NT_SUCCESS(status)) return status; // Retain previous slots for release.
        next.ticks=out.ticks;
        s->clock=next;
        if(submitted) *submitted=TRUE;
    }
    RtlCopyMemory(s->mapping,&m,sizeof(m));
    s->active=static_cast<BOOLEAN>(m.active()!=0);
    if(!s->active) s->clock.idle();
    s->streamEpoch=epoch;
    return STATUS_SUCCESS;
}
} // namespace

NTSTATUS TpVhfInit(TP_VHF* s, WDFDEVICE device, USHORT width10, USHORT height10) {
    // Limit both values to the positive range of a two-byte signed item.
    if(!s || !width10 || !height10 || width10>32767 || height10>32767)
        return STATUS_INVALID_PARAMETER;
    RtlZeroMemory(s,sizeof(*s));
    s->width10=width10;
    s->height10=height10;
    const USHORT side=width10>height10 ? width10 : height10;
    RtlCopyMemory(s->descriptor,descriptorTemplate,sizeof(descriptorTemplate));
    for(unsigned i=0;i<TpMaxContacts;++i) {
        TpPut16(s->descriptor+firstX+contactStride*i,side);
        TpPut16(s->descriptor+firstY+contactStride*i,side);
    }
    Mapper initial{};
    RtlCopyMemory(s->mapping,&initial,sizeof(initial));
    s->host=12; // Switches on. Wait for explicit host selection of mode 3.
    VHF_CONFIG config;
    VHF_CONFIG_INIT(&config,WdfDeviceWdmGetDeviceObject(device),
                    static_cast<USHORT>(sizeof(s->descriptor)),s->descriptor);
    config.VhfClientContext=s;
    config.EvtVhfAsyncOperationGetFeature=getFeature;
    config.EvtVhfAsyncOperationSetFeature=setFeature;
    // Prototype identities. Do not copy the physical manufacturer's VID/PID.
    config.ProductID=0x7056;
    config.VersionNumber=3;
    VHFHANDLE handle=nullptr;
    NTSTATUS status=VhfCreate(&config,&handle);
    if(!NT_SUCCESS(status)) return status;
    s->handle=handle;
    status=VhfStart(handle);
    if(!NT_SUCCESS(status)) {
        VhfDelete(handle,TRUE);
        s->handle=nullptr;
    }
    return status;
}

BOOLEAN TpVhfReady(TP_VHF* s) {
    return static_cast<BOOLEAN>(ready(s,snapshot(s)));
}

NTSTATUS TpVhfSubmit(TP_VHF* s,const TP_FRAME* frame,BOOLEAN* submitted) {
    if(!submitted) return STATUS_INVALID_PARAMETER;
    *submitted=FALSE;
    if(!frame) return STATUS_INVALID_PARAMETER;
    ULONG word=snapshot(s);
    if(!ready(s,word)) return STATUS_DEVICE_NOT_READY;
    return send(s,word&EpochMask,frame,submitted);
}

void TpVhfRelease(TP_VHF* s) {
    if(s->handle && s->active) {
        NTSTATUS status=send(s,s->streamEpoch,nullptr,nullptr);
        if(!NT_SUCCESS(status)) s->failed=TRUE; // Direct touch only until PnP restart.
    }
    Mapper initial{};
    RtlCopyMemory(s->mapping,&initial,sizeof(initial));
    s->active=FALSE;
    s->clock.idle();
}

void TpVhfCleanup(TP_VHF* s) {
    if(!s->handle) return;
    TpVhfRelease(s);
    VhfDelete(s->handle,TRUE); // All feature callbacks complete before context reuse.
    s->handle=nullptr;
}
