#pragma once
#include "CheckReport.h"

namespace live {
inline ULONGLONG time100ns() {
    LARGE_INTEGER hz{},t{};
    if(!QueryPerformanceFrequency(&hz) || !QueryPerformanceCounter(&t) || hz.QuadPart<=0)
        return GetTickCount64()*10000ULL;
    // Keep the conversion accurate even after a long system uptime.
    const auto freq=static_cast<ULONGLONG>(hz.QuadPart);
    const auto ticks=static_cast<ULONGLONG>(t.QuadPart);
    return (ticks/freq)*10000000ULL+((ticks%freq)*10000000ULL)/freq;
}
inline ULONG axis(LONG v,LONG lo,LONG hi) {
    if(v<=lo || hi<=lo+1) return 0;
    if(v>=hi-1) return 65535;
    return static_cast<ULONG>(MulDiv(v-lo,65535,hi-lo-1));
}

// Independent reference stream. Counts only PT_TOUCH Windows frames targeting
// our window. A missing source path stays unverified, never a raw match.
struct TouchTrack {
    CheckReport result{};
    // Some pointer stacks expose scan time as a pointer property even when
    // they supply no WM_INPUT packets. This is separate from the HID stream.
    POINTER_DEVICE_PROPERTY scanProp{};
    unsigned propReads=0,propFailures=0,propSteps=0,bestSteps=0;
    ULONG startScan=0,lastScan=0,bestDelta=0;
    ULONGLONG startTime=0,lastTime=0,bestSpan=0;
    void discoverClock() {
        POINTER_DEVICE_PROPERTY props[128]{};
        UINT32 count=128;
        if(!matched || !GetPointerDeviceProperties(source,&count,props) || count>128) return;
        for(UINT32 i=0;i<count;++i) {
            if(props[i].usagePageId==0x0d && props[i].usageId==0x56) {
                scanProp=props[i]; return;
            }
        }
    }
    void clockSample(UINT32 id,ULONGLONG time) {
        if(!scanProp.usageId) return;
        LONG value=0;
        if(!GetRawPointerDeviceData(id,1,1,&scanProp,&value)) {
            ++propFailures; lastTime=0; return;
        }
        ++propReads;
        const ULONG scan=static_cast<ULONG>(value);
        if(!lastTime || time<lastTime || time-lastTime>1000000ULL || scan<lastScan) {
            startScan=scan; startTime=time; propSteps=0;
        } else if(scan>lastScan) {
            ++propSteps;
            if(propSteps>=16 && time-startTime>bestSpan) {
                bestSpan=time-startTime; bestDelta=scan-startScan; bestSteps=propSteps;
            }
        }
        lastTime=time;
        lastScan=scan;
    }
    void describeClock(wchar_t* dest,size_t capacity) const {
        if(bestDelta && bestSteps>=16 && bestSpan>=2500000ULL) {
            swprintf(dest,capacity,L"Pointer scan property estimate %.4f us per tick over %.0f ms (%u increments).",
                static_cast<double>(bestSpan)/(10.0*bestDelta),static_cast<double>(bestSpan)/10000.0,bestSteps);
        } else {
            swprintf(dest,capacity,L"Pointer scan property %ls. Reads %u, failures %u.",
                scanProp.usageId ? L"insufficient for a tick estimate" : L"unavailable",propReads,propFailures);
        }
    }
    HANDLE source=nullptr;
    unsigned frames=0, matched=0, unresolved=0, different=0, errors=0, cancelled=0;
    unsigned peak=0, held=0, up=0, merged=0, lowConfidence=0;
    unsigned lastFrame=0;
    bool seen=false, nativeRect=false;
    RECT pixels{};
    void read(HWND hwnd,UINT32 id,const wchar_t* expected) {
        UINT32 n=16;
        POINTER_TOUCH_INFO items[16]{};
        if(!GetPointerFrameTouchInfo(id,&n,items) || !n || n>16) { ++errors; return; }
        const auto& head=items[0].pointerInfo;
        if(head.pointerType!=PT_TOUCH) return;
        if(seen && lastFrame==head.frameId && head.sourceDevice==source) return;
        if(seen && source!=head.sourceDevice) { ++different; return; }
        alignas(DWORD) wchar_t name[2049]{};
        UINT cap=2048;
        const auto num=head.sourceDevice ? GetRawInputDeviceInfoW(head.sourceDevice,
                                            RIDI_DEVICENAME,name,&cap) : 0;
        if(!num || num>2048 || !expected || !*expected) { ++unresolved; return; }
        if(_wcsicmp(name,expected)) { ++different; return; }
        if(!seen) {
            matched=1;
            source=head.sourceDevice;
            discoverClock();
            RECT physical{};
            nativeRect=GetPointerDeviceRects(source,&physical,&pixels) &&
                pixels.right>pixels.left && pixels.bottom>pixels.top;
            if(!nativeRect) {
                MONITORINFO mi{};
                mi.cbSize=sizeof(mi);
                if(!GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&mi)) {
                    ++errors; return;
                }
                pixels=mi.rcMonitor;
            }
        }
        seen=true; lastFrame=head.frameId;
        TP_FRAME in{};
        unsigned active=0;
        bool cancel=false;
        for(UINT32 i=0;i<n;++i) {
            const auto& p=items[i].pointerInfo;
            if(p.sourceDevice!=source || p.pointerType!=PT_TOUCH || p.hwndTarget!=hwnd) continue;
            const auto flags=p.pointerFlags;
            if(flags&POINTER_FLAG_CANCELED) { cancel=true; continue; }
            const auto pt=p.ptPixelLocationRaw;
            const bool down=(flags&POINTER_FLAG_INCONTACT)!=0;
            const bool confident=(flags&POINTER_FLAG_CONFIDENCE)!=0;
            in.fingers[in.count++]={p.pointerId,
                axis(pt.x,pixels.left,pixels.right),axis(pt.y,pixels.top,pixels.bottom),
                static_cast<BOOLEAN>(down),static_cast<BOOLEAN>(confident)};
            if(down) {
                if(!confident) ++lowConfidence;
                ++active;
            }
        }
        if(cancel) { ++cancelled; held=0; lastTime=0; result.interrupt(); return; }
        if(!in.count) return;
        ++frames;
        if(head.historyCount>1) ++merged;
        if(active>peak) peak=active;
        if(held && !active) ++up;
        held=active;
        const auto time=time100ns();
        if(active) clockSample(id,time); else lastTime=0;
        result.frame(&in,time);
    }
    const wchar_t* identity() const {
        return matched ? L"matched touchscreen" :
               (unresolved ? L"unverified source" : L"no accepted source");
    }
    void clearPrivate() {
        source=nullptr; pixels={}; held=0; startScan=lastScan=0; startTime=lastTime=0;
        scanProp={}; lastFrame=0; seen=false;
        result.resetState();
    }
};
}
