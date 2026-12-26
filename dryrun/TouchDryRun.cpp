// Foreground-only dry run of the touchscreen parser and Precision Touchpad encoder.
// No device writes, global hooks, injection, suppression or driver installation.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define WINVER 0x0A00
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#define NTDDI_VERSION 0x0A000006
#include <windows.h>
#include <setupapi.h>
extern "C" {
#include <hidsdi.h>
}
#include <wchar.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "TouchLookup.h"
#include "RawStream.h"
#include "TouchTrack.h"

namespace {
enum class Phase { Ready, Countdown, Observe, Done };
Phase phase=Phase::Ready;
constexpr UINT kStart=110, kCopy=111, kTick=112;
constexpr int lengthMs=15000;
constexpr COLORREF bg=RGB(14,22,32), panel=RGB(24,38,53), grid=RGB(42,65,84),
  ink=RGB(241,246,251), sub=RGB(170,192,209), mint=RGB(92,231,189), amber=RGB(255,199,119);
HWND win,startBtn,copyBtn;
HFONT heading,body,small,bold;
int width=0,height=0,scale=96;
ULONGLONG when=0;
unsigned elapsed=0;
bool confirmed=false,aborted=false,copied=false,copyFailed=false;
wchar_t path[2048]{},summary[4800]{};
live::TouchLookup locator;
live::RawStream raw;
live::TouchTrack pointer;
live::CheckReport hidPad;
bool working() { return phase==Phase::Countdown || phase==Phase::Observe; }
int px(int n) { return MulDiv(n,scale,96); }
void fonts() {
    auto set=[](HFONT& font,int size,int weight) {
        if(font) DeleteObject(font);
        font=CreateFontW(-px(size),0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
    };
    set(heading,28,600); set(body,16,400); set(small,14,500); set(bold,16,600);
}
void box(HDC dc,RECT r,COLORREF color,int corner=0) {
    auto b=SelectObject(dc,GetStockObject(DC_BRUSH));
    auto p=SelectObject(dc,GetStockObject(NULL_PEN)); SetDCBrushColor(dc,color);
    if(corner) RoundRect(dc,r.left,r.top,r.right+1,r.bottom+1,corner,corner);
    else Rectangle(dc,r.left,r.top,r.right+1,r.bottom+1);
    SelectObject(dc,b); SelectObject(dc,p);
}
void line(HDC dc,const wchar_t* t,RECT r,HFONT font,COLORREF color,UINT align=DT_LEFT) {
    auto old=SelectObject(dc,font);
    SetBkMode(dc,TRANSPARENT); SetTextColor(dc,color);
    DrawTextW(dc,t,-1,&r,DT_SINGLELINE|DT_NOPREFIX|DT_VCENTER|DT_END_ELLIPSIS|align);
    SelectObject(dc,old);
}
void layout() {
    if(!win || !startBtn || !copyBtn) return;
    RECT r{}; GetClientRect(win,&r); width=r.right; height=r.bottom;
    if(!width || !height) return;
    const int d=static_cast<int>(GetDpiForWindow(win));
    const int sx=width*96/653, sy=height*96/442;
    int next=d<sx ? d : sx;
    if(sy<next) next=sy;
    if(next<56) next=56;
    if(next!=scale || !body) { scale=next; fonts(); }
    int w=px(150), h=px(46), x=width-px(24)-w, y=height-px(70);
    bool done=phase==Phase::Done;
    MoveWindow(copyBtn,x,y,w,h,TRUE);
    MoveWindow(startBtn,done ? x-w-px(10) : x,y,w,h,TRUE);
    SetWindowTextW(startBtn,done ? L"Run again" : L"Start test");
    SetWindowTextW(copyBtn,copied ? L"Copied" : L"Copy report");
    ShowWindow(startBtn,working() ? SW_HIDE : SW_SHOWNA);
    ShowWindow(copyBtn,done ? SW_SHOWNA : SW_HIDE);
    RedrawWindow(win,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
}
void paintButton(DRAWITEMSTRUCT* item) {
    RECT r=item->rcItem;
    HDC dc=item->hDC;
    const bool primary=item->CtlID==kCopy || phase!=Phase::Done;
    box(dc,r,bg); box(dc,r,(item->itemState&ODS_SELECTED) ? RGB(113,169,172) :
                      (primary ? mint : grid),px(16));
    wchar_t text[64]{};
    GetWindowTextW(item->hwndItem,text,64);
    line(dc,text,r,bold,primary ? bg : ink,DT_CENTER);
    if(item->itemState&ODS_FOCUS) { InflateRect(&r,-px(5),-px(5)); DrawFocusRect(dc,&r); }
}
bool copy() {
    const auto bytes=(wcslen(summary)+1)*sizeof(*summary);
    HGLOBAL data=GlobalAlloc(GMEM_MOVEABLE,bytes);
    if(!data) return false;
    void* dest=GlobalLock(data);
    if(!dest) { GlobalFree(data); return false; }
    memcpy(dest,summary,bytes);
    GlobalUnlock(data);
    if(!OpenClipboard(win)) { GlobalFree(data); return false; }
    const bool ok=EmptyClipboard() && SetClipboardData(CF_UNICODETEXT,data)!=nullptr;
    CloseClipboard();
    if(!ok) GlobalFree(data);
    return ok;
}
bool completeHid() {
    if(raw.trial.enabled && (pointer.peak!=5 || !pointer.up || pointer.errors || pointer.cancelled ||
       pointer.unresolved || pointer.result.invalid || pointer.result.interrupted || pointer.result.active ||
       hidPad.lifts<5)) return false;
    return raw.verifiedFive(aborted,hidPad.peak,hidPad.active,hidPad.invalid+hidPad.interrupted);
}
void makeSummary() {
    wchar_t rawInfo[900]{},propInfo[200]{},identity[240]{},comparison[1200]{};
    raw.describeLayout(identity,240);
    pointer.describeClock(propInfo,200);
    raw.describe(rawInfo,900);
    raw.trial.describe(comparison,1200);
    const auto& p=pointer.result;
    const int n=swprintf(summary,4800,
        L"TouchPTP Portable 0.6.0 | Foreground dry run | %ls, %u ms\r\n"
        L"Touchscreen interfaces %u, enumeration errors %u. Target %ls.\r\n"
        L"%ls\r\n"
        L"Windows touch (%ls) frames %u, peak %u, all-up transitions %u, cancellations %u.\r\n"
        L"Coalesced frames %u, low-confidence samples %u, other messages %u, unresolved %u, read errors %u.\r\n%ls\r\n"
        L"PTP from Windows touch, reports %u, peak %u, lifts %u, remaining %u, interruptions %u, errors %u.\r\n"
        L"%ls\r\n"
        L"PTP from touchscreen HID, reports %u, peak %u, lifts %u, remaining %u, interruptions %u, errors %u.\r\n"
        L"%lsFive-finger HID and lift check %ls.\r\n"
        L"Memory-only test of contact encoding. No virtual device, rotation, scaling, injection or touch suppression.",
        aborted ? L"interrupted" : L"complete",elapsed,locator.matches,locator.errors,confirmed ? L"unique" : L"unavailable",identity,
        pointer.identity(),pointer.frames,pointer.peak,pointer.up,pointer.cancelled,
        pointer.merged,pointer.lowConfidence,pointer.different,pointer.unresolved,pointer.errors,propInfo,
        p.encoded,p.peak,p.lifts,p.active,p.interrupted,p.invalid,rawInfo,
        hidPad.encoded,hidPad.peak,hidPad.lifts,hidPad.active,hidPad.interrupted,hidPad.invalid,comparison,
        completeHid() ? (raw.trial.enabled ? L"passed in memory for the X1 profile" : L"passed for profile review") :
                        L"inconclusive, review the counts and protocol");
    if(n<0 || n>=4800) wcscpy(summary,L"Report formatting failed. No input data exported.");
}
void finish(bool interrupted) {
    if(!working()) return;
    if(phase==Phase::Observe) {
        ULONGLONG diff=GetTickCount64()-when;
        elapsed=diff>lengthMs ? lengthMs : static_cast<unsigned>(diff);
    }
    phase=Phase::Done;
    aborted=interrupted;
    KillTimer(win,kTick);
    raw.end();
    makeSummary();
    SecureZeroMemory(path,sizeof(path));
    pointer.clearPrivate(); hidPad.resetState();
    layout();
}
void start() {
    if(working() || GetForegroundWindow()!=win) return;
    if(!SetTimer(win,kTick,40,nullptr)) {
        MessageBoxW(win,L"Could not start the timer.",L"TouchPTP",MB_ICONERROR); return;
    }
    pointer=live::TouchTrack{};
    hidPad=live::CheckReport{};
    static_cast<live::RawMeasurements&>(raw)=live::RawMeasurements{};
    SecureZeroMemory(summary,sizeof(summary));
    confirmed=false; locator=live::TouchLookup{};
    phase=Phase::Countdown; copied=copyFailed=aborted=false; elapsed=0;
    when=GetTickCount64()+1000;
    SetFocus(win);
    layout();
}
void tick() {
    if(GetForegroundWindow()!=win) { finish(true); return; }
    const auto t=GetTickCount64();
    if(phase==Phase::Countdown && t>=when) {
        confirmed=locator.locate(path);
        if(phase!=Phase::Countdown) { SecureZeroMemory(path,sizeof(path)); return; }
        if(!confirmed || GetForegroundWindow()!=win) { finish(true); return; }
        raw.begin(win,path,locator.wacomCol01);
        if(phase!=Phase::Countdown) { raw.end(); return; }
        if(!raw.registered || GetForegroundWindow()!=win) { finish(true); return; }
        raw.onFrame=[](const TP_FRAME* in) { hidPad.frame(in,live::time100ns()); };
        when=GetTickCount64();
        phase=Phase::Observe;
    } else if(phase==Phase::Observe) {
        const auto dt=t-when;
        if(dt>=lengthMs) { finish(false); return; }
        elapsed=static_cast<unsigned>(dt);
    }
    InvalidateRect(win,nullptr,FALSE);
}
void draw(HDC dc) {
    box(dc,{0,0,width,height},bg);
    const bool done=phase==Phase::Done;
    const int l=px(24), r=width-l, mid=width/2;
    const int top=px(90), bottom=height-px(152), center=(bottom+top)/2;
    RECT area{l,top,r,bottom};
    line(dc,L"TouchPTP    /    Portable", {l,px(14),r,px(42)},small,mint);
    line(dc,L"Touchscreen dry run",{l,px(39),r,px(80)},heading,ink);
    wchar_t buf[170]{};
    if(working()) swprintf(buf,170,L"%u s remaining",(lengthMs-elapsed+999)/1000);
    else swprintf(buf,170,L"%ls",done ? (aborted ? L"Test interrupted" : L"Test complete") : L"15 seconds");
    line(dc,buf,{mid,px(40),r,px(80)},bold,aborted ? amber : sub,DT_RIGHT);
    box(dc,area,panel,px(24));
    const wchar_t* title=nullptr;
    const wchar_t* note=nullptr;
    const wchar_t* lower=L"No input injection or driver installation.";
    COLORREF tone=ink;
    if(phase==Phase::Ready) {
        title=L"Test one touchscreen";
        note=L"Follow three prompts. No touch positions appear in the report.";
        lower=L"Use direct touch. Keep this window in front.";
    } else if(phase==Phase::Countdown) {
        title=L"Lift all fingers";
        note=L"Start when the first prompt appears.";
    } else if(phase==Phase::Observe) {
        title=elapsed<5000 ? L"Slide one finger" :
              elapsed<10000 ? L"Slide two fingers together" :
              elapsed<13250 ? L"Hold five fingers down" : L"Lift all fingers now";
        note=elapsed<10000 ? L"Move inside this area, then lift completely." :
                                elapsed<13250 ? L"Keep all five down until the lift prompt." :
                                              L"Keep your hand off the screen until the test ends.";
        lower=L"Only this foreground test is active. Lift between steps.";
        int segment=(r-l-px(12))/3;
        for(int i=0;i<3;++i) {
            const int x=l+i*(segment+px(6));
            const int value=static_cast<int>(elapsed)-5000*i;
            RECT rail{x,bottom+px(8),x+segment,bottom+px(12)};
            box(dc,rail,grid);
            if(value>0) {
                rail.right=x+MulDiv(segment,value>5000 ? 5000 : value,5000);
                box(dc,rail,mint);
            }
        }
        swprintf(buf,170,L"%u in contact",pointer.held);
        line(dc,buf,{l,center+px(39),r,center+px(76)},bold,mint,DT_CENTER);
    } else {
        const bool issue=hidPad.invalid || raw.invalid || raw.readErrors || raw.interrupted ||
                         hidPad.interrupted || raw.unknown || raw.cleanupError || pointer.result.invalid ||
                         pointer.errors || pointer.cancelled || pointer.unresolved;
        if(locator.errors) {
            title=L"Could not verify the touchscreen"; tone=amber;
            note=L"Check the metadata report. No input test ran.";
        } else if(locator.attempted && !locator.matches) {
            title=L"No touchscreen identified"; tone=amber;
            note=L"Check ordinary touch and the HID metadata before retrying.";
        } else if(locator.matches>1) {
            title=L"Multiple touchscreens detected"; tone=amber;
            note=L"Disconnect external touchscreens and try again.";
        } else if(confirmed && !raw.started) {
            title=L"Touchscreen test unavailable"; tone=amber;
            note=L"Copy the report to check the layout and setup status.";
        } else if(aborted) {
            title=L"Test interrupted"; tone=amber;
            note=L"Check that one touchscreen is present and keep this window in front.";
        }
        else if(issue) { title=L"Check the report"; tone=amber; note=L"Some input could not be decoded or verified."; }
        else if(raw.trial.enabled) {
            if(completeHid()) {
                title=L"Five-finger hold and lift passed"; tone=mint;
                note=L"Wacom ID correction verified in memory.";
            } else if(!raw.trial.heldAndReleased) {
                title=L"Five-finger hold incomplete"; tone=amber;
                note=L"Hold all five until prompted, then lift before the end.";
            } else {
                title=L"Wacom input needs review"; tone=amber;
                note=L"Copy the report to compare both ID rules.";
            }
        }
        else if(raw.assessed && raw.fit!=TP_FIT::Candidate) {
            title=L"Report layout needs review"; tone=amber;
            note=L"Copy the report to see the routing assessment.";
        } else if(completeHid()) {
            title=L"Five contacts and lift decoded"; tone=mint;
            note=L"The touchpad encoder produced reports in memory.";
        } else if(raw.downFrames && raw.peak<5) {
            title=L"Five-finger check incomplete"; tone=amber;
            note=L"Try five fingers together and lift them all before the end.";
        } else if(raw.downFrames) {
            title=L"Incomplete release test"; tone=amber;
            note=L"Lift all fingers before the timer ends.";
        } else if(pointer.result.down) {
            title=L"Windows touch received"; tone=mint;
            note=L"No raw contacts reached the test. The HID path is unverified.";
        } else { title=L"No contacts received"; tone=amber; note=L"Move the window to the tablet and try again."; }
        lower=copyFailed ? L"Clipboard busy. Try again." :
               copied ? L"Report copied. No touch positions included." : L"No touch positions are copied.";
        swprintf(buf,170,L"Touchpad reports     %u from HID     /     %u from Windows touch",hidPad.encoded,pointer.result.encoded);
        line(dc,buf,{l,center+px(36),r,center+px(70)},small,sub,DT_CENTER);
    }
    line(dc,title,{l+px(8),center-px(50),r-px(8),center-px(6)},heading,tone,DT_CENTER);
    line(dc,note,{l+px(8),center-px(4),r-px(8),center+px(32)},body,sub,DT_CENTER);
    swprintf(buf,170,L"Windows touch     %u frames    /    %u peak",pointer.frames,pointer.peak);
    line(dc,buf,{l,bottom+px(16),mid,bottom+px(62)},small,ink);
    swprintf(buf,170,L"Raw HID     %u frames    /    %u peak",raw.frames,raw.peak);
    line(dc,buf,{mid,bottom+px(16),r,bottom+px(62)},small,ink,DT_RIGHT);
    box(dc,{l,bottom+px(62),r,bottom+px(63)},grid);
    line(dc,lower,{l,height-px(72),working() ? r : r-px(done ? 320 : 165),height-px(20)},small,copyFailed ? amber : sub);
}
LRESULT CALLBACK proc(HWND h,UINT msg,WPARAM wp,LPARAM lp) {
    switch(msg) {
    case WM_CREATE: {
        win=h;
        auto button=[&](UINT id,const wchar_t* text) {
            return CreateWindowExW(0,L"BUTTON",text,WS_CHILD|WS_TABSTOP|BS_OWNERDRAW,0,0,1,1,h,
                reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)),
                reinterpret_cast<CREATESTRUCTW*>(lp)->hInstance,nullptr);
        };
        startBtn=button(kStart,L"Start test"); copyBtn=button(kCopy,L"Copy report");
        if(!startBtn || !copyBtn) return -1;
        layout(); return 0;
    }
    case WM_COMMAND:
        if(lp && HIWORD(wp)==BN_CLICKED) {
            if(LOWORD(wp)==kStart) start();
            else if(LOWORD(wp)==kCopy && phase==Phase::Done) {
                copied=copy(); copyFailed=!copied; layout();
            }
        }
        return 0;
    case WM_KEYDOWN:
        if(wp==VK_ESCAPE && working()) { finish(true); return 0; }
        break;
    case WM_GETMINMAXINFO: {
        auto m=reinterpret_cast<MINMAXINFO*>(lp);
        m->ptMinTrackSize={540,400}; return 0;
    }
    case WM_SIZE:
        if(wp==SIZE_MINIMIZED) finish(true); else layout();
        return 0;
    case WM_DPICHANGED: {
        auto r=reinterpret_cast<RECT*>(lp);
        SetWindowPos(h,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE);
        layout(); return 0;
    }
    case WM_ACTIVATE: if(LOWORD(wp)==WA_INACTIVE) finish(true); break;
    case WM_ACTIVATEAPP: if(!wp) finish(true); break;
    case WM_POWERBROADCAST: if(wp==PBT_APMSUSPEND) finish(true); break;
    case WM_DISPLAYCHANGE: finish(true); break;
    case WM_TIMER: if(wp==kTick && working()) tick(); return 0;
    case WM_POINTERDOWN: case WM_POINTERUPDATE: case WM_POINTERUP: {
        const UINT32 id=GET_POINTERID_WPARAM(wp);
        POINTER_INPUT_TYPE type{};
        if(!GetPointerType(id,&type) || type!=PT_TOUCH) break;
        if(phase==Phase::Observe && GetForegroundWindow()==win && GetTickCount64()-when<lengthMs)
            pointer.read(h,id,path);
        return 0;
    }
    case WM_INPUT:
        if(phase==Phase::Observe && GetForegroundWindow()==win && GetTickCount64()-when<lengthMs &&
           GET_RAWINPUT_CODE_WPARAM(wp)==RIM_INPUT)
            raw.input(reinterpret_cast<HRAWINPUT>(lp));
        break; // Let DefWindowProc clean up foreground raw input.
    case WM_ERASEBKGND: return 1;
    case WM_DRAWITEM: paintButton(reinterpret_cast<DRAWITEMSTRUCT*>(lp)); return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC real=BeginPaint(h,&ps);
        if(width>0 && height>0) {
            HDC dc=CreateCompatibleDC(real);
            HBITMAP image=CreateCompatibleBitmap(real,width,height);
            if(dc && image) {
                auto old=SelectObject(dc,image); draw(dc);
                BitBlt(real,0,0,width,height,dc,0,0,SRCCOPY);
                SelectObject(dc,old);
            } else draw(real);
            if(image) DeleteObject(image);
            if(dc) DeleteDC(dc);
        }
        EndPaint(h,&ps); return 0;
    }
    case WM_DESTROY:
        KillTimer(h,kTick); raw.end(); pointer.clearPrivate(); hidPad.resetState();
        SecureZeroMemory(path,sizeof(path));
        DeleteObject(heading); DeleteObject(body); DeleteObject(small); DeleteObject(bold);
        PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h,msg,wp,lp);
}
} // namespace
int WINAPI WinMain(HINSTANCE inst,HINSTANCE,LPSTR,int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW c{}; c.lpfnWndProc=proc; c.hInstance=inst; c.lpszClassName=L"TouchPTP.PortableDryRun";
    c.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));
    if(!RegisterClassW(&c)) return 1;
    POINT pt{}; GetCursorPos(&pt);
    MONITORINFO mi{}; mi.cbSize=sizeof(mi);
    GetMonitorInfoW(MonitorFromPoint(pt,MONITOR_DEFAULTTONEAREST),&mi);
    RECT work=mi.rcWork;
    const auto dpi=GetDpiForSystem();
    int w=MulDiv(790,dpi,96),h=MulDiv(565,dpi,96);
    const int ww=work.right-work.left,hh=work.bottom-work.top;
    if(w>ww) w=ww;
    if(h>hh) h=hh;
    HWND main=CreateWindowExW(0,c.lpszClassName,L"TouchPTP Portable 0.6.0  |  Foreground dry run",
        WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,work.left+(ww-w)/2,work.top+(hh-h)/2,
        w,h,nullptr,nullptr,inst,nullptr);
    if(!main) return 2;
    ShowWindow(main,SW_SHOW);
    MSG m{};
    while(GetMessageW(&m,nullptr,0,0)>0) {
        if((m.message==WM_KEYDOWN || m.message==WM_KEYUP) && m.wParam==VK_TAB && IsDialogMessageW(main,&m)) continue;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    return 0;
}
