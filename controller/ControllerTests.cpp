// Simulate only the controller/driver boundary. Run with a C++17 host compiler.
#include <cassert>
#include <cstdint>
#include <initializer_list>
#include <cstdio>
#include <cwchar>
#include "SwitchState.h"
using ULONG=uint32_t;
using DWORD=uint32_t;
using ULONGLONG=uint64_t;
using HANDLE=int;
#define INVALID_HANDLE_VALUE (-1)
#define CTL_CODE(a,b,c,d) (b)
#include "../driver/TouchPtpIo.h"
constexpr DWORD ERROR_REVISION_MISMATCH=1306,ERROR_INVALID_DATA=13;
constexpr int GENERIC_READ=1,GENERIC_WRITE=2,OPEN_EXISTING=3,FILE_ATTRIBUTE_NORMAL=1;
using UINT32=uint32_t;
constexpr DWORD ERROR_SUCCESS=0,QDC_ONLY_ACTIVE_PATHS=2,DISPLAYCONFIG_PATH_ACTIVE=1;
constexpr int DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL=-2147483647-1;
constexpr int DISPLAYCONFIG_OUTPUT_TECHNOLOGY_LVDS=6;
constexpr int DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED=11;
constexpr int DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED=13;
struct DISPLAYCONFIG_PATH_INFO {
    unsigned flags;
    struct {bool targetAvailable;int outputTechnology;unsigned rotation;} targetInfo;
};
struct DISPLAYCONFIG_MODE_INFO {};
DISPLAYCONFIG_PATH_INFO displays[4]={{1,{true,5,3}},{1,{true,11,2}},{0,{true,6,3}},{1,{false,13,4}}};
unsigned snapshots=0,writeCount=0,cached=0,queries=0,angleCode=0;
int queryResult=0;
bool failRotate=false;
DWORD QueryDisplayConfig(unsigned flags,UINT32* n,DISPLAYCONFIG_PATH_INFO* out,
                         UINT32* m,DISPLAYCONFIG_MODE_INFO*,void* topology) {
    assert(flags==QDC_ONLY_ACTIVE_PATHS && !topology && *n>=4 && *m>=4);
    ++snapshots;
    *n=4;
    for(unsigned i=0;i<4;i++) out[i]=displays[i];
    return queryResult;
}
void cacheRotation(unsigned r) {++writeCount;cached=r;}

int err=0;
TP_STATUS k{3,TP_READY,0,0,0};
ULONGLONG nowms=17000;
ULONGLONG GetTickCount64(){return nowms;}
int CreateFileW(const wchar_t* path,int access,int share,void*,int disposition,int,void*) {
    assert(std::wcscmp(path,L"\\\\.\\TouchPTPPortable")==0);
    assert(access==(GENERIC_READ|GENERIC_WRITE) && share==0 && disposition==OPEN_EXISTING);
    return 1;
}
void CloseHandle(int){k.flags &= ~(TP_ENABLED|TP_SEEN);}
int GetLastError(){return err;}
unsigned byMouse=0,byTap=0;
bool DeviceIoControl(HANDLE h,DWORD code,void*,ULONG,TP_STATUS* out,ULONG size,DWORD* n,void*) {
    assert(h==1 && size==sizeof(k));
    if(err) return false;
    if(code==IOCTL_TP_ENABLE || code==IOCTL_TP_ENABLE_MOUSE) {
        assert((k.flags&TP_READY) && !(k.flags&TP_CONTACTS));
        if(code==IOCTL_TP_ENABLE) {assert(k.flags&TP_SEEN);++byTap;}
        else {assert(k.flags&TP_MOUSE_OK);++byMouse;}
        k.flags |= TP_ENABLED;k.frames=0;
    }
    else if(code==IOCTL_TP_ROTATE_0 || code==IOCTL_TP_ROTATE_90 ||
            code==IOCTL_TP_ROTATE_180 || code==IOCTL_TP_ROTATE_270) {
        assert(k.flags&TP_ROTATION_OK);
        if(failRotate) return false;
        ++queries;angleCode=code;
    }
    else if(code==IOCTL_TP_DISABLE) k.flags &= ~(TP_ENABLED|TP_SEEN);
    else assert(code==IOCTL_TP_PING || code==IOCTL_TP_STATUS);
    *out=k; *n=sizeof(k);
    return true;
}
namespace {
#include "Controller.h"
}
int main() {
    connectDriver(); assert(!connected());
    notifications=timer=true;connectDriver();assert(connected());
    flip();assert(!state.kernel() && !byMouse && !byTap && notice);
    k.flags |= TP_SEEN|TP_CONTACTS;
    flip();assert(!state.kernel());
    k.flags &= ~TP_CONTACTS;
    flip();assert(trial() && byTap==1);
    poll(true,true);assert(trial());
    nowms+=15000;k.frames=100;poll(true);assert(!state.kernel() && !state.verified && connected());
    k.flags |= TP_SEEN; flip(); assert(trial());
    k.frames=1;poll(true);assert(state.verified && state.kernel());
    nowms+=30000;poll();assert(state.kernel());
    displayChange(true);assert(state.verified && state.kernel());
    displayChange(false);assert(!state.kernel() && !state.verified && !(k.flags&TP_ENABLED));
    k.flags|=TP_MOUSE_OK|TP_CONTACTS;
    flip();assert(!state.kernel() && !byMouse);
    k.flags &= ~(TP_READY|TP_CONTACTS);
    flip();assert(!state.kernel() && !byMouse);
    k.flags |= TP_READY;
    flip();assert(trial() && byMouse==1);
    auto limit=state.deadline;
    nowms+=500;displayChange(true);assert(trial() && state.deadline==limit);
    poll(true);assert(trial() && !report.frames);
    poll(true,true);assert(state.verified && state.kernel() && !report.frames);
    flip();assert(!state.kernel());
    flip();assert(state.kernel() && !trial() && byMouse==2);
    sessionChange(false);assert(!connected() && !state.kernel() && !state.verified);
    displayChange(true);flip();assert(!connected() && !state.kernel());
    powerChange(true);assert(!connected() && !state.kernel());
    sessionChange(true);assert(connected() && !state.kernel());
    flip();assert(trial());
    powerChange(false);assert(!connected() && !state.kernel());
    sessionChange(true);displayChange(true);assert(!connected() && !state.kernel());
    powerChange(true);assert(connected() && !state.kernel());
    flip();assert(trial());
    powerChange(true);assert(connected() && !state.kernel());
    displayChange(true);assert(!state.kernel() && !(k.flags&TP_ENABLED));
    k.flags |= TP_SEEN;flip();assert(trial() && byTap==3);
    k.flags &= ~TP_ENABLED;
    poll();assert(!state.kernel() && !state.verified);
    flip();assert(trial());
    err=2;poll();assert(!connected() && !state.kernel() && !(k.flags&TP_ENABLED));
    err=0;k.version=2;flip();assert(!connected() && systemError==ERROR_REVISION_MISMATCH);
    k.version=3;flip();assert(connected() && !state.kernel());
    flip();assert(trial());
    stop(nullptr,true);assert(!connected() && !state.kernel() && !(k.flags&TP_ENABLED));
    assert(!queries && !snapshots); // Legacy driver never receives a rotation request.
    rotation.restore(77,99);assert(!rotation.preference && rotation.requested()==1);
    rotation.restore(0,4);assert(rotation.requested()==4);
    rotation.restore(0,0);
    k.flags=TP_READY|TP_MOUSE_OK|TP_ROTATION_OK|TP_SQUARE_OK;
    connectDriver(); assert(connected() && snapshots==1 && cached==2 && !queries);
    flip();assert(trial() && angleCode==IOCTL_TP_ROTATE_270 && queries==1 && writeCount==1);
    const auto countdown=state.deadline;
    const auto beforeMouse=byMouse;
    for(int i=0;i<20;++i) poll();
    assert(snapshots==2 && queries==1); // No per-heartbeat display queries.
    displays[1].targetInfo.rotation=4;
    k.flags|=TP_CONTACTS;
    displayChange(true);
    assert(angleCode==IOCTL_TP_ROTATE_90 && queries==2 && trial() && state.deadline==countdown);
    assert(byMouse==beforeMouse && cached==4 && writeCount==2);
    displayChange(true);assert(queries==2 && writeCount==2);
    displays[1].flags=0;
    displays[0].targetInfo.rotation=1;
    displayChange(true);assert(queries==2 && cached==4 && !rotation.observing);
    displays[1].flags=1;
    displays[1].targetInfo.rotation=3;
    queryResult=122;observeRotation(true);assert(queries==2 && cached==4);
    queryResult=0;
    displays[3].targetInfo.targetAvailable=true;
    observeRotation(true);assert(queries==2 && !rotation.observing); // Conflicting panels.
    displays[3].targetInfo.targetAvailable=false;
    for(int tech : {DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL,DISPLAYCONFIG_OUTPUT_TECHNOLOGY_LVDS,
                 DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED,DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED}) {
        displays[1].targetInfo.outputTechnology=tech;
        observeRotation(true); assert(rotation.observing && cached==3 && angleCode==IOCTL_TP_ROTATE_180);
    }
    rotation.preference=1;syncRotation(false);assert(angleCode==IOCTL_TP_ROTATE_0);
    displays[1].targetInfo.rotation=2;
    observeRotation(true);assert(cached==2 && angleCode==IOCTL_TP_ROTATE_0);
    rotation.preference=0;syncRotation(false);assert(angleCode==IOCTL_TP_ROTATE_270);
    k.flags&=~TP_CONTACTS;
    displayChange(false);assert(!state.kernel() && !(k.flags&TP_ENABLED));
    displays[1].targetInfo.rotation=1;
    observeRotation(true);assert(cached==1 && byMouse==beforeMouse);
    flip();assert(state.kernel() && angleCode==IOCTL_TP_ROTATE_0);
    displays[1].targetInfo.rotation=3;
    observeRotation(false);assert(!state.kernel() && !(k.flags&TP_ENABLED));
    failRotate=true;flip();assert(!connected() && !state.kernel());
    failRotate=false;connectDriver();flip();assert(connected() && trial());
    k.flags&=~TP_ENABLED;displays[1].targetInfo.rotation=4;
    observeRotation(true);assert(!state.kernel() && connected());
    flip();assert(state.kernel());powerChange(false);
    assert(!connected() && !state.kernel());
    const auto oldQueries=queries;
    observeRotation(true);powerChange(true);assert(!state.kernel() && queries==oldQueries);
    puts("PASS all rotations, internal paths, stale and external topology, offline cache, manual mode, lease and legacy checks");
    puts("Passed portable device path, tap fallback, mouse, idle, confirmation, displays, power, session and disconnect checks");
}
