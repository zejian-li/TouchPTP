// Build via FilterTests.py. Reuse the fake HID capabilities and fake VHF
// transport. The parser, mapper, VHF adapter and filter callbacks are real.
// No kernel, PnP installation, ACL enforcement or concurrency is emulated.
#define main ParserTestsMain
#ifdef TP_X1_FILTER_TEST
#include "../../tests/WacomTests.cpp"
using FakeDevice=Device;
#else
#include "../../hid/TouchParserTests.cpp"
#endif
#undef main
#undef RtlZeroMemory
#include "FilterVhf.inc"
#include "../TouchVhf.cpp"
#include <cwchar>
#include <cwctype>
#include <new>

constexpr ULONG FILE_DEVICE_UNKNOWN=0x22, FILE_READ_DATA=1, FILE_WRITE_DATA=2, METHOD_BUFFERED=0;
#define CTL_CODE(t,f,m,a) (((t)<<16)|((a)<<14)|((f)<<2)|(m))
#include "../TouchPtpIo.h"
#include "../Rotation.h"
#include "../TouchProfile.h"
#include "../Bindings.h"

using ULONG_PTR=std::uintptr_t;
using LONGLONG=std::int64_t;
using KSPIN_LOCK=bool;
using KIRQL=UCHAR;
using WCHAR=wchar_t;
using WDF_POWER_DEVICE_STATE=int;
using WDFCONTEXT=PVOID;
using WDFIOTARGET=PVOID;
using WDFQUEUE=PVOID;
using WDFOBJECT=PVOID;
using WDFCMRESLIST=PVOID;
struct UNICODE_STRING {size_t Length; const WCHAR* Buffer;};
using PCUNICODE_STRING=const UNICODE_STRING*;
using WDFFILEOBJECT=UNICODE_STRING*;
#define DECLARE_CONST_UNICODE_STRING(name,value) const UNICODE_STRING name{sizeof(value)-sizeof(WCHAR),value}
#define RTL_NUMBER_OF(a) (sizeof(a)/sizeof((a)[0]))
#define WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(type,name) type* name(PVOID p){return static_cast<type*>(p);}
constexpr ULONG MAXULONG=UINT32_MAX, POOL_FLAG_NON_PAGED=1, DevicePropertyHardwareID=2;
constexpr ULONG IOCTL_HID_GET_COLLECTION_INFORMATION=3, IOCTL_HID_GET_COLLECTION_DESCRIPTOR=4;
constexpr ULONG WDF_REQUEST_SEND_OPTION_IGNORE_TARGET_STATE=1;
constexpr PVOID WDF_NO_SEND_OPTIONS=nullptr, WDF_NO_HANDLE=nullptr;
constexpr NTSTATUS STATUS_IO_TIMEOUT=-10, STATUS_CANCELLED=-11, STATUS_DATA_ERROR=-12,
    STATUS_INVALID_BUFFER_SIZE=-13, STATUS_ACCESS_DENIED=-14, STATUS_DEVICE_NOT_CONNECTED=-15,
    STATUS_DEVICE_BUSY=-16, STATUS_INVALID_DEVICE_REQUEST=-17, STATUS_INFO_LENGTH_MISMATCH=-18,
    STATUS_NO_SUCH_DEVICE=-19, STATUS_INSUFFICIENT_RESOURCES=-20;

bool locked=false;
void KeAcquireSpinLock(KSPIN_LOCK* lock,KIRQL* prev) {
    CHECK(!*lock && !locked); *lock=locked=true; *prev=0;
}
void KeReleaseSpinLock(KSPIN_LOCK* lock,KIRQL prev) {
    CHECK(*lock && locked && !prev); *lock=locked=false;
}
struct Timer {WDFDEVICE parent; ULONGLONG due;};
using WDFTIMER=Timer*;
ULONGLONG now=10000000;
ULONGLONG KeQueryInterruptTime() {return now;}
LONGLONG WDF_REL_TIMEOUT_IN_MS(ULONGLONG ms) {return -static_cast<LONGLONG>(ms*10000);}
WDFDEVICE WdfTimerGetParentObject(WDFTIMER t) {return t->parent;}
void WdfTimerStart(WDFTIMER t,LONGLONG due) {
    CHECK(locked && due<0); t->due=now+static_cast<ULONGLONG>(-due);
}
void WdfTimerStop(WDFTIMER t,BOOLEAN wait) {CHECK(!locked && wait); t->due=0;}

struct Completion {struct {NTSTATUS Status; ULONG_PTR Information;} IoStatus;};
using PWDF_REQUEST_COMPLETION_PARAMS=Completion*;
struct Request;
using WDFREQUEST=Request*;
using Callback=void (*)(WDFREQUEST,WDFIOTARGET,PWDF_REQUEST_COMPLETION_PARAMS,WDFCONTEXT);
struct Request {
    PVOID data=nullptr;
    size_t bytes=0;
    WDFFILEOBJECT file=nullptr;
    ULONG session=1;
    NTSTATUS map=0,send=0,result=pending;
    ULONG_PTR returned=0;
    Callback done=nullptr;
    PVOID context=nullptr;
    bool formatted=false;
};
PVOID WdfRequestWdmGetIrp(WDFREQUEST r) {return r;}
NTSTATUS IoGetRequestorSessionId(PVOID r,ULONG* s) {*s=static_cast<Request*>(r)->session;return 0;}
ULONG RtlGetActiveConsoleId() {return 1;}
PCUNICODE_STRING WdfFileObjectGetFileName(WDFFILEOBJECT f) {return f;}
WDFFILEOBJECT WdfRequestGetFileObject(WDFREQUEST r) {return r->file;}
WDFDEVICE WdfIoQueueGetDevice(WDFQUEUE q) {return q;}
WDFIOTARGET WdfDeviceGetIoTarget(WDFDEVICE d) {return d;}
void WdfRequestFormatRequestUsingCurrentType(WDFREQUEST r) {r->formatted=true;}
void WdfRequestSetCompletionRoutine(WDFREQUEST r,Callback cb,PVOID ctx) {r->done=cb;r->context=ctx;}
BOOLEAN WdfRequestSend(WDFREQUEST r,WDFIOTARGET,PVOID) {
    CHECK(r->done && r->formatted && !locked); return NT_SUCCESS(r->send);
}
NTSTATUS WdfRequestGetStatus(WDFREQUEST r) {return r->send;}
NTSTATUS WdfRequestRetrieveOutputBuffer(WDFREQUEST r,size_t need,PVOID* out,size_t*) {
    CHECK(!locked && r->result==pending);
    if(r->map) return r->map;
    if(r->bytes<need) return STATUS_BUFFER_TOO_SMALL;
    *out=r->data; return 0;
}
void WdfRequestCompleteWithInformation(WDFREQUEST r,NTSTATUS s,ULONG_PTR n) {
    CHECK(!locked && r->result==pending); r->result=s; r->returned=n;
}
void WdfRequestComplete(WDFREQUEST r,NTSTATUS s) {WdfRequestCompleteWithInformation(r,s,0);}

PVOID WdfDeviceWdmGetPhysicalDevice(WDFDEVICE d) {return d;}
#ifdef TP_X1_FILTER_TEST
constexpr WCHAR x1Ids[]=L"HID\\VEN_WCOM&DEV_511A&Col01\0HID\\WCOM511A&Col01\0";
constexpr WCHAR x1Pen[]=L"HID\\VEN_WCOM&DEV_511A&Col04\0HID\\WCOM511A&Col04\0";
bool pen=false;
NTSTATUS IoGetDeviceProperty(PVOID,ULONG key,size_t cap,WCHAR* ids,ULONG* size) {
    CHECK(!locked && key==DevicePropertyHardwareID);
    *size=static_cast<ULONG>(pen ? sizeof(x1Pen) : sizeof(x1Ids));
    CHECK(*size<=cap);
    std::memcpy(ids,pen ? x1Pen : x1Ids,*size); return 0;
}
#else
const WCHAR fingerId[]=L"HID\\Other\0hid\\ven_elan&dev_9008&col01\0";
const WCHAR penId[]=L"HID\\VEN_ELAN&DEV_9008&Col06\0";
bool pen=false;
bool synthetic=false;
const WCHAR simulatedId[]=L"HID\\VID_FFFF&PID_C001&Col03\0";
// Keep the reference regression usable if a developer builds a subset
// of profiles, or if a new hardware ID sorts before the ELAN entry.
static TP_PROFILE referenceBinding() {
    for(const auto& item:TpBindings) if(item.z13) return item;
    return {L"HID\\VEN_ELAN&DEV_9008&Col01",0x04f3,0,2880,1800,0,0,true};
}
TP_PROFILE testProfiles[]={referenceBinding(),{L"HID\\VID_FFFF&PID_C001&Col03",0xffff,0xc001,2750,1830,3,0,false}};
NTSTATUS IoGetDeviceProperty(PVOID,ULONG key,size_t cap,WCHAR* ids,ULONG* size) {
    CHECK(!locked && key==DevicePropertyHardwareID);
    if(synthetic) {
        *size=sizeof(simulatedId); CHECK(*size<=cap);
        std::memcpy(ids,simulatedId,*size); return 0;
    }
    *size=static_cast<ULONG>(pen ? sizeof(penId) : sizeof(fingerId));
    CHECK(*size<=cap); std::memcpy(ids,pen ? penId : fingerId,*size); return 0;
}
#endif
void RtlInitUnicodeString(UNICODE_STRING* s,WCHAR* text) {*s={std::wcslen(text)*sizeof(WCHAR),text};}
bool RtlEqualUnicodeString(PCUNICODE_STRING a,PCUNICODE_STRING b,BOOLEAN insensitive) {
    CHECK(insensitive);
    if(a->Length!=b->Length) return false;
    for(size_t i=0;i<a->Length/sizeof(WCHAR);++i)
        if(std::towupper(a->Buffer[i])!=std::towupper(b->Buffer[i])) return false;
    return true;
}
struct HID_COLLECTION_INFORMATION {ULONG DescriptorSize;USHORT VendorID,ProductID;};
struct WDF_MEMORY_DESCRIPTOR {PVOID buffer;ULONG size;};
struct WDF_REQUEST_SEND_OPTIONS {ULONG flags;LONGLONG timeout;};
void WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(WDF_MEMORY_DESCRIPTOR* d,PVOID p,ULONG n) {*d={p,n};}
void WDF_REQUEST_SEND_OPTIONS_INIT(WDF_REQUEST_SEND_OPTIONS* o,ULONG flags) {*o={flags,0};}
void WDF_REQUEST_SEND_OPTIONS_SET_TIMEOUT(WDF_REQUEST_SEND_OPTIONS* o,LONGLONG t) {o->timeout=t;}
#ifdef TP_X1_FILTER_TEST
HID_COLLECTION_INFORMATION info{sizeof(FakeDevice),vid,pid};
FakeDevice descriptorMock=layout();
#else
HID_COLLECTION_INFORMATION info{sizeof(FakeDevice),0x04f3,0x9008};
FakeDevice descriptorMock=elanLayout();
#endif
ULONG shortTransfer=0;
int allocations=0,removed=0;
NTSTATUS WdfIoTargetSendIoctlSynchronously(PVOID,PVOID,ULONG code,PVOID in,WDF_MEMORY_DESCRIPTOR* out,
                                           WDF_REQUEST_SEND_OPTIONS* opt,ULONG_PTR* bytes) {
    CHECK(!locked && !in && opt->timeout<0);
    if(code==IOCTL_HID_GET_COLLECTION_INFORMATION) {
        CHECK(out->size==sizeof(info)); std::memcpy(out->buffer,&info,sizeof(info));
    } else {
        CHECK(code==IOCTL_HID_GET_COLLECTION_DESCRIPTOR && out->size==sizeof(descriptorMock));
        std::memcpy(out->buffer,&descriptorMock,sizeof(descriptorMock));
    }
    *bytes=out->size-(code==shortTransfer ? 1 : 0); return 0;
}
PVOID ExAllocatePool2(ULONG flags,ULONG bytes,ULONG) {
    CHECK(!locked && flags==POOL_FLAG_NON_PAGED && bytes==sizeof(FakeDevice));
    ++allocations; return new FakeDevice{};
}
void ExFreePoolWithTag(PVOID p,ULONG) {
    CHECK(!locked && allocations>0); --allocations; delete static_cast<FakeDevice*>(p);
}
void WdfObjectDelete(PVOID obj) {CHECK(!locked && obj); ++removed;}

#ifdef TP_X1_FILTER_TEST
// Use the checked-in table directly for the production X1 path.
#include "FilterCode.inc"
#else
// Substitute this test-only table for the checked-in table while compiling
// these callbacks. Never put synthetic hardware in the generated INF.
#define TpBindings testProfiles
#include "FilterCode.inc"
#undef TpBindings
#endif

FILTER node{};
Timer timer{&node,0};
UNICODE_STRING owner{},other{};
int endpoint;
NTSTATUS openFile(WDFFILEOBJECT file=&owner,ULONG session=1) {
    Request r; r.file=file; r.session=session;
    TpOpen(&endpoint,&r,file); CHECK(r.result!=pending); return r.result;
}
TP_STATUS state{};
NTSTATUS command(ULONG code,WDFFILEOBJECT file=&owner,ULONG session=1,size_t input=0,size_t output=sizeof(state)) {
    Request r; r.data=&state; r.bytes=output; r.file=file; r.session=session;
    TpControl(&endpoint,&r,output,input,code);
    CHECK(r.result!=pending && r.returned==(NT_SUCCESS(r.result) ? sizeof(state) : 0));
    if(NT_SUCCESS(r.result)) CHECK(state.version==TP_ABI_VERSION && (state.flags&TP_MOUSE_OK));
    return r.result;
}
ULONG flags() {
    CHECK(command(IOCTL_TP_STATUS)==0 && state.version==TP_ABI_VERSION); return state.flags;
}
void prepare() {
    CHECK(!allocations && !node.vhfCreated);
    CHECK(TpPrepare(&node,nullptr,nullptr)==0 && TpEnter(&node,0)==0);
}
void release() {
    CHECK(TpExit(&node,0)==0 && TpRelease(&node,nullptr)==0);
    CHECK(!allocations && !node.powered && !node.layoutOk && !node.vhfCreated &&
          !node.ppd && !node.enabled && !timer.due && !node.seen);
}
void advance(ULONGLONG ms) {
    auto until=now+ms*ticksPerMs;
    for(int count=0;timer.due && timer.due<=until;++count) {
        CHECK(count<1000 && timer.due>=now);
        now=timer.due; timer.due=0; TpWatchdog(&timer);
    }
    now=until;
}
#ifndef TP_X1_FILTER_TEST
// No physical wire offsets are assumed. The fake HidP APIs provide values
// from elanLayout(). Check that the entire 61-byte buffer is either retained
// verbatim or neutralized except for its report ID.
void readPacket(bool hidden,UCHAR id=1,NTSTATUS map=0,NTSTATUS status=0,NTSTATUS sendStatus=0,size_t n=61) {
    UCHAR data[61]; std::memset(data,0x55,sizeof(data)); data[0]=id;
    Request r; r.data=data; r.bytes=sizeof(data); r.map=map; r.send=sendStatus;
    TpRead(&node,&r,sizeof(data));
    if(!sendStatus) {
        CHECK(r.result==pending && r.context==&node);
        Completion c{{status,n}}; r.done(&r,&node,&c,r.context);
        CHECK(r.result==status && r.returned==n);
    } else CHECK(r.result==sendStatus && !r.returned);
    CHECK(data[0]==id);
    for(size_t i=1;i<sizeof(data);++i) CHECK(data[i]==(hidden ? 0 : 0x55));
}
void touch(ULONG down,bool hidden) {
    auto& p=node.ppd->elan;
    p.count=down ? down : 1; p.scan+=69;
    for(unsigned i=0;i<5;++i) p.slot[i].tip=i<down;
    readPacket(hidden);
}
void arm() {
    CHECK(!(flags()&TP_ENABLED));
    touch(1,false); CHECK(flags()&TP_SEEN);
    CHECK(command(IOCTL_TP_ENABLE)==STATUS_DEVICE_BUSY);
    touch(0,false);
    CHECK(command(IOCTL_TP_ENABLE)==0 && (state.flags&TP_ENABLED) && !state.frames);
}

// Check all normalized coordinates, including worst-case signed HID
// lengths. Use a 64-bit distance from the ideal centered value, independent
// of the kernel's 32-bit rounding implementation. No step may leave the
// valid range or reverse the direction of the finger.
void scaleChecks() {
    struct Axis { USHORT span,side; };
    const Axis axes[]={{1800,2880},{1830,2750},{2000,2000},{1,32767},{32766,32767}};
    for(auto axis:axes) {
        ULONG prev=0;
        for(ULONG i=0;i<=65535u;++i) {
            const ULONG mapped=TpSquareAxis(i,axis.span,axis.side);
            CHECK(mapped>=prev && mapped<=65535u);
            const auto displacement=(2LL*mapped-65535)*axis.side;
            const auto ideal=(2LL*i-65535)*axis.span;
            CHECK(std::llabs(displacement-ideal)<=axis.side);
            if(axis.span==axis.side) CHECK(mapped==i);
            if(axis.span==1800) CHECK(mapped==((3u*65535u+10u*i+8u)>>4));
            prev=mapped;
        }
    }
    std::puts("Portable scale passed. 327680 positions, including exact Z13 3.4 equivalence.");
}

void protocolChecks() {
    TP_PARSER p{};
    auto d=layout(); // invented two-slot sensor with scalar X/Y and confidence
    CHECK(TpParserInit(&p,&d)==0 && TpProtocolFit(p)==TP_FIT::Candidate);
    const auto tag=TpLayoutTag(p);
    auto& rule=testProfiles[1];
    CHECK(tag && !TpAllow(rule,rule.vid,rule.pid,p));
    rule.layoutTag=tag;
    CHECK(TpAllow(rule,rule.vid,rule.pid,p));
    CHECK(!TpAllow(rule,rule.vid,0,p) && !TpAllow(rule,1,rule.pid,p));
    auto bad=rule;
    bad.width10=0; CHECK(!TpAllow(bad,rule.vid,rule.pid,p));
    bad=rule; bad.height10=32768; CHECK(!TpAllow(bad,rule.vid,rule.pid,p));
    bad=rule; bad.transform=8; CHECK(!TpAllow(bad,rule.vid,rule.pid,p));
    ++p.values[6].PhysicalMax;
    CHECK(TpLayoutTag(p)!=tag && !TpAllow(rule,rule.vid,rule.pid,p));
    --p.values[6].PhysicalMax;
    CHECK(TpLayoutTag(p)==tag);
    p.values[6].UsagePage=0xff34;
    CHECK(TpProtocolFit(p)==TP_FIT::MixedInput);
    d=layout();
    d.buttons[4]=d.buttons[1]; d.buttons[4].UsagePage=9; d.cap.NumberInputButtonCaps=5;
    CHECK(TpParserInit(&p,&d)==0 && TpProtocolFit(p)==TP_FIT::MixedInput);
    d=layout(); d.values[1].NotRange.Usage=0x5E;
    CHECK(TpParserInit(&p,&d)==0 && TpProtocolFit(p)==TP_FIT::NeedsScan);
    d=layout(); d.values[0].LogicalMax=4;
    CHECK(TpParserInit(&p,&d)==0 && TpProtocolFit(p)==TP_FIT::TooFew);
    constexpr auto count=[](const auto& a) {return static_cast<ULONG>(sizeof(a)/sizeof(a[0]));};
    const WCHAR ambiguity[]=L"HID\\VEN_ELAN&DEV_9008&Col01\0HID\\VID_FFFF&PID_C001&Col03\0";
    CHECK(!TpFindBinding(ambiguity,count(ambiguity),testProfiles));
    CHECK(TpFindBinding(simulatedId,count(simulatedId),testProfiles)==&rule);
    CHECK(!TpFindBinding(simulatedId,count(simulatedId)-1,testProfiles));
    CHECK(!TpFindBinding(penId,count(penId),testProfiles));
    for(unsigned flags=0;flags<8;++flags) {
        TP_FRAME f{}; f.count=1; f.fingers[0]={93,123,999,1,1};
        TpOrient(f,static_cast<UCHAR>(flags));
        const ULONG x=(flags&1)?999:123,y=(flags&1)?123:999;
        CHECK(f.fingers[0].x==((flags&2)?65535-x:x));
        CHECK(f.fingers[0].y==((flags&4)?65535-y:y));
        CHECK(f.fingers[0].id==93 && f.fingers[0].down && f.fingers[0].confident);
    }
    synthetic=true;
    descriptorMock=layout(); info.VendorID=0xffff; info.ProductID=0xc002;
    prepare(); CHECK(!node.layoutOk && node.error==STATUS_NOT_SUPPORTED); release();
    info.ProductID=0xc001;
    ++rule.layoutTag;
    prepare(); CHECK(!node.layoutOk && node.error==STATUS_NOT_SUPPORTED); release();
    rule.layoutTag=tag;
    prepare(); CHECK(node.layoutOk && node.vhfCreated && !node.pad.elan32 && node.transform==3);
    change(4,3);
    CHECK(command(IOCTL_TP_ENABLE_MOUSE)==0);
    // After swapping X/Y and inverting X, the upper sensor endpoint
    // maps to the lower left of the centered 275 x 183 mm rectangle.
    CHECK(node.pad.width10==2750 && node.pad.height10==1830);
    // The dry-run and filter wire tests
    // use an imaginary device, never a guess at a Lenovo descriptor.
    UCHAR contact[12]={77,1,10,0,3,12,255,200,0,0,0,0};
    auto deliver=[](UCHAR (&data)[12]) {
        Request r; r.data=data; r.bytes=sizeof(data);
        TpRead(&node,&r,sizeof(data));
        CHECK(r.result==pending && r.context==&node);
        Completion c{{0,sizeof(data)}}; r.done(&r,&node,&c,r.context);
        CHECK(r.result==0 && r.returned==sizeof(data));
    };
    deliver(contact);
    CHECK(node.enabled && node.frames==1 && last[28]==1);
    CHECK(last[2]==0 && last[3]==0 && last[4]+256*last[5]==54573);
    CHECK(last[26]==10 && last[27]==0 && contact[0]==77);
    for(unsigned i=1;i<12;++i) CHECK(contact[i]==0);
    UCHAR end[12]={77,0,11,0,0,0,0,0,0,0,0,0};
    deliver(end);
    CHECK(node.frames==2 && !node.pad.active && !node.fingers);
    CHECK(command(IOCTL_TP_DISABLE)==0);
    release();

    // Re-prepare a portrait-native sensor. It has the opposite short
    // axis and a non-16:10 ratio. Make sure geometry is refreshed.
    rule.width10=1830; rule.height10=2750;
    prepare(); CHECK(node.layoutOk && node.vhfCreated);
    change(4,3);
    CHECK(command(IOCTL_TP_ENABLE_MOUSE)==0);
    const ULONG commands[]={IOCTL_TP_ROTATE_0,IOCTL_TP_ROTATE_90,IOCTL_TP_ROTATE_180,IOCTL_TP_ROTATE_270};
    const int wantX[]={10962,65535,54573,0};
    const int wantY[]={65535,54573,0,10962};
    for(unsigned i=0;i<4;++i) {
        CHECK(command(commands[i])==0);
        UCHAR down[12]={77,1,UCHAR(12+2*i),0,3,12,255,200,0,0,0,0};
        deliver(down);
        CHECK(last[28]==1 && (last[1]&2));
        CHECK(last[2]+256*last[3]==wantX[i] && last[4]+256*last[5]==wantY[i]);
        UCHAR up[12]={77,0,UCHAR(13+2*i),0,0,0,0,0,0,0,0,0};
        deliver(up);
        CHECK(last[28]==1 && !(last[1]&2));
        CHECK(last[2]+256*last[3]==wantX[i] && last[4]+256*last[5]==wantY[i]);
    }
    CHECK(command(IOCTL_TP_DISABLE)==0);
    release();
    rule.width10=2750; rule.height10=1830;
    synthetic=false;
    info.VendorID=0x04f3; info.ProductID=0x9008;
    descriptorMock=elanLayout();
    std::puts("Portable routing passed. Synthetic second profile, sensor selection, pinning, eight transforms and VHF output.");
}

void probeChecks() {
    // All prepare errors return PnP success and leave incoming reads intact.
    auto reject=[](NTSTATUS reason) {
        prepare();
        CHECK(!(flags()&TP_READY) && node.error==reason);
        readPacket(false); CHECK(command(IOCTL_TP_ENABLE)==STATUS_DEVICE_NOT_READY);
        CHECK(command(IOCTL_TP_ENABLE_MOUSE)==STATUS_DEVICE_NOT_READY);
        release();
    };
    pen=true; reject(STATUS_NO_SUCH_DEVICE); pen=false;
    info.VendorID=0xffff; reject(STATUS_NOT_SUPPORTED); info.VendorID=0x04f3;
    shortTransfer=IOCTL_HID_GET_COLLECTION_INFORMATION; reject(STATUS_INFO_LENGTH_MISMATCH);
    shortTransfer=IOCTL_HID_GET_COLLECTION_DESCRIPTOR; reject(STATUS_INFO_LENGTH_MISMATCH);
    shortTransfer=0;
    descriptorMock.cap.FeatureReportByteLength=256; reject(STATUS_NOT_SUPPORTED);
    descriptorMock=elanLayout();
    createResult=ioFailure; reject(ioFailure); createResult=0;
    startResult=ioFailure; reject(ioFailure); startResult=0;
    prepare(); CHECK(!(flags()&TP_READY) && node.vhfCreated && node.layoutOk);
    touch(1,false); touch(0,false);
    CHECK(command(IOCTL_TP_ENABLE)==STATUS_DEVICE_NOT_READY);
    CHECK(command(IOCTL_TP_ENABLE_MOUSE)==STATUS_DEVICE_NOT_READY);
    change(4,3);
    CHECK((flags()&TP_READY) && node.pad.elan32);
}
// End-to-end geometry from the ELAN input through filter callbacks into
// actual VHF packet bytes. Include all four corners and the center. The
// native panel covers 0..288 mm by 54..234 mm of the virtual square.
// Coordinates here are indexed by driver command, before GUI conventions.
void squareChecks() {
    static_assert(TP_SQUARE_OK==0x200u);
    CHECK(flags()&TP_SQUARE_OK);
    CHECK(fake.ProductID==0x7056 && fake.VersionNumber==3);
    const ULONG commands[]={IOCTL_TP_ROTATE_0,IOCTL_TP_ROTATE_90,IOCTL_TP_ROTATE_180,IOCTL_TP_ROTATE_270};
    struct Point {unsigned x,y;};
    constexpr Point input[5]={{0,0},{3408,0},{0,2064},{3408,2064},{1704,1032}};
    constexpr Point expected[4][5]={
        {{0,12288},{65535,12288},{0,53247},{65535,53247},{32768,32768}},
        {{12288,65535},{12288,0},{53247,65535},{53247,0},{32768,32767}},
        {{65535,53247},{0,53247},{65535,12288},{0,12288},{32767,32767}},
        {{53247,0},{53247,65535},{12288,0},{12288,65535},{32767,32768}}
    };
    auto& p=node.ppd->elan;
    const auto saved=p;
    for(unsigned i=0;i<4;++i) {
        CHECK(command(commands[i])==0 && !node.enabled);
        CHECK(command(IOCTL_TP_ENABLE_MOUSE)==0);
        for(unsigned j=0;j<5;++j) {
            p.slot[j].x[0]=input[j].x;
            p.slot[j].y[0]=input[j].y;
        }
        touch(5,true);
        auto verify=[&](bool down) {
            CHECK(last[0]==1 && last[28]==5 && !last[29]);
            for(unsigned j=0;j<5;++j) {
                const auto* c=last+1+5*j;
                CHECK((c[0]>>2)==j && bool(c[0]&2)==down);
                CHECK((c[1]+(unsigned(c[2])<<8))==expected[i][j].x);
                CHECK((c[3]+(unsigned(c[4])<<8))==expected[i][j].y);
            }
        };
        verify(true);
        // Source slot order can change even when no finger has moved.
        // Match by contact ID and keep sending the same PTP slot sequence.
        const auto first=p.slot[0];
        p.slot[0]=p.slot[3]; p.slot[3]=first;
        touch(5,true);
        verify(true);
        // A pending change must not reproject lifts or retain stale fingers.
        CHECK(command(commands[(i+1)%4])==0);
        p.slot[0].x[0]=100; p.slot[0].y[0]=200;
        touch(0,true);
        verify(false);
        CHECK(!node.fingers && !node.pad.active && !node.escape);
        CHECK(command(IOCTL_TP_DISABLE)==0);
    }
    p=saved;
    CHECK(command(IOCTL_TP_ROTATE_0)==0);
    std::puts("Square geometry passed at all corners and center, including five simultaneous contacts and lifts.");
}
void rotationChecks() {
    CHECK(flags()&TP_ROTATION_OK);
    CHECK(command(IOCTL_TP_ROTATE_90,&other)==STATUS_ACCESS_DENIED);
    CHECK(command(IOCTL_TP_ROTATE_90,&owner,1,1)==STATUS_INVALID_DEVICE_REQUEST);
    CHECK(command(IOCTL_TP_ROTATE_90,&owner,1,0,23)==STATUS_BUFFER_TOO_SMALL);
    const ULONG commands[]={IOCTL_TP_ROTATE_0,IOCTL_TP_ROTATE_90,IOCTL_TP_ROTATE_180,IOCTL_TP_ROTATE_270};
    const ULONG wantX[]={16384,32768,49151,32767};
    const ULONG wantY[]={32768,49151,32767,16384};
    auto& sample=node.ppd->elan.slot[0];
    const auto saved=sample;
    sample.x[0]=852; sample.y[0]=1032;
    auto verify=[&](unsigned i) {
        CHECK(last[28]==1 && (last[1]&2));
        CHECK(last[2]+(last[3]<<8u)==static_cast<int>(wantX[i]));
        CHECK(last[4]+(last[5]<<8u)==static_cast<int>(wantY[i]));
    };
    for(unsigned i=0;i<4;++i){
        CHECK(command(commands[i])==0 && !node.enabled);
        touch(1,false); touch(0,false);
        CHECK(command(IOCTL_TP_ENABLE_MOUSE)==0);
        const auto lease=node.expiry;
        touch(1,true); verify(i);
        // Change twice while down. Only the latest request survives, with
        // no pause, extra frames or lease extension.
        advance(1);
        CHECK(command(commands[(i+2)%4])==0);
        CHECK(command(commands[(i+1)%4])==0 && node.expiry==lease && node.frames==1);
        touch(1,true); verify(i);
        touch(0,true);
        touch(1,true); verify((i+1)%4);
        touch(0,true);
        CHECK(command(IOCTL_TP_DISABLE)==0);
    }
    CHECK(command(IOCTL_TP_ROTATE_270)==0);
    TpClose(&owner); CHECK(openFile()==0);
    CHECK(node.rotation.requested==0 && !node.enabled);
    sample=saved;
    std::puts("Rotation passed. Four directions, deferred changes, same-gesture continuity, owner reset and access checks.");
}

void controllerChecks() {
    TpClose(&owner);
    touch(1,false); touch(0,false); // Unowned input cannot qualify a new session.
    CHECK(openFile()==0 && !(flags()&TP_SEEN) && state.reads==0);
    CHECK(command(IOCTL_TP_ENABLE)==STATUS_DEVICE_NOT_READY);
    CHECK(command(IOCTL_TP_STATUS,&other)==STATUS_ACCESS_DENIED);
    CHECK(command(IOCTL_TP_STATUS,&owner,1,1)==STATUS_INVALID_DEVICE_REQUEST);
    CHECK(command(IOCTL_TP_STATUS,&owner,1,0,23)==STATUS_BUFFER_TOO_SMALL);
    CHECK(command(0xffffffffu)==STATUS_INVALID_DEVICE_REQUEST);
    arm(); CHECK(state.reads==2);
    readPacket(false,7); // Never neutralize an unrelated report ID.
    touch(1,true); CHECK((flags()&TP_CONTACTS) && state.reads==4 && state.frames==1);
    CHECK(last[28]==1 && (last[1]&2));
    touch(0,true); CHECK(!(flags()&TP_CONTACTS) && state.frames==2 && !(last[1]&2));
    CHECK(command(IOCTL_TP_DISABLE)==0 && !(state.flags&(TP_ENABLED|TP_SEEN)));
    CHECK(command(IOCTL_TP_ENABLE)==STATUS_DEVICE_NOT_READY);
    arm(); touch(1,true);
    CHECK(command(IOCTL_TP_PING,&owner,2)==STATUS_ACCESS_DENIED);
    CHECK(!node.enabled && node.drain && !node.seen);
    touch(0,true);
}
void mouseChecks() {
    // Explicit mouse activation works on a newly attached controller with
    // no direct tap. Unqualified legacy activation still fails.
    TpClose(&owner);
    CHECK(openFile()==0 && (flags()&TP_READY) && !state.reads && !(state.flags&TP_SEEN));
    CHECK(command(IOCTL_TP_ENABLE)==STATUS_DEVICE_NOT_READY);
    CHECK(command(IOCTL_TP_ENABLE_MOUSE,&other)==STATUS_ACCESS_DENIED);
    CHECK(command(IOCTL_TP_ENABLE_MOUSE,&owner,2)==STATUS_ACCESS_DENIED);
    CHECK(command(IOCTL_TP_ENABLE_MOUSE,&owner,1,1)==STATUS_INVALID_DEVICE_REQUEST);
    CHECK(command(IOCTL_TP_ENABLE_MOUSE,&owner,1,0,23)==STATUS_BUFFER_TOO_SMALL);
    CHECK(command(TP_CTL(0x809))==STATUS_INVALID_DEVICE_REQUEST);
    node.watch=nullptr;
    CHECK(command(IOCTL_TP_ENABLE_MOUSE)==STATUS_DEVICE_NOT_READY);
    node.watch=&timer;
    CHECK(!node.enabled && !node.seen);
    CHECK(command(IOCTL_TP_ENABLE_MOUSE)==0 && (state.flags&TP_ENABLED));
    CHECK(!state.reads && !state.frames && !(state.flags&(TP_CONTACTS|TP_SEEN)));
    CHECK(timer.due==node.expiry && node.expiry==now+TP_LEASE_MS*ticksPerMs);
    touch(1,true); touch(0,true);
    CHECK((flags()&TP_ENABLED) && !(state.flags&TP_SEEN) && state.frames==2);
    CHECK(command(IOCTL_TP_DISABLE)==0 && !(state.flags&(TP_ENABLED|TP_SEEN)));

    // Re-enable without ever exposing a direct tap. Neither a forgotten
    // heartbeat nor a five-finger escape may leave the surface enabled.
    CHECK(command(IOCTL_TP_ENABLE_MOUSE)==0 && !state.frames);
    advance(TP_LEASE_MS);
    CHECK(!node.enabled && node.error==STATUS_IO_TIMEOUT);
    CHECK(command(IOCTL_TP_ENABLE_MOUSE)==0);
    touch(5,true); advance(escapeMs);
    CHECK(!node.enabled && node.error==STATUS_CANCELLED && node.drain);
    CHECK(command(IOCTL_TP_ENABLE_MOUSE)==STATUS_DEVICE_BUSY);
    touch(0,true);
    CHECK(command(IOCTL_TP_ENABLE)==STATUS_DEVICE_NOT_READY);

    touch(1,false);
    CHECK(command(IOCTL_TP_ENABLE_MOUSE)==STATUS_DEVICE_BUSY);
    touch(0,false);
    touch(6,false); CHECK(node.partial && !node.enabled);
    CHECK(command(IOCTL_TP_ENABLE_MOUSE)==STATUS_DEVICE_BUSY);
    auto& p=node.ppd->elan;
    p.count=0; p.slot[0].id=20; readPacket(false);
    CHECK(!node.partial && node.fingers==6);
    touch(0,false);
    CHECK(command(IOCTL_TP_ENABLE_MOUSE)==0 && (state.flags&TP_ENABLED));
    TpClose(&owner);
    CHECK(!node.enabled && !node.owner && openFile()==0 && !(flags()&TP_SEEN));
}
void timerChecks() {
    arm();
    advance(TP_LEASE_MS-1); CHECK(command(IOCTL_TP_PING)==0);
    advance(TP_LEASE_MS-1); CHECK(flags()&TP_ENABLED);
    advance(1); CHECK(!node.enabled && node.error==STATUS_IO_TIMEOUT && !node.drain);
    CHECK(command(IOCTL_TP_PING)==0 && !(state.flags&(TP_ENABLED|TP_SEEN)));
    // A delayed timer does not allow a late heartbeat to revive the lease.
    arm(); touch(1,true); now=node.expiry;
    CHECK(command(IOCTL_TP_PING)==0 && !(state.flags&TP_ENABLED));
    CHECK(node.drain && !node.pad.active && !(last[1]&2));
    touch(1,true); touch(0,true);
    CHECK(!node.drain && !node.seen);
    arm(); touch(5,true);
    advance(escapeMs-1); CHECK(node.enabled);
    advance(1); CHECK(!node.enabled && node.error==STATUS_CANCELLED && node.drain);
    CHECK(last[28]==5);
    for(unsigned i=0;i<5;++i) CHECK(!(last[1+5*i]&2));
    touch(0,true); CHECK(command(IOCTL_TP_ENABLE)==STATUS_DEVICE_NOT_READY);
    arm(); touch(5,true); advance(600); touch(4,true); advance(600);
    CHECK(node.enabled && !node.escape);
    change(5,2); advance(heldCheckMs);
    CHECK(!node.enabled && node.drain && node.error==STATUS_DEVICE_NOT_READY);
    change(5,3); touch(0,true);
    // A feature change during VHF report construction must disarm safely.
    arm(); touch(1,true);
    interleave=[](){change(4,0); change(4,3);};
    touch(1,true); CHECK(!node.enabled && !node.pad.active && node.drain);
    touch(0,true);
    arm(); touch(1,true);
    CHECK(command(IOCTL_TP_DISABLE)==0 && node.drain);
    ULONGLONG deadline=node.drain;
    advance(100); TpClose(&owner); CHECK(node.drain==deadline);
    advance(maxDrainMs-101); touch(1,true);
    advance(1); CHECK(!node.drain && !node.fingers && !node.owner);
    touch(1,false); touch(0,false); CHECK(openFile()==0);
}
void hybridChecks() {
    arm(); touch(6,true);
    CHECK(node.partial && node.hidden && !node.frames);
    auto& p=node.ppd->elan;
    p.count=0; p.slot[0].id=16; readPacket(true);
    CHECK(!node.partial && node.fingers==6 && last[28]==5 && node.frames==1);
    touch(0,true);
    touch(6,true); TpClose(&owner);
    CHECK(node.partial && node.drain && !node.owner);
    p.count=0; p.slot[0].id=17; readPacket(true);
    CHECK(!node.partial && node.drain); touch(0,true);
    CHECK(!node.drain && openFile()==0 && !(flags()&TP_SEEN));
    arm(); touch(6,true);
    p.count=0; readPacket(true); // Duplicate ID on a known hidden continuation.
    CHECK(!node.enabled && node.error==STATUS_DATA_ERROR && !node.partial);
    arm(); touch(6,true);
    p.count=0; p.scan+=65536; readPacket(false); // Different scan. Do not mask.
    CHECK(!node.enabled && node.error==STATUS_DATA_ERROR);
    // A hidden continuation arriving after the bounded drain is not a
    // fresh direct-touch qualification for the next enable request.
    arm(); touch(6,true);
    CHECK(command(IOCTL_TP_DISABLE)==0 && node.drain);
    advance(maxDrainMs);
    p.count=0; p.slot[0].id=18; readPacket(true);
    CHECK(!(flags()&TP_SEEN));
    touch(0,false);
    CHECK(command(IOCTL_TP_ENABLE)==STATUS_DEVICE_NOT_READY);
}
void failureChecks() {
    arm(); readPacket(false,1,STATUS_INVALID_DEVICE_REQUEST);
    CHECK(!node.enabled && !node.seen && node.error==STATUS_INVALID_DEVICE_REQUEST);
    arm(); readPacket(false,1,0,STATUS_CANCELLED,0,0);
    CHECK(!node.enabled && node.error==STATUS_CANCELLED);
    arm(); readPacket(false,1,0,0,ioFailure); CHECK(!node.enabled && node.error==ioFailure);
    arm(); readPacket(false,1,0,0,0,60); CHECK(!node.enabled && node.error==STATUS_DATA_ERROR);
    arm(); node.ppd->failReading=true; readPacket(false); node.ppd->failReading=false;
    CHECK(!node.enabled && node.error==STATUS_DATA_ERROR);
    arm(); submitResult=ioFailure; touch(1,false);
    CHECK(!node.enabled && node.error==ioFailure && node.frames==0);
    submitResult=0; touch(0,false);
    arm(); touch(1,true); submitResult=ioFailure;
    CHECK(command(IOCTL_TP_DISABLE)==0 && node.pad.failed && !(state.flags&(TP_READY|TP_OUTPUT_OK)));
    CHECK(state.error==static_cast<ULONG>(STATUS_DEVICE_NOT_READY));
    submitResult=0; touch(0,true); release();
    prepare(); change(4,3); CHECK(flags()&TP_READY);
}
void powerChecks() {
    arm(); touch(1,true); CHECK(TpExit(&node,0)==0);
    CHECK(!node.enabled && !node.powered && !node.pad.active && !timer.due && !node.seen);
    CHECK(command(IOCTL_TP_ENABLE_MOUSE)==STATUS_DEVICE_NOT_READY);
    touch(1,false); CHECK(TpEnter(&node,0)==0 && !(flags()&TP_SEEN));
    CHECK(command(IOCTL_TP_ENABLE)==STATUS_DEVICE_NOT_READY);
    arm(); touch(1,true); release();
    readPacket(false); CHECK(!(flags()&TP_READY));
    CHECK(command(IOCTL_TP_ENABLE)==STATUS_DEVICE_NOT_READY);
    TpCleanup(&node); CHECK(!current && removed==1);
    CHECK(command(IOCTL_TP_STATUS)==STATUS_DEVICE_NOT_CONNECTED);
    TpClose(&owner); CHECK(!locked && !allocations);
}
int main() {
    static_assert(TP_ABI_VERSION==3 && sizeof(TP_STATUS)==24);
    node.control=&endpoint; node.watch=&timer; current=&node;
    UNICODE_STRING suffix{sizeof(WCHAR),L"x"};
    CHECK(openFile(&suffix)==STATUS_ACCESS_DENIED && openFile(&owner,2)==STATUS_ACCESS_DENIED);
    CHECK(openFile()==0 && openFile(&other)==STATUS_DEVICE_BUSY);
    scaleChecks();
    protocolChecks();
    probeChecks();
    squareChecks();
    rotationChecks();
    controllerChecks();
    mouseChecks();
    timerChecks();
    hybridChecks();
    failureChecks();
    powerChecks();
    std::puts("Filter host tests passed. Covered metadata, access, direct and mouse activation, routing, leases, escape, hybrid packets, failures and power transitions.");
}
#endif
