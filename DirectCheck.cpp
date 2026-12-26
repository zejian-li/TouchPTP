// TouchPTP Portable 0.6.0 post-attachment check for the elevated installer.
// Usage: DirectCheck.exe "<exact reviewed collection hardware ID>" [--verify-profile]
// Build with user32, gdi32, setupapi, shell32 and hid. No Raw Input registration,
// HID writes, report capture, touchpad activation or device configuration.
// Capture stdout and require both exit code 0 and the DirectCheck PASS line.
// A timeout in the parent also protects against a hung synchronous IOCTL.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winioctl.h>
#include <setupapi.h>
#include <shellapi.h>
extern "C" {
#include <hidsdi.h>
}
#include <stdio.h>
#include <wchar.h>
#include "driver/TouchPtpIo.h"
#include "driver/TouchFrame.h"
#include "hid/TouchParser.h"
#include "driver/TouchClock.h"
#include "driver/TouchProfile.h"
#include "driver/Bindings.h"

namespace {
static_assert(sizeof(TP_STATUS)==24 && TP_ABI_VERSION==3, "Controller ABI mismatch");
const TP_PROFILE* selected=nullptr;
constexpr wchar_t clsName[]=L"TouchPTPPortable.DirectCheck.06";
constexpr UINT timerId=1, interval=125;
constexpr int width=432, height=266;
constexpr DWORD style=WS_CAPTION|WS_SYSMENU|WS_OVERLAPPED;
constexpr DWORD exStyle=WS_EX_TOPMOST;
constexpr ULONG required=TP_POWERED|TP_LAYOUT_OK|TP_OUTPUT_OK|TP_READY|TP_MOUSE_OK|TP_ROTATION_OK|TP_SQUARE_OK;
constexpr ULONGLONG bootMs=12000, tapMs=30000;

enum class Identity {Unknown, Other, Exact};
enum class Phase {Waiting, Ready, Held, Lifting};
enum Result {Pass=0, Cancelled=1, NoEndpoint=2, NoHardware=3, NotReady=4,
             BadAbi=5, BadRequest=6, AlreadyEnabled=7, NoTap=8, LostReady=9,
             DisplayChanged=10, StartupError=11, OutputError=12};

// A status read can already contain the lift when Windows delivers the
// down message. Require an increase since the last known idle state and
// at least two fresh reads by the time the matching up message arrives.
struct Trial {
    Phase phase=Phase::Waiting;
    ULONGLONG deadline=0, liftedAt=0, frames=0;
    ULONG baseline=0;
    UINT32 id=0;
    HANDLE source=nullptr;
    unsigned downs=0, ups=0, rejected=0;
    bool matched=false, seenAtIdle=false;
    const wchar_t* tip=nullptr;

    void arm(const TP_STATUS& r, ULONGLONG now) {
        deadline=now+tapMs;
        frames=r.frames;
        baseline=r.reads;
        seenAtIdle=(r.flags&TP_SEEN)!=0;
        phase=Phase::Ready;
    }
    void reject(const wchar_t* why, const TP_STATUS& r) {
        ++rejected;
        tip=why;
        phase=Phase::Ready;
        baseline=r.reads;
        seenAtIdle=(r.flags&TP_SEEN)!=0;
        id=0; source=nullptr;
    }
    bool direct(const TP_STATUS& r) const {
        return r.version==TP_ABI_VERSION && (r.flags&required)==required &&
               !(r.flags&TP_ENABLED) && r.frames==frames;
    }
    void down(UINT32 pointer, HANDLE device, Identity identity, const TP_STATUS& r) {
        matched=identity==Identity::Exact;
        ++downs;
        if(phase!=Phase::Ready || !direct(r) || !(r.flags&TP_SEEN) || r.reads<=baseline ||
           identity==Identity::Other) {
            reject(L"Lift all fingers and tap once more.",r);
            return;
        }
        // Some stacks expose no Raw Input name. In this case require
        // either a fresh seen transition or live touchscreen contact on down.
        if(!matched && seenAtIdle && !(r.flags&TP_CONTACTS)) {
            reject(L"Hold one finger briefly on the target, then lift.",r);
            return;
        }
        id=pointer; source=device;
        phase=Phase::Held;
        tip=nullptr;
    }
    void up(UINT32 pointer, HANDLE device, ULONGLONG now, const TP_STATUS& r) {
        if(phase!=Phase::Held) return;
        if(pointer!=id || device!=source || !direct(r)) {
            reject(L"Use one finger on the built-in screen.",r);
            return;
        }
        ++ups;
        phase=Phase::Lifting;
        liftedAt=now;
    }
    bool verified(ULONGLONG now, const TP_STATUS& r) const {
        return phase==Phase::Lifting && now<deadline && direct(r) &&
               (r.flags&TP_SEEN) && !(r.flags&TP_CONTACTS) &&
               r.reads>baseline && r.reads-baseline>=2;
    }
};

Trial trial;
TP_STATUS report{};
HANDLE channel=INVALID_HANDLE_VALUE;
HWND window=nullptr;
DWORD lastError=0;
ULONGLONG started=0;
Result result=Cancelled;
const char* reason="window-closed";
bool done=false;
WCHAR hidPath[2049]{};
unsigned matches=0;
UINT dpi=96;
HFONT body=nullptr, title=nullptr, caption=nullptr;

void finish(Result code, const char* message, DWORD err=0) {
    if(done) return;
    done=true;
    result=code;
    reason=message;
    lastError=err;
    // WM_QUIT supplied by someone else never changes our explicit result.
    PostQuitMessage(static_cast<int>(code));
}

// Only accept one of the same reviewed IDs compiled into the filter.
// The returned pointer always refers to the static binding table.
const TP_PROFILE* selection(int argc,wchar_t* const* args) {
    if(!args || argc!=2 || !args[1]) return nullptr;
    const TP_PROFILE* found=nullptr;
    for(const auto& profile:TpBindings) {
        if(!TpIsExactId(args[1],profile.hardwareId)) continue;
        if(found) return nullptr;
        found=&profile;
    }
    return found;
}

enum class Candidate { Other, Selected, Conflict, Unavailable };
Candidate classify(const wchar_t* ids,ULONG n) {
    if(!ids || n<3 || ids[n-1] || ids[n-2]) return Candidate::Unavailable;
    // Check every hardware ID. The same collection may expose aliases.
    // Two reviewed IDs in the same list cannot select two different rules.
    const TP_PROFILE* match=nullptr;
    ULONG start=0;
    while(start<n && ids[start]) {
        for(const auto& profile:TpBindings) {
            if(!TpIsExactId(ids+start,profile.hardwareId)) continue;
            if(match && match!=&profile) return Candidate::Conflict;
            match=&profile;
        }
        while(ids[start]) ++start;
        ++start;
    }
    while(start<n) if(ids[start++]) return Candidate::Unavailable;
    if(!match) return Candidate::Other;
    return match==selected ? Candidate::Selected : Candidate::Conflict;
}

Candidate candidate(HDEVINFO set, SP_DEVINFO_DATA& dev) {
    wchar_t ids[4096]{};
    DWORD kind=0,bytes=0;
    if(!SetupDiGetDeviceRegistryPropertyW(set,&dev,SPDRP_HARDWAREID,&kind,
        reinterpret_cast<BYTE*>(ids),sizeof(ids),&bytes) || kind!=REG_MULTI_SZ ||
        bytes>sizeof(ids) || bytes%sizeof(wchar_t)) return Candidate::Unavailable;
    return classify(ids,static_cast<ULONG>(bytes/sizeof(wchar_t)));
}

bool locate() {
    hidPath[0]=0;
    matches=0;
    bool complete=true;
    GUID hid{};
    HidD_GetHidGuid(&hid);
    HDEVINFO devices=SetupDiGetClassDevsW(&hid,nullptr,nullptr,DIGCF_DEVICEINTERFACE|DIGCF_PRESENT);
    if(devices==INVALID_HANDLE_VALUE) {lastError=GetLastError(); return false;}
    for(DWORD i=0;;++i) {
        SP_DEVICE_INTERFACE_DATA iface{};
        iface.cbSize=sizeof(iface);
        if(!SetupDiEnumDeviceInterfaces(devices,nullptr,&hid,i,&iface)) {
            DWORD e=GetLastError();
            if(e!=ERROR_NO_MORE_ITEMS){lastError=e; complete=false;}
            break;
        }
        alignas(SP_DEVICE_INTERFACE_DETAIL_DATA_W)
            BYTE buf[sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W)+2048*sizeof(wchar_t)]{};
        auto detail=reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buf);
        detail->cbSize=sizeof(*detail);
        SP_DEVINFO_DATA dev{};
        dev.cbSize=sizeof(dev);
        if(!SetupDiGetDeviceInterfaceDetailW(devices,&iface,detail,sizeof(buf),nullptr,&dev)) {
            complete=false;
            lastError=GetLastError();
            continue;
        }
        const Candidate c=candidate(devices,dev);
        if(c==Candidate::Other) continue;
        if(c==Candidate::Unavailable) {complete=false;lastError=ERROR_INVALID_DATA;continue;}
        ++matches;
        if(c==Candidate::Conflict || matches>1) {
            finish(NoHardware,"ambiguous-or-wrong-touchscreen");
            break;
        }
        const size_t n=wcslen(detail->DevicePath);
        if(n && n<=2048) wmemcpy(hidPath,detail->DevicePath,n+1);
    }
    SetupDiDestroyDeviceInfoList(devices);
    if(!complete || done || matches!=1) hidPath[0]=0;
    return hidPath[0]!=0;
}
// No driver handle, feature requests or input reads. Reuse the exact
// preparation logic before signing and again before attachment. A different
// firmware layout can have the same ACPI ID.
void verifyProfile() {
    if(!locate()) { finish(NoHardware,"profile-target-unavailable",lastError); return; }
    HANDLE h=CreateFileW(hidPath,0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,
                         OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(h==INVALID_HANDLE_VALUE) { finish(NoHardware,"metadata-handle",GetLastError()); return; }
    HIDD_ATTRIBUTES a{};
    a.Size=sizeof(a);
    PHIDP_PREPARSED_DATA ppd=nullptr;
    const bool got=HidD_GetAttributes(h,&a) && HidD_GetPreparsedData(h,&ppd) && ppd;
    const DWORD err=got ? 0 : GetLastError();
    CloseHandle(h);
    static TP_PARSER p{};
    const bool ok=got && TpParserInit(&p,ppd)==0 &&
                  TpPrepareProfile(*selected,a.VendorID,a.ProductID,p);
    SecureZeroMemory(&p,sizeof(p));
    if(ppd) HidD_FreePreparsedData(ppd);
    if(!got) finish(NoHardware,"cannot-read-hid-metadata",err);
    else if(!ok) finish(NotReady,"descriptor-or-attributes-mismatch");
    else finish(Pass,"verified-hid-profile");
}

Identity identityOf(HANDLE source) {
    if(!source || !*hidPath) return Identity::Unknown;
    alignas(DWORD) wchar_t name[2049]{};
    UINT chars=2048;
    UINT count=GetRawInputDeviceInfoW(source,RIDI_DEVICENAME,name,&chars);
    if(!count || count>2048 || !*name) return Identity::Unknown;
    return !_wcsicmp(name,hidPath) ? Identity::Exact : Identity::Other;
}
// Only use contact-count corroboration without a readable source name
// when the sole touch pointer is the pointer delivering the tap.
bool singleTouchSource(HANDLE source) {
    POINTER_DEVICE_INFO devices[32]{};
    UINT32 count=32;
    if(!source || !GetPointerDevices(&count,devices) || count>32) return false;
    unsigned screens=0;
    for(UINT32 i=0;i<count;++i) {
        if(devices[i].pointerDeviceType!=POINTER_DEVICE_TYPE_TOUCH) continue;
        if(devices[i].device!=source) return false;
        ++screens;
    }
    return screens==1;
}
HMONITOR touchMonitor() {
    POINTER_DEVICE_INFO devices[32]{};
    UINT32 count=32;
    if(GetPointerDevices(&count,devices) && count<=32) {
        for(UINT32 i=0;i<count;++i)
            if(devices[i].pointerDeviceType==POINTER_DEVICE_TYPE_TOUCH &&
               devices[i].monitor && identityOf(devices[i].device)==Identity::Exact) return devices[i].monitor;
    }
    return MonitorFromWindow(window,MONITOR_DEFAULTTOPRIMARY);
}
bool refresh() {
    if(done || channel==INVALID_HANDLE_VALUE) return false;
    TP_STATUS r{};
    DWORD n=0;
    // The control ABI requires a read/write handle even for this single
    // status-only call. Neither coordinates nor input bytes are supplied.
    if(!DeviceIoControl(channel,IOCTL_TP_STATUS,nullptr,0,&r,sizeof(r),&n,nullptr)) {
        finish(BadRequest,"status-request",GetLastError()); return false;
    }
    report=r;
    lastError=0;
    if(n!=sizeof(r) || r.version!=TP_ABI_VERSION) {
        finish(BadAbi,"status-ABI",ERROR_REVISION_MISMATCH); return false;
    }
    if(r.flags&TP_ENABLED) {finish(AlreadyEnabled,"unexpected-routing"); return false;}
    if(trial.phase!=Phase::Waiting && !trial.direct(r)) {
        finish(LostReady,"lost-readiness"); return false;
    }
    return true;
}

int px(int n) {return MulDiv(n,static_cast<int>(dpi),96);}
RECT area(int left,int top,int right,int bottom) {
    return {px(left),px(top),px(right),px(bottom)};
}
RECT target() {return area(20,86,width-20,173);}
void layout(UINT scale, const RECT& screen, bool center) {
    dpi=scale;
    auto create=[](HFONT& font,int size,int weight) {
        if(font) DeleteObject(font);
        font=CreateFontW(-px(size),0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
    };
    create(body,15,FW_NORMAL); create(caption,13,FW_NORMAL); create(title,21,FW_SEMIBOLD);
    RECT frame=area(0,0,width,height);
    AdjustWindowRectExForDpi(&frame,style,FALSE,exStyle,scale);
    int w=frame.right-frame.left,h=frame.bottom-frame.top;
    int x=screen.left+(center ? (screen.right-screen.left-w)/2 : 0);
    int y=screen.top+(center ? (screen.bottom-screen.top-h)/2 : 0);
    SetWindowPos(window,HWND_TOPMOST,x,y,w,h,SWP_NOACTIVATE);
}
void centerWindow() {
    MONITORINFO mi{};
    mi.cbSize=sizeof(mi);
    if(!GetMonitorInfoW(touchMonitor(),&mi)) {
        finish(StartupError,"monitor",GetLastError()); return;
    }
    layout(GetDpiForWindow(window),mi.rcWork,true);
}
void text(HDC dc, RECT rect, const wchar_t* label, HFONT font, COLORREF color) {
    auto before=SelectObject(dc,font);
    SetBkMode(dc,TRANSPARENT);
    SetTextColor(dc,color);
    DrawTextW(dc,label,-1,&rect,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);
    SelectObject(dc,before);
}
void paint(HDC dc) {
    constexpr COLORREF ink=RGB(22,41,61),muted=RGB(71,92,115),teal=RGB(0,103,87);
    bool waiting=trial.phase==Phase::Waiting;
    bool down=trial.phase==Phase::Held;
    RECT full=area(0,0,width,height), button=target();
    auto brush=SelectObject(dc,GetStockObject(DC_BRUSH));
    auto pen=SelectObject(dc,GetStockObject(NULL_PEN));
    SetDCBrushColor(dc,RGB(246,249,252));
    FillRect(dc,&full,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    SetDCBrushColor(dc,waiting ? RGB(216,226,235) : down ? ink : teal);
    RoundRect(dc,button.left,button.top,button.right,button.bottom,px(22),px(22));
    SelectObject(dc,pen); SelectObject(dc,brush);
    text(dc,area(12,12,width-12,49),L"Check direct touch",title,ink);
    text(dc,area(10,48,width-10,74),L"Use one finger on the tablet screen.",body,muted);
    const wchar_t* mainText=waiting ? L"Waiting for the driver" :
        down ? L"Lift your finger" : trial.phase==Phase::Lifting ? L"Checking release" : L"Tap here and lift";
    text(dc,button,mainText,title,waiting ? muted : RGB(255,255,255));
    const wchar_t* hint=trial.tip ? trial.tip : L"Mouse and pen clicks do not count.";
    if(waiting) {
        if(channel==INVALID_HANDLE_VALUE) hint=L"Opening the TouchPTP controller...";
        else if(!(report.flags&TP_SQUARE_OK)) hint=L"Waiting for the Portable driver...";
        else if(!(report.flags&TP_LAYOUT_OK)) hint=L"Checking the touchscreen layout...";
        else if(!(report.flags&TP_OUTPUT_OK)) hint=L"Waiting for Windows touchpad mode...";
        else if(report.flags&TP_CONTACTS) hint=L"Lift all fingers before testing.";
        else hint=L"Finding the selected touchscreen...";
    }
    text(dc,area(8,178,width-8,207),hint,body,muted);
    ULONGLONG now=GetTickCount64(),until=waiting ? started+bootMs : trial.deadline;
    unsigned secs=now<until ? static_cast<unsigned>((until-now+999)/1000) : 0;
    wchar_t line[110]{};
    swprintf(line,110,L"%u s remaining   \u00b7   Closing cancels setup",secs);
    text(dc,area(8,209,width-8,235),line,body,teal);
    swprintf(line,110,L"Flags 0x%02lX     Reads %lu     Status 0x%08lX",report.flags,report.reads,report.error);
    text(dc,area(8,236,width-8,259),line,caption,muted);
}

void tick() {
    if(done) return;
    if(trial.phase==Phase::Waiting) {
        if(channel==INVALID_HANDLE_VALUE) {
            channel=CreateFileW(TP_DEVICE_PATH,GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL,nullptr);
            if(channel==INVALID_HANDLE_VALUE) lastError=GetLastError();
        }
        if(channel!=INVALID_HANDLE_VALUE && !refresh()) return;
        if(channel!=INVALID_HANDLE_VALUE && (report.flags&required)==required &&
           !(report.flags&TP_CONTACTS) && !*hidPath) locate();
        if(done) return;
        ULONGLONG now=GetTickCount64();
        if(now>=started+bootMs) {
            if(channel==INVALID_HANDLE_VALUE) finish(NoEndpoint,"open-timeout",lastError);
            else if((report.flags&required)!=required || (report.flags&TP_CONTACTS))
                finish(NotReady,"driver-not-ready",lastError);
            else finish(NoHardware,"no-unique-touchscreen-interface",lastError);
        } else if(*hidPath) {
            centerWindow();
            if(!done && refresh() && (report.flags&required)==required && !(report.flags&TP_CONTACTS))
                trial.arm(report,GetTickCount64());
            else hidPath[0]=0;
        }
    } else {
        if(!refresh()) return;
        ULONGLONG now=GetTickCount64();
        if(now>=trial.deadline) finish(NoTap,"touch-timeout");
        else if(trial.verified(now,report)) finish(Pass,"physical-down-and-lift");
        else if(trial.phase==Phase::Lifting && now-trial.liftedAt>=1200)
            trial.reject(L"Lift all fingers, then tap again.",report);
        else if(trial.phase==Phase::Ready && !(report.flags&TP_CONTACTS)) {
            trial.baseline=report.reads;
            trial.seenAtIdle=(report.flags&TP_SEEN)!=0;
        }
    }
    if(!done) InvalidateRect(window,nullptr,FALSE);
}

void pointer(HWND h,UINT msg,WPARAM wp) {
    if(done || trial.phase==Phase::Waiting) return;
    UINT32 id=GET_POINTERID_WPARAM(wp);
    POINTER_INFO p{};
    INPUT_MESSAGE_SOURCE origin{};
    bool injection=GetCurrentInputMessageSource(&origin) && origin.originId==IMO_INJECTED;
    if(!GetPointerInfo(id,&p) || p.pointerType!=PT_TOUCH) return;
    if(!refresh()) return;
    ULONGLONG now=GetTickCount64();
    if(now>=trial.deadline) {finish(NoTap,"touch-timeout"); return;}
    const wchar_t* retry=L"Lift and tap the colored area with one finger.";
    if(injection || p.hwndTarget!=h || (p.pointerFlags&POINTER_FLAG_CANCELED) ||
        !(p.pointerFlags&POINTER_FLAG_PRIMARY)) trial.reject(retry,report);
    else if(msg==WM_POINTERDOWN || msg==WM_POINTERUP) {
        POINT point=p.ptPixelLocation;
        RECT rect=target();
        const Identity identity=identityOf(p.sourceDevice);
        if(!ScreenToClient(h,&point) || !PtInRect(&rect,point)) trial.reject(retry,report);
        else if(identity==Identity::Other || (identity==Identity::Unknown && !singleTouchSource(p.sourceDevice)))
            trial.reject(L"Use the tablet's built-in touchscreen.",report);
        else if(msg==WM_POINTERDOWN && (p.pointerFlags&POINTER_FLAG_INCONTACT)) {
            trial.down(id,p.sourceDevice,identity,report);
        } else if(msg==WM_POINTERUP && !(p.pointerFlags&POINTER_FLAG_INCONTACT)) {
            trial.up(id,p.sourceDevice,now,report);
            if(identity==Identity::Exact) trial.matched=true;
            if(trial.verified(GetTickCount64(),report)) finish(Pass,"physical-down-and-lift");
        } else trial.reject(retry,report);
    }
    if(!done) InvalidateRect(h,nullptr,FALSE);
}

LRESULT CALLBACK procedure(HWND h,UINT msg,WPARAM wp,LPARAM lp) {
    switch(msg) {
        case WM_CREATE: window=h;return 0;
        case WM_TIMER: if(wp==timerId) tick();return 0;
        case WM_POINTERDOWN:case WM_POINTERUP:case WM_POINTERUPDATE:
            pointer(h,msg,wp);return 0;
        case WM_POINTERCAPTURECHANGED:
            if(trial.phase==Phase::Held && GET_POINTERID_WPARAM(wp)==trial.id)
                trial.reject(L"Tap again with one finger.",report);
            return 0;
        case WM_DPICHANGED:
            layout(LOWORD(wp),*reinterpret_cast<RECT*>(lp),false);return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC dc=BeginPaint(h,&ps);
            HDC mem=CreateCompatibleDC(dc);
            HBITMAP bmp=CreateCompatibleBitmap(dc,px(width),px(height));
            if(mem && bmp) {
                auto old=SelectObject(mem,bmp);
                paint(mem);
                BitBlt(dc,0,0,px(width),px(height),mem,0,0,SRCCOPY);
                SelectObject(mem,old);
            } else paint(dc);
            if(bmp) DeleteObject(bmp);
            if(mem) DeleteDC(mem);
            EndPaint(h,&ps);return 0;
        }
        case WM_ERASEBKGND:return 1;
        case WM_CLOSE:case WM_DESTROY:case WM_QUERYENDSESSION:
            finish(Cancelled,"cancelled");return TRUE;
        case WM_POWERBROADCAST:
            if(wp==PBT_APMSUSPEND) finish(Cancelled,"suspended");
            return TRUE;
        case WM_DISPLAYCHANGE:finish(DisplayChanged,"display-changed");return 0;
        case WM_KEYDOWN:if(wp==VK_ESCAPE) {finish(Cancelled,"escape");return 0;}break;
    }
    return DefWindowProcW(h,msg,wp,lp);
}

void run(HINSTANCE instance) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW cls{};
    cls.hInstance=instance;
    cls.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));
    cls.lpfnWndProc=procedure;
    cls.lpszClassName=clsName;
    if(!RegisterClassW(&cls) ||
       !CreateWindowExW(exStyle,clsName,L"TouchPTP Portable   \u00b7   Installation check",style,
         CW_USEDEFAULT,CW_USEDEFAULT,width,height,nullptr,nullptr,instance,nullptr)) {
        finish(StartupError,"create-window",GetLastError()); return;
    }
    if(!SetTimer(window,timerId,interval,nullptr)) {
        finish(StartupError,"timer",GetLastError()); return;
    }
    centerWindow();
    if(done) return;
    ShowWindow(window,SW_SHOWNORMAL);
    UpdateWindow(window);
    SetForegroundWindow(window);
    MSG msg{};
    while(!done) {
        int value=GetMessageW(&msg,nullptr,0,0);
        if(value<0) {finish(StartupError,"get-message",GetLastError());break;}
        if(!value) {finish(Cancelled,"quit");break;}
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}
} // namespace

int WINAPI WinMain(HINSTANCE instance,HINSTANCE,LPSTR,int) {
    started=GetTickCount64();
    int argc=0;
    wchar_t** args=CommandLineToArgvW(GetCommandLineW(),&argc);
    const bool metadataOnly=args && argc==3 && !wcscmp(args[2],L"--verify-profile");
    selected=selection(metadataOnly ? 2 : argc,args);
    if(args) LocalFree(args);
    if(!selected) finish(NoHardware,"expected-one-reviewed-hardware-id");
    else if(metadataOnly) verifyProfile();
    else {
        // Fail early on multiple reviewed interfaces. If the interface is
        // still starting, the existing bounded readiness check retries.
        locate();
        hidPath[0]=0;
        if(!done) run(instance);
    }
    if(window && IsWindow(window)) {
        KillTimer(window,timerId);
        DestroyWindow(window);
    }
    if(channel!=INVALID_HANDLE_VALUE) CloseHandle(channel);
    if(body) DeleteObject(body);
    if(title) DeleteObject(title);
    if(caption) DeleteObject(caption);
    char line[512]{};
    int n=snprintf(line,sizeof(line),
        "%s %s exit=%d reason=%s win32=%lu abi=%lu flags=0x%02lX ntstatus=0x%08lX "
        "reads=%lu frames=%llu matches=%u matched=%u downs=%u ups=%u rejected=%u elapsed_ms=%llu\r\n",
        metadataOnly?"ProfileCheck":"DirectCheck",result==Pass?"PASS":"FAIL",
        static_cast<int>(result),reason,lastError,report.version,
        report.flags,report.error,report.reads,report.frames,matches,static_cast<unsigned>(trial.matched),
        trial.downs,trial.ups,trial.rejected,GetTickCount64()-started);
    DWORD written=0;
    if(n<=0 || n>=static_cast<int>(sizeof(line)) ||
       !WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),line,static_cast<DWORD>(n),&written,nullptr) ||
       written!=static_cast<DWORD>(n)) {
        if(result==Pass) return OutputError;
    }
    return result;
}
