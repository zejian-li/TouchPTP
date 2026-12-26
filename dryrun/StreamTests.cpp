// Win32 and HidP test doubles exercise both live routes on a development
// machine. Packet offsets here are mock-only. No contact data comes from a user.
// Include the existing mock HID types, decoder and five-slot digitizer fixture.
#include <cwchar>
#include <cassert>
#include <cstddef>
#define main existing_parser_tests_main
#include "../hid/TouchParserTests.cpp"
#undef main
using HANDLE=void*;
using HWND=void*;
using HRAWINPUT=void*;
using UINT=unsigned;
using BYTE=unsigned char;
using DWORD=std::uint32_t;
using LONGLONG=long long;
using ULONGLONG=std::uint64_t;
struct HIDD_ATTRIBUTES{ULONG Size;USHORT VendorID,ProductID,VersionNumber;};
static bool HidD_GetAttributes(HANDLE,HIDD_ATTRIBUTES* a){
    CHECK(a->Size==sizeof(*a));
    a->VendorID=0x1234; a->ProductID=0x5678; return true;
}
constexpr UINT RIM_TYPEHID=2,RIM_INPUT=0,RIDEV_REMOVE=1,RID_HEADER=0x10000005u,
               RID_INPUT=0x10000003u,RIDI_DEVICENAME=0x20000007u,ERROR_NOT_FOUND=1168,
               FILE_SHARE_READ=1,FILE_SHARE_WRITE=2,OPEN_EXISTING=3,FILE_ATTRIBUTE_NORMAL=128;
constexpr int FALSE=0;
#define INVALID_HANDLE_VALUE ((void*)-1)
#define SecureZeroMemory(p,n) memset(p,0,n)
#define GET_RAWINPUT_CODE_WPARAM(v) ((v)&255)
#ifndef _WIN32
#define _wcsicmp wcscasecmp
#endif
struct RAWINPUTDEVICE{USHORT page,usage; DWORD flags; HWND hwnd;};
struct RAWINPUTHEADER{DWORD dwType, dwSize; HANDLE hDevice; std::uintptr_t wParam;};
struct RAWHID{DWORD dwSizeHid,dwCount; BYTE bRawData[65536];};
struct RAWINPUT{RAWINPUTHEADER header; RAWHID data;};
struct LARGE_INTEGER{LONGLONG QuadPart;};
FakeDevice fake=elanLayout();
unsigned opened=0,freed=0,received=0;
const wchar_t* actual=L"panel";
HANDLE initial=reinterpret_cast<HANDLE>(1);
HANDLE other=reinterpret_cast<HANDLE>(2);
static bool QueryPerformanceFrequency(LARGE_INTEGER* hz) {hz->QuadPart=1000000;return true;}
LONGLONG ticks=5000;
static bool QueryPerformanceCounter(LARGE_INTEGER* t) {t->QuadPart=ticks;return true;}
static HANDLE CreateFileW(const wchar_t* name,unsigned access,unsigned,void*,unsigned op,unsigned,void*) {
    CHECK(access==0 && op==OPEN_EXISTING && !_wcsicmp(name,L"panel"));
    ++opened;return initial;
}
static bool HidD_GetPreparsedData(HANDLE, PHIDP_PREPARSED_DATA* p) {*p=&fake;return true;}
static bool HidD_FreePreparsedData(PHIDP_PREPARSED_DATA p) {CHECK(p==&fake);++freed;return true;}
static bool CloseHandle(HANDLE) {return true;}
static DWORD GetLastError(){return 5;}
static int registration=0;
static bool RegisterRawInputDevices(RAWINPUTDEVICE* r, UINT n,UINT size){
    CHECK(r->page==13 && r->usage==4 && n==1 && size==sizeof(*r));
    if(r->flags==RIDEV_REMOVE && !r->hwnd) --registration;
    else if(!r->flags && r->hwnd) ++registration;
    else CHECK(false);
    return true;
}
static UINT GetRawInputDeviceInfoW(HANDLE,UINT option, wchar_t* dest,UINT* chars){
    CHECK(option==RIDI_DEVICENAME && *chars>16);
    if(!actual) return 0xffffffffu;
    wcscpy(dest,actual);
    return wcslen(dest)+1;
}
static UINT GetRawInputData(HRAWINPUT ptr,UINT mode,void* out,UINT* bytes,UINT hdr){
    const RAWINPUT* packet=static_cast<RAWINPUT*>(ptr);
    CHECK(hdr==sizeof(RAWINPUTHEADER));
    UINT n=mode==RID_HEADER ? hdr : packet->header.dwSize;
    if(n>*bytes || n>sizeof(*packet)) return 0xffffffffu;
    memcpy(out,ptr,n);
    return n;
}
#include "RawStream.h"
using LONG=std::int32_t;
using UINT32=std::uint32_t;
struct POINT{LONG x,y;};
struct RECT{LONG left,top,right,bottom;};
struct POINTER_DEVICE_PROPERTY{USHORT usagePageId,usageId;};
struct POINTER_INFO{unsigned pointerType,frameId;HANDLE sourceDevice; HWND hwndTarget; unsigned pointerFlags;POINT ptPixelLocationRaw; unsigned pointerId,historyCount;};
struct POINTER_TOUCH_INFO{POINTER_INFO pointerInfo;};
struct MONITORINFO{DWORD cbSize; RECT rcMonitor;};
static constexpr int MONITOR_DEFAULTTONEAREST=1,PT_TOUCH=2,POINTER_FLAG_INCONTACT=4,POINTER_FLAG_CONFIDENCE=8,POINTER_FLAG_CANCELED=16;
static unsigned serial=40,flags=12;
static ULONGLONG GetTickCount64(){return 0;}
static int MulDiv(int a,int b,int c){return (static_cast<long long>(a)*b+c/2)/c;}
static bool GetPointerDeviceProperties(HANDLE,UINT32* count,POINTER_DEVICE_PROPERTY* p){*count=1; p[0]={13,86}; return true;}
static bool GetRawPointerDeviceData(UINT32,UINT32,UINT32,POINTER_DEVICE_PROPERTY*,LONG* value){*value=serial*100;return true;}
static bool GetPointerFrameTouchInfo(UINT32,UINT32* count,POINTER_TOUCH_INFO* p){
    *count=2; p[0].pointerInfo={PT_TOUCH,serial,initial,initial,flags,{1,1},43,2};
    p[1].pointerInfo={PT_TOUCH,serial,initial,initial,flags,{2034,1603},18,2};
    return true;
}
static bool GetPointerDeviceRects(HANDLE,RECT*,RECT* p){*p={0,0,2560,1600};return true;}
static HANDLE MonitorFromWindow(HWND,int){return initial;}
static bool GetMonitorInfoW(HANDLE,MONITORINFO*){return false;}
#include "TouchTrack.h"
live::CheckReport dryRun{};
static void testPointer(){
    live::TouchTrack track;
    actual=nullptr;
    track.read(initial,43,L"panel");
    CHECK(!track.seen && track.unresolved==1 && !track.result.encoded);
    actual=L"foreign";
    track.read(initial,43,L"panel");
    CHECK(!track.seen && track.different==1);
    actual=L"panel";
    for(unsigned i=0;i<32;++i) {
        track.read(initial,43,L"panel");
        track.read(initial,18,L"panel");
        ++serial; ticks+=10000;
    }
    CHECK(track.result.encoded==32 && track.peak==2 && track.held==2);
    CHECK(track.propReads==32 && track.bestSpan==3100000 && track.bestDelta==3100);
    wchar_t reply[200]{};
    track.describeClock(reply,200);
    CHECK(wcsstr(reply,L"100.0000 us"));
    flags=8; track.read(initial,18,L"panel");
    CHECK(track.result.active==0 && track.result.lifts==2 && track.up==1);
    flags=12; ++serial; track.read(initial,18,L"panel");
    flags=16; ++serial; track.read(initial,18,L"panel");
    CHECK(track.result.interrupted==1 && track.cancelled==1);
    track.clearPrivate();
    CHECK(track.source==nullptr && !track.held && !track.seen && !track.result.mask);
}
unsigned expectCount=5;
static void check(const TP_FRAME* f) {
    CHECK(f && f->count==expectCount);
    if(f->count) CHECK(f->fingers[0].x==65535 && f->fingers[0].y==65535);
    dryRun.frame(f,live::time100ns());
    ++received;
}
int main(){
    // Exercise the non-reference two-slot, single XY layout with confidence.
    {
        live::RawStream generic;
        fake=layout();
        generic.begin(initial,L"panel");
        CHECK(generic.started && generic.slots==2 && generic.reportId==77 && generic.declaredClock);
        generic.onFrame=[](const TP_FRAME* f){dryRun.frame(f,live::time100ns());};
        constexpr UINT off=offsetof(RAWINPUT,data)+offsetof(RAWHID,bRawData);
        RAWINPUT msg{{RIM_TYPEHID,off+24,initial,0},{12,2,
            {77,3,7,0,3,0,10,20,3,1,100,150, 77,0,7,0,1,2,90,90,0,0,0,0}}};
        generic.input(&msg);
        CHECK(generic.assessed && generic.fit==TP_FIT::Candidate && generic.layoutTag);
        CHECK(!generic.verifiedFive(false,3,0,0));
        CHECK(generic.partials==1 && generic.frames==1 && generic.peak==3 && generic.lowConfidence==1);
        CHECK(dryRun.encoded==1 && dryRun.active==3 && !dryRun.invalid);
        msg.data.bRawData[1]=0;
        msg.data.dwCount=1;
        msg.header.dwSize=off+12;
        generic.input(&msg);
        CHECK(generic.settled==1 && dryRun.lifts==3 && !dryRun.active);
        generic.end();
        CHECK(registration==0 && opened==freed);
        fake=elanLayout();
        opened=freed=0;
        dryRun={};
    }
    testPointer();
    live::RawStream stream;
    stream.begin(initial,L"panel");
    CHECK(stream.registered && stream.started && registration==1);
    stream.onFrame=check;
    constexpr UINT offset=offsetof(RAWINPUT,data)+offsetof(RAWHID,bRawData);
    RAWINPUT p{{RIM_TYPEHID,offset+61,initial,0},{61,1,{1}}};
    for(int i=0;i<31;++i) {
        stream.input(&p);
        fake.elan.scan+=100;
        ticks+=10000;
    }
    CHECK(stream.frames==31 && stream.downFrames==31 && stream.peak==5 && received==31);
    CHECK(stream.bestDuration==300000 && stream.bestDelta==3000);
    for(auto& slot:fake.elan.slot) slot.tip=false;
    stream.input(&p);
    CHECK(stream.liftFrames==1 && stream.settled==1 && received==32);
    CHECK(dryRun.encoded==32 && dryRun.lifts==5 && dryRun.peak==5 && dryRun.invalid==0);
    CHECK(stream.verifiedFive(false,dryRun.peak,dryRun.active,dryRun.invalid));
    CHECK(!stream.verifiedFive(true,5,0,0) && !stream.verifiedFive(false,5,1,0));
    CHECK(!stream.verifiedFive(false,5,0,1));
    wchar_t tag[240]{};
    stream.describeLayout(tag,240);
    CHECK(wcsstr(tag,L"VID 1234, PID 5678") && wcsstr(tag,L"Layout tag v1") && wcsstr(tag,L"candidate"));
    fake=elanLayout(); fake.elan.count=6;
    stream.input(&p);
    CHECK(stream.partials==1 && received==32);
    fake.elan.slot[0].id=12; fake.elan.count=0; expectCount=6;
    stream.input(&p);
    CHECK(stream.peak==6 && received==33);
    fake=elanLayout(); expectCount=5;
    p.data.dwCount=0xffffffffu; stream.input(&p);
    p.data.dwCount=1; p.data.dwSizeHid=0; stream.input(&p);
    CHECK(stream.invalid==2 && received==33);
    p.data.dwSizeHid=61;
    actual=L"alien"; stream.input(&p);
    actual=nullptr; stream.input(&p); actual=L"PANEL";
    CHECK(received==33 && stream.ignored==1 && stream.unknown==1);
    p.header.wParam=1; stream.input(&p); p.header.wParam=0;
    CHECK(received==33);
    p.header.hDevice=other; stream.input(&p);
    CHECK(opened==1 && freed==0 && received==33 && stream.unknown==2);
    p.header.hDevice=initial;
    stream.input(&p);
    CHECK(received==34);
    p.header.dwSize=offset+61*64;
    p.data.dwCount=64;
    for(unsigned i=0;i<64;i++) p.data.bRawData[61*i]=1;
    stream.input(&p);
    CHECK(received==98);
    p.header.dwSize=offset-1; stream.input(&p);
    p.header.dwSize=0x7fffffffu; stream.input(&p);
    CHECK(received==98 && stream.readErrors==2);
    stream.end();
    CHECK(stream.started && !stream.registered && registration==0 && freed==1 && !stream.onFrame);
    CHECK(!stream.verifiedFive(false,5,0,0));
    wchar_t result[640]{};
    stream.describe(result,640);
    CHECK(wcsstr(result,L"100.0000 us")!=nullptr);
    std::puts("StreamTests passed (simulated Windows input)");
    stream.begin(initial,L"");
    CHECK(!stream.started && !stream.frames && !stream.bestDuration);
    stream.begin(initial,L"panel");
    CHECK(stream.registered && registration==1 && opened==2);
    stream.end();
    CHECK(registration==0 && opened==freed);
}
