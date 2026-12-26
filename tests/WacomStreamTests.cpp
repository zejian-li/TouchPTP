// Simulated foreground WM_INPUT on top of the semantic Wacom HidP fixture.
// The totals exercise a possible explanation of the original report. They
// come from a constructed sequence, never a capture from the tablet.
#include <cstddef>
#include <cwchar>
#define main existing_wacom_tests_main
#include "WacomTests.cpp"
#undef main

using HANDLE=void*;
using HWND=void*;
using HRAWINPUT=void*;
using UINT=unsigned;
using BYTE=unsigned char;
using DWORD=std::uint32_t;
using LONGLONG=long long;
struct HIDD_ATTRIBUTES { ULONG Size; USHORT VendorID,ProductID,VersionNumber; };
struct RAWINPUTDEVICE { USHORT page,usage; DWORD flags; HWND hwnd; };
struct RAWINPUTHEADER { DWORD dwType,dwSize; HANDLE hDevice; std::uintptr_t wParam; };
struct RAWHID { DWORD dwSizeHid,dwCount; BYTE bRawData[40]; };
struct RAWINPUT { RAWINPUTHEADER header; RAWHID data; };
struct LARGE_INTEGER { LONGLONG QuadPart; };
constexpr UINT RIM_TYPEHID=2,RIM_INPUT=0,RIDEV_REMOVE=1,RID_HEADER=0x10000005u,
               RID_INPUT=0x10000003u,RIDI_DEVICENAME=0x20000007u,ERROR_NOT_FOUND=1168,
               FILE_SHARE_READ=1,FILE_SHARE_WRITE=2,OPEN_EXISTING=3,FILE_ATTRIBUTE_NORMAL=128;
constexpr int FALSE=0;
#define INVALID_HANDLE_VALUE ((void*)-1)
static void SecureZeroMemory(void* p,std::size_t n) {std::memset(p,0,n);}
#define GET_RAWINPUT_CODE_WPARAM(v) ((v)&255)
#ifndef _WIN32
#define _wcsicmp wcscasecmp
#endif

static Device fake=layout();
static HANDLE initial=&fake;
static LONGLONG ticks=1000000;
static unsigned registrations=0,borrowed=0;
static bool HidD_GetAttributes(HANDLE h,HIDD_ATTRIBUTES* a) {
    CHECK(h==initial && a->Size==sizeof(*a));
    a->VendorID=vid; a->ProductID=pid; a->VersionNumber=2;
    return true;
}
static HANDLE CreateFileW(const wchar_t* name,unsigned access,unsigned,void*,unsigned op,unsigned,void*) {
    CHECK(!wcscmp(name,L"panel") && !access && op==OPEN_EXISTING);
    return initial;
}
static bool CloseHandle(HANDLE h) {return h==initial;}
static bool HidD_GetPreparsedData(HANDLE h,PHIDP_PREPARSED_DATA* p) {
    CHECK(h==initial && !borrowed);
    *p=&fake;
    ++borrowed;
    return true;
}
static bool HidD_FreePreparsedData(PHIDP_PREPARSED_DATA p) {
    CHECK(p==&fake && borrowed==1);
    --borrowed;
    return true;
}
static DWORD GetLastError() {return 5;}
static bool QueryPerformanceFrequency(LARGE_INTEGER* hz) {hz->QuadPart=1000000;return true;}
static bool QueryPerformanceCounter(LARGE_INTEGER* t) {t->QuadPart=ticks;return true;}
static bool RegisterRawInputDevices(RAWINPUTDEVICE* r,UINT n,UINT size) {
    CHECK(r->page==13 && r->usage==4 && n==1 && size==sizeof(*r));
    if(r->flags==RIDEV_REMOVE && !r->hwnd && registrations==1) --registrations;
    else if(!r->flags && r->hwnd==initial && !registrations) ++registrations;
    else CHECK(false);
    return true;
}
static UINT GetRawInputDeviceInfoW(HANDLE h,UINT mode,wchar_t* dest,UINT* chars) {
    CHECK(h==initial && mode==RIDI_DEVICENAME && *chars>=6);
    std::memcpy(dest,L"panel",sizeof(L"panel"));
    return 6;
}
static UINT GetRawInputData(HRAWINPUT h,UINT mode,void* out,UINT* bytes,UINT hdr) {
    const auto* msg=static_cast<RAWINPUT*>(h);
    CHECK(hdr==sizeof(RAWINPUTHEADER) && (mode==RID_HEADER || mode==RID_INPUT));
    const UINT n=mode==RID_HEADER ? hdr : msg->header.dwSize;
    CHECK(n<=*bytes && n<=sizeof(*msg));
    std::memcpy(out,msg,n);
    return n;
}
#include "../dryrun/RawStream.h"

static live::CheckReport reports;
static void start(live::RawStream& s,bool enable) {
    fake=layout();
    reports={};
    s.begin(initial,L"panel",enable);
    CHECK(s.started && s.registered && s.assessed && s.layoutTag==tag);
    CHECK(s.trial.enabled==enable && !s.trial.heldAndReleased && !s.trial.holdMs && !s.frames);
    s.onFrame=[](const TP_FRAME* f){ reports.frame(f,static_cast<ULONGLONG>(ticks)*10); };
}
static void emit(live::RawStream& s,unsigned n) {
    constexpr UINT off=offsetof(RAWINPUT,data)+offsetof(RAWHID,bRawData);
    RAWINPUT packet{{RIM_TYPEHID,off+40,initial,0},{40,1,{0x0c}}};
    for(unsigned i=0;i<n;++i) {
        ticks+=10000; // 10 ms
        fake.scan=(fake.scan+100)&0xffff;
        s.input(&packet);
    }
}
static void release(live::RawStream& s) {
    for(auto& c:fake.slot) c.tip=false;
    emit(s,1);
}
static void sequence(live::RawStream& s,bool enable) {
    start(s,enable);
    fake.count=1;
    emit(s,165);
    release(s);
    emit(s,1); // redundant tip-up, no additional PTP lift
    fake=layout();
    fake.count=2;
    fake.slot[1].id=257;
    emit(s,149);
    release(s);
    fake=layout();
    emit(s,81);
    std::swap(fake.slot[1],fake.slot[3]); // preserve the same five IDs
    emit(s,81);
    CHECK(!s.trial.heldAndReleased && !s.verifiedFive(false,5,0,0));
    release(s);
    s.end();
    CHECK(!registrations && !borrowed && !reports.invalid && !reports.active);
    if(!enable) {
        CHECK(s.frames==167 && s.invalid==313 && s.peak==1 && s.settled==1);
        CHECK(s.downFrames==165 && s.liftFrames==2 && !s.verifiedFive(false,5,0,0));
        CHECK(reports.encoded==166 && reports.lifts==1 && reports.peak==1);
    } else {
        CHECK(s.frames==480 && !s.invalid && s.peak==5 && s.settled==3);
        CHECK(s.trial.packets==480 && s.trial.strictComplete==167 && !s.trial.strictPartial);
        CHECK(s.trial.strictInvalid==313 && s.trial.recovered==313 && s.trial.wideFrames==313);
        CHECK(s.trial.fiveFrames==162 && !s.trial.changes && s.trial.postFiveUp==1);
        CHECK(s.trial.wideSamples==150+3*163 && !s.trial.sharedInvalid);
        CHECK(s.trial.holdMs>=1600 && s.trial.holdMs<=1620 && s.trial.heldAndReleased);
        CHECK(s.trial.ids2to15==163 && s.trial.ids16to255==0 && s.trial.idsAbove255==476);
        wchar_t text[1200]{};
        s.trial.describe(text,1200);
        CHECK(wcsstr(text,L"Strict 0..1 complete 167, partial 0, invalid 313"));
        CHECK(wcsstr(text,L"Strict invalid to trial complete 313, both invalid 0"));
        CHECK(wcsstr(text,L"1200 ms hold then all-up yes."));
        s.describeLayout(text,240);
        CHECK(wcsstr(text,L"Declared ID range 0..1") && wcsstr(text,L"E48EB45D78B2848D"));
        CHECK(reports.encoded==479 && reports.lifts==8 && reports.peak==5);
        CHECK(s.verifiedFive(false,reports.peak,reports.active,reports.invalid));
        CHECK(!s.verifiedFive(true,5,0,0) && !s.verifiedFive(false,5,1,0) &&
              !s.verifiedFive(false,5,0,1));
    }
}

static void failures(live::RawStream& s) {
    start(s,true);
    fake.failId=true;
    emit(s,1);
    CHECK(s.trial.idRead==1 && s.trial.firstIdError==0xffffffffu);
    fake=layout();
    fake.slot[1].id=65536;
    emit(s,1);
    CHECK(s.trial.idWidth==1);
    fake=layout();
    fake.slot[4].id=257;
    emit(s,1);
    CHECK(s.trial.duplicate==1);
    fake=layout();
    fake.slot[3].x=10977;
    emit(s,1);
    fake=layout();
    fake.slot[0].y=7317;
    emit(s,1);
    CHECK(s.trial.axis==2);
    fake=layout();
    fake.count=17;
    emit(s,1);
    CHECK(s.trial.sequence==1);
    CHECK(s.trial.sharedInvalid==6 && s.trial.strictInvalid==6 && s.invalid==6);
    // The strict parser rejects this first packet and treats a zero count
    // continuation as a new empty frame. The trial must still validate its
    // saved IDs and scan before joining a multi-packet frame.
    fake=layout();
    fake.count=6;
    emit(s,1);
    fake.count=0;
    fake.scan=(fake.scan-100)&0xffff;
    emit(s,1);
    CHECK(s.trial.duplicate==2);
    fake=layout();
    fake.count=6;
    emit(s,1);
    fake.count=0;
    fake.slot[0].id=8;
    emit(s,1); // different scan
    CHECK(s.trial.sequence==2);
    CHECK(s.invalid==8 && s.partials==2 && !s.frames && !s.trial.recovered && !s.trial.other);
    CHECK(!reports.encoded && !s.verifiedFive(false,5,0,0));
    s.end();
}

int main() {
    live::RawStream s;
    sequence(s,false);
    wchar_t blank[12]=L"reset";
    s.trial.describe(blank,12);
    CHECK(!blank[0]);
    sequence(s,true);
    start(s,true);
    emit(s,1);
    ticks+=1190000; // a quiet hold followed by the first lift, exactly 1200 ms
    release(s);
    CHECK(s.trial.holdMs==1200 && s.trial.heldAndReleased && s.verifiedFive(false,5,0,0));

    start(s,true);
    emit(s,119); // release before 1.2 seconds
    release(s);
    CHECK(s.settled==1 && s.peak==5 && !s.trial.heldAndReleased && s.trial.holdMs<1200);
    CHECK(!s.verifiedFive(false,5,0,0));

    start(s,true);
    emit(s,80);
    fake.slot[3].id=500; // same number down, different identity
    emit(s,80);
    release(s);
    CHECK(!s.invalid && s.settled==1 && !s.trial.heldAndReleased && s.trial.holdMs<1200);
    CHECK(s.trial.changes==1);
    CHECK(!s.verifiedFive(false,5,0,0));

    start(s,true);
    emit(s,130);
    fake.slot[0].tip=false;
    emit(s,1);
    CHECK(!s.trial.heldAndReleased && !s.verifiedFive(false,5,0,0));
    release(s);
    CHECK(s.trial.heldAndReleased && s.verifiedFive(false,5,0,0));
    fake=layout();
    fake.slot[4].id=257; // duplicate remains invalid in both branches
    emit(s,1);
    CHECK(s.invalid==1 && s.trial.strictInvalid==s.trial.recovered+1);
    CHECK(!s.verifiedFive(false,5,0,0));
    s.end();
    failures(s);
    CHECK(!registrations && !borrowed);
    std::puts("WacomStreamTests passed for synthetic 480-frame comparison, hold and release.");
}
