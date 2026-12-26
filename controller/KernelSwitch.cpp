// TouchPTP Portable preview controller for protocol 3. No touch reports enter this program.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winioctl.h>
#include <wtsapi32.h>
#include <shellapi.h>
#include <commctrl.h>
#include <wchar.h>
#include "../driver/TouchPtpIo.h"
#include "SwitchState.h"
#include "Startup.h"
#include "PowerPolicy.h"
#include <dbt.h>

namespace {
constexpr UINT panelTimer=2;
constexpr UINT period=PowerPolicy::heartbeatMs, heartbeat=1;
static_assert(sizeof(TP_STATUS)==24 && TP_ABI_VERSION==3 && period*3<TP_LEASE_MS,
              "Check driver compatibility");
constexpr wchar_t windowClass[]=L"TouchPTPPortable.Controller";
constexpr DWORD style=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX|WS_CLIPCHILDREN;
constexpr int toggleId=101, keepId=102, displaysId=103, minimizeId=104, startupId=105;
constexpr int width=396, height=440;
HWND window, toggle, keep, displays, minimize, startup;
void cacheRotation(unsigned r);
#include "Controller.h"
int dpi=96;
HFONT body, title, caption;
constexpr COLORREF paper=RGB(245,248,251), white=RGB(255,255,255), ink=RGB(23,40,59),
    gray=RGB(71,92,115), teal=RGB(0,104,89), dim=RGB(217,227,236), warn=RGB(148,59,12);


constexpr wchar_t regPath[]=L"Software\\TouchPTPPortable\\Controller";
constexpr UINT trayEvent=WM_APP+4, revealEvent=WM_APP+5;
UINT taskbarCreated;
bool keepPad=true, toTray=true, trayPresent=false, hidden=false;
bool independentClick=false;
bool closing=false, settingsFailed=false, pendingTray=false;
ULONGLONG trayDeadline=0, nextReconnect=0, nextIconTry=0;
int trayState=-1;
HICON icons[3]{};
enum class StartupOp { Read, Enable, Disable };
struct TaskJob {
    StartupOp op=StartupOp::Read;
    HRESULT result=E_PENDING;
    bool enabled=false, known=false;
} job;
HANDLE worker=nullptr;
HRESULT startupError=S_OK;
bool startupKnown=false, startupEnabled=false;

// Controller::timer indicates a working timer facility. The clock may be
// intentionally stopped in direct mode. Keep the handle to preserve tracked
// contacts, including the first sample on tap-only driver configurations.
PowerPolicy::Clock clockState;
bool schedule(UINT desired) {
    if(!timer) return false;
    bool ok=clockState.set(desired,[](UINT ms) -> bool {
        if(!ms) return KillTimer(window,heartbeat)!=FALSE;
        if(ms!=period && SetCoalescableTimer(window,heartbeat,ms,nullptr,
            ms==PowerPolicy::directMs ? 120u : 500u)) return true;
        return SetTimer(window,heartbeat,ms,nullptr)!=0;
    });
    if(!ok) {
        // Treat an unusable timer as a safety failure, and never allow a
        // new session to run without its lease renewal path.
        KillTimer(window,heartbeat);
        clockState.interval=0;
        timer=false;
        stop(L"Timer unavailable. Relaunch the controller.",true);
        InvalidateRect(window,nullptr,FALSE);
    }
    return ok;
}
void syncClock() {
    if(!timer) return;
    schedule(PowerPolicy::choose({state.kernel(),worker!=nullptr,locked || sleeping,
        pendingTray || (!trayPresent && hidden),!connected() || !notifications,
        hidden || IsIconic(window)!=FALSE}));
}
void switchMode() {
    // When the user toggles from the tray, arm the safety timer before
    // sending an enable request, even if the trial is already verified.
    if(!state.kernel() && (!available() || !schedule(period))) return;
    flip();
}
void refreshDirect() {
    if(!available() || closing || state.kernel()) return;
    if(connected()) poll();
    if(!connected()) {
        connectDriver();
        nextReconnect=GetTickCount64()+4000;
    }
}

DWORD readRotation(const wchar_t* name) {
    DWORD value=0,size=sizeof(value);
    if(RegGetValueW(HKEY_CURRENT_USER,regPath,name,RRF_RT_REG_DWORD,nullptr,&value,&size)!=ERROR_SUCCESS)
        return 0;
    return value;
}
void cacheRotation(unsigned r) {
    const DWORD value=r;
    // Best-effort, once per actual change. The in-memory value remains
    // usable if the registry is unavailable.
    RegSetKeyValueW(HKEY_CURRENT_USER,regPath,L"LastPanelRotation",REG_DWORD,&value,sizeof(value));
}
bool readOption(const wchar_t* name,bool fallback) {
    DWORD value=0, size=sizeof(value);
    if(RegGetValueW(HKEY_CURRENT_USER,regPath,name,RRF_RT_REG_DWORD,nullptr,&value,&size)!=ERROR_SUCCESS)
        return fallback;
    return value!=0;
}
void changeOption(const wchar_t* name,bool& value) {
    const DWORD v=value ? 0u : 1u;
    settingsFailed=RegSetKeyValueW(HKEY_CURRENT_USER,regPath,name,REG_DWORD,&v,sizeof(v))!=ERROR_SUCCESS;
    if(!settingsFailed) value=!value;
}

// Do not block the safety heartbeat on the scheduler or on COM startup.
DWORD WINAPI taskJob(void*) {
    const HRESULT init=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    if(FAILED(init)) {job.result=init;return 0;}
    HRESULT change=S_OK;
    if(job.op!=StartupOp::Read) change=PortableStartup::Set(job.op==StartupOp::Enable);
    HRESULT reading=PortableStartup::Query(job.enabled);
    job.known=SUCCEEDED(reading);
    job.result=FAILED(change) ? change : reading;
    if(SUCCEEDED(job.result) && job.op!=StartupOp::Read &&
       job.enabled!=(job.op==StartupOp::Enable)) job.result=E_FAIL;
    CoUninitialize();
    return 0;
}
void startJob(StartupOp op) {
    if(worker || !timer) return;
    job=TaskJob{};job.op=op;
    worker=CreateThread(nullptr,0,taskJob,nullptr,0,nullptr);
    if(!worker) startupError=HRESULT_FROM_WIN32(GetLastError());
}
void finishJob() {
    if(!worker || WaitForSingleObject(worker,0)!=WAIT_OBJECT_0) return;
    CloseHandle(worker);worker=nullptr;
    startupKnown=job.known;
    startupEnabled=job.known && job.enabled;
    startupError=job.result;
    InvalidateRect(startup,nullptr,FALSE);
}
void refreshTray() {
    if(closing || !window) return;
    const int mode=!connected() ? 2 : state.kernel() ? 1 : 0;
    if(trayPresent && trayState==mode) return;
    auto now=GetTickCount64();
    if(!trayPresent && nextIconTry>now) return;
    NOTIFYICONDATAW data{};
    data.cbSize=sizeof(data);
    data.hWnd=window;data.uID=1;data.uCallbackMessage=trayEvent;
    data.uFlags=NIF_ICON|NIF_MESSAGE|NIF_TIP|NIF_SHOWTIP;
    data.hIcon=icons[mode];
    lstrcpynW(data.szTip,mode==2 ? L"TouchPTP Portable - Disconnected" :
        mode==1 ? L"TouchPTP Portable - Touchpad on" : L"TouchPTP Portable - Direct touch",128);
    bool ok=trayPresent && Shell_NotifyIconW(NIM_MODIFY,&data);
    if(!ok) {
        ok=Shell_NotifyIconW(NIM_ADD,&data)!=FALSE;
        if(!ok) ok=Shell_NotifyIconW(NIM_MODIFY,&data)!=FALSE;
        if(ok) {
            data.uVersion=NOTIFYICON_VERSION_4;
            if(!Shell_NotifyIconW(NIM_SETVERSION,&data)) {
                Shell_NotifyIconW(NIM_DELETE,&data);
                ok=false;
            }
        }
    }
    trayState=ok ? mode : -1;
    trayPresent=ok;
    nextIconTry=now+1600;
}
void removeTray() {
    NOTIFYICONDATAW data{};
    data.cbSize=sizeof(data);data.hWnd=window;data.uID=1;
    Shell_NotifyIconW(NIM_DELETE,&data);trayPresent=false;
}
void update();
void bringBack(bool focus=true) {
    hidden=pendingTray=false;
    refreshDirect();
    update();
    ShowWindow(window,IsIconic(window) ? SW_RESTORE : focus ? SW_SHOW : SW_SHOWNOACTIVATE);
    RECT r{};
    GetWindowRect(window,&r);
    MONITORINFO m{};m.cbSize=sizeof(m);
    if(GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&m)) {
        RECT a=m.rcWork;
        int x=r.left,y=r.top,w=r.right-x,h=r.bottom-y;
        if(x+w>a.right) x=a.right-w;
        if(y+h>a.bottom) y=a.bottom-h;
        if(x<a.left) x=a.left;
        if(y<a.top) y=a.top;
        if(x!=r.left || y!=r.top)
            SetWindowPos(window,nullptr,x,y,0,0,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOSIZE);
    }
    if(focus) {SetForegroundWindow(window);SetFocus(toggle);}
    InvalidateRect(window,nullptr,FALSE);
}
void minimizeWindow() {
    refreshTray();
    if(toTray && trayPresent) {
        hidden=true;
        ShowWindow(window,SW_HIDE);
    } else ShowWindow(window,SW_SHOWMINNOACTIVE);
    syncClock();
}
int px(int n) {return MulDiv(n,dpi,96);}
RECT area(int left,int top,int right,int bottom) {
    return {px(left),px(top),px(right),px(bottom)};
}
void makeFonts(int value) {
    dpi=value;
    auto font=[](HFONT& dest,int size,int weight) {
        if(dest) DeleteObject(dest);
        dest=CreateFontW(-px(size),0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
    };
    font(body,15,FW_NORMAL); font(title,18,FW_SEMIBOLD); font(caption,13,FW_MEDIUM);
}
void box(HDC dc,RECT r,COLORREF color,int corner=0) {
    HGDIOBJ brush=SelectObject(dc,GetStockObject(DC_BRUSH));
    HGDIOBJ pen=SelectObject(dc,GetStockObject(NULL_PEN));
    SetDCBrushColor(dc,color);
    if(corner) RoundRect(dc,r.left,r.top,r.right+1,r.bottom+1,px(corner),px(corner));
    else FillRect(dc,&r,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    SelectObject(dc,pen); SelectObject(dc,brush);
}
void text(HDC dc,RECT r,const wchar_t* line,HFONT font,COLORREF color,UINT align=DT_LEFT) {
    auto before=SelectObject(dc,font);
    SetBkMode(dc,TRANSPARENT); SetTextColor(dc,color);
    DrawTextW(dc,line,-1,&r,DT_SINGLELINE|DT_NOPREFIX|DT_VCENTER|DT_END_ELLIPSIS|align);
    SelectObject(dc,before);
}
const wchar_t* action() {
    if(!available()) return L"Switch unavailable";
    if(!connected()) return L"Retry connection";
    return state.kernel() ? L"Touchpad on" : L"Touchpad off";
}
void drawButton(const DRAWITEMSTRUCT& d) {
    HDC dc=d.hDC;
    RECT r=d.rcItem;
    bool down=(d.itemState&ODS_SELECTED)!=0, disabled=(d.itemState&ODS_DISABLED)!=0;
    box(dc,r,paper);
    if(d.CtlID==toggleId) {
        bool on=state.kernel();
        box(dc,r,down ? dim : on ? RGB(215,244,235) : white,18);
        text(dc,{px(16),0,r.right-px(75),r.bottom},action(),title,on ? teal : disabled ? gray : ink);
        if(connected()) {
            int right=r.right-px(15), y=r.bottom/2;
            box(dc,{right-px(56),y-px(16),right,y+px(16)},on ? teal : gray,32);
            int x=right-px(on ? 16 : 40);
            box(dc,{x-px(11),y-px(11),x+px(11),y+px(11)},white,22);
        } else if(!disabled) {
            text(dc,{r.right-px(65),0,r.right-px(6),r.bottom},L"\u2192",title,teal,DT_CENTER);
        }
    } else if(d.CtlID==keepId) {
        box(dc,r,disabled ? dim : down ? ink : teal,14);
        wchar_t label[64]{};
        swprintf(label,64,L"Keep on     %d s",state.seconds(GetTickCount64()));
        text(dc,r,label,title,disabled ? gray : white,DT_CENTER);
    } else {
        bool isStartup=d.CtlID==startupId;
        bool on=d.CtlID==displaysId ? keepPad : d.CtlID==minimizeId ? toTray : startupEnabled;
        const wchar_t* name=d.CtlID==displaysId ? L"Keep pad on when displays change" :
            d.CtlID==minimizeId ? L"Minimize to system tray" :
            worker ? L"Checking sign-in settings..." : !startupKnown ? L"Retry sign-in setup" :
            L"Start in tray at sign-in";
        box(dc,r,down ? dim : white);
        text(dc,{px(14),0,r.right-px(66),r.bottom},name,body,disabled ? gray : ink);
        if(isStartup && !startupKnown && !worker) {
            text(dc,{r.right-px(50),0,r.right-px(10),r.bottom},L"\u21bb",title,teal,DT_CENTER);
        } else {
            int right=r.right-px(13), y=r.bottom/2;
            box(dc,{right-px(42),y-px(11),right,y+px(11)},disabled ? dim : on ? teal : gray,22);
            int x=right-px(on ? 11 : 31);
            box(dc,{x-px(8),y-px(8),x+px(8),y+px(8)},white,16);
        }
    }
    if((d.itemState&ODS_FOCUS) && !(d.itemState&ODS_NOFOCUSRECT)) {
        InflateRect(&r,-px(5),-px(5)); DrawFocusRect(dc,&r);
    }
}
void paint(HDC dc) {
    box(dc,area(0,0,width,height),paper);
    const wchar_t* first=nullptr;
    const wchar_t* second=nullptr;
    wchar_t error[80]{};
    if(!notifications || !timer) {
        first=L"Safety notifications unavailable.";
        second=L"Relaunch after signing in.";
    } else if(!available()) {
        first=L"Controller paused.";
        second=L"Return to the local desktop.";
    } else if(!connected()) {
        switch(systemError) {
        case ERROR_FILE_NOT_FOUND:case ERROR_PATH_NOT_FOUND:first=L"TouchPTP Portable driver not found.";break;
        case ERROR_ACCESS_DENIED:first=L"Access denied. Check the local session.";break;
        case ERROR_SHARING_VIOLATION:case ERROR_BUSY:first=L"Close the other touchpad controller.";break;
        case ERROR_REVISION_MISMATCH:first=L"The driver needs protocol version 3.";break;
        default:first=L"Controller disconnected.";break;
        }
        swprintf(error,80,L"Win32 %lu    \u00b7    No live driver data",systemError);
        second=error;
    } else if(trial()) {
        first=report.frames ? L"If the pointer moves, click Keep on." :
            flag(TP_MOUSE_OK) ? L"Try the pad or confirm with your mouse." :
            L"Slide a finger to test pointer movement.";
    } else if(state.kernel()) {
        first=L"Use the whole screen as a touchpad.";
        second=L"Minimize to work. Close to restore touch.";
    } else {
        if(!flag(TP_POWERED)) first=L"Waiting for the touchscreen to wake.";
        else if(!flag(TP_LAYOUT_OK)) first=L"Unsupported touchscreen layout.";
        else if(!flag(TP_OUTPUT_OK)) first=L"Waiting for Windows touchpad mode.";
        else if(!flag(TP_READY)) first=L"The driver is not ready.";
        else if(flag(TP_CONTACTS)) first=L"Lift all fingers before switching.";
        else if(!flag(TP_SEEN) && !flag(TP_MOUSE_OK)) first=L"Tap the screen once before switching.";
        else first=L"Ready. Click or tap the switch to enable.";
        second=notice ? notice : L"Direct touch is active.";
    }
    text(dc,area(12,76,width-12,101),first,body,connected() ? ink : warn,DT_CENTER);
    if(second) text(dc,area(12,102,width-12,133),second,body,gray,DT_CENTER);
    text(dc,area(18,158,width-18,181),L"PREFERENCES",caption,teal);
    wchar_t taskStatus[108]{};
    const wchar_t* hint=L"Sign-in starts the app in direct touch mode.";
    bool issue=false;
    if(settingsFailed) {hint=L"Could not save your preference.";issue=true;}
    else if(!worker && FAILED(startupError)) {
        swprintf(taskStatus,108,L"Sign-in setup   0x%08lX   \u00b7   See README",static_cast<DWORD>(startupError));
        hint=startupError==E_ACCESSDENIED ? L"Sign-in requires a protected install and admin access." : taskStatus;
        issue=true;
    }
    text(dc,area(18,317,width-18,340),hint,caption,issue ? warn : gray);
    text(dc,area(18,348,width-18,376),L"To exit, hold five fingers for 1.2 s, then lift.",body,ink);
    box(dc,area(0,387,width,height),RGB(231,239,246));
    wchar_t line[120]{};
    if(report.version==TP_ABI_VERSION) {
        swprintf(line,120,L"%lsFlags  0x%02lX      NTSTATUS  0x%08lX",
            connected() ? L"" : L"Last    ",report.flags,report.error);
        text(dc,area(18,390,width-18,412),line,caption,report.error ? warn : gray);
        swprintf(line,120,L"Reads  %lu       Frames  %llu",report.reads,report.frames);
        text(dc,area(18,412,width-18,434),line,caption,gray);
        text(dc,area(width-106,412,width-18,434),flag(TP_SQUARE_OK) ? L"Square PTP" : L"Legacy",caption,teal,DT_RIGHT);
    } else {
        text(dc,area(18,390,width-18,434),L"Waiting for the driver",caption,gray);
    }
}
void update() {
    static const wchar_t* last=nullptr;
    auto name=action();
    if(last!=name) {
        SetWindowTextW(toggle,name);
        InvalidateRect(toggle,nullptr,FALSE);
        last=name;
    }
    refreshTray();
    syncClock();
    EnableWindow(toggle,available());
    EnableWindow(startup,!worker && available());
    EnableWindow(displays,available());
    EnableWindow(minimize,available());
    EnableWindow(keep,trial() && (report.frames>0 || flag(TP_MOUSE_OK)));
    ShowWindow(keep,trial() ? SW_SHOWNA : SW_HIDE);
    if(trial()) InvalidateRect(keep,nullptr,FALSE);
    InvalidateRect(window,nullptr,FALSE);
}
void layout(const RECT* suggestion=nullptr) {
    RECT frame=area(0,0,width,height);
    AdjustWindowRectExForDpi(&frame,style,FALSE,0,dpi);
    SetWindowPos(window,nullptr,suggestion ? suggestion->left : 0,suggestion ? suggestion->top : 0,
        frame.right-frame.left,frame.bottom-frame.top,
        SWP_NOZORDER|SWP_NOACTIVATE|(suggestion ? 0u : SWP_NOMOVE));
    MoveWindow(toggle,px(16),px(15),px(width-32),px(56),TRUE);
    MoveWindow(keep,px(16),px(105),px(width-32),px(46),TRUE);
    MoveWindow(displays,px(16),px(185),px(width-32),px(42),TRUE);
    MoveWindow(minimize,px(16),px(228),px(width-32),px(42),TRUE);
    MoveWindow(startup,px(16),px(271),px(width-32),px(42),TRUE);
    update();
}

constexpr UINT rotationFirst=10,rotationLast=rotationFirst+4;
void addRotationMenu(HMENU items) {
    if(!supportsRotation() || !available()) return;
    HMENU choices=CreatePopupMenu();
    if(!choices) return;
    wchar_t automatic[64]{};
    const wchar_t* source=rotation.observing ? L"panel" :
        rotation.remembered ? L"last panel" : L"native";
    swprintf(automatic,64,L"Auto (%ls %u\u00b0)",source,90u*(rotation.automatic()-1));
    const wchar_t* labels[]={automatic,L"0\u00b0 (native)",L"90\u00b0 clockwise",
                              L"180\u00b0",L"270\u00b0 clockwise"};
    for(unsigned i=0;i<5;++i) {
        if(!AppendMenuW(choices,MF_STRING,rotationFirst+i,labels[i])) {
            DestroyMenu(choices);return;
        }
    }
    CheckMenuRadioItem(choices,rotationFirst,rotationLast,rotationFirst+rotation.preference,MF_BYCOMMAND);
    if(!AppendMenuW(items,MF_POPUP,reinterpret_cast<UINT_PTR>(choices),L"Screen rotation for pad"))
        DestroyMenu(choices);
}
void setRotationPreference(UINT choice) {
    if(!supportsRotation() || !available() || choice<rotationFirst || choice>rotationLast) return;
    const DWORD value=choice-rotationFirst;
    settingsFailed=RegSetKeyValueW(HKEY_CURRENT_USER,regPath,L"RotationMode",
                                   REG_DWORD,&value,sizeof(value))!=ERROR_SUCCESS;
    // A read-only profile can still use a temporary manual override.
    rotation.preference=value;
    rotation.observe();
    syncRotation(false);
    update();
}

void fromTray(bool menu,POINT pt) {
    if(!menu) {bringBack();return;}
    refreshDirect();refreshTray();syncClock();
    if(pt.x==-1 && pt.y==-1) GetCursorPos(&pt);
    HMENU items=CreatePopupMenu();
    if(!items) {bringBack();return;}
    AppendMenuW(items,MF_STRING,1,L"Open TouchPTP Portable");
    AppendMenuW(items,MF_STRING|(available() ? MF_ENABLED : MF_GRAYED),2,
        !connected() ? L"Retry connection" : state.kernel() ? L"Use direct touch" : L"Use touchpad");
    addRotationMenu(items);
    AppendMenuW(items,MF_SEPARATOR,0,nullptr);
    AppendMenuW(items,MF_STRING,3,L"Exit and restore touch");
    SetMenuDefaultItem(items,1,FALSE);
    SetForegroundWindow(window);
    // Keep the command tied to the state shown when the menu opened.
    const bool wasOn=state.kernel(), hadConnection=connected();
    const UINT choice=TrackPopupMenuEx(items,TPM_RETURNCMD|TPM_RIGHTBUTTON|TPM_NONOTIFY|
        TPM_RIGHTALIGN|TPM_BOTTOMALIGN,pt.x,pt.y,window,nullptr);
    DestroyMenu(items);
    PostMessageW(window,WM_NULL,0,0);
    if(choice==1) bringBack();
    else if(choice==2 && available() && wasOn==state.kernel() && hadConnection==connected()) {
        switchMode();
        if(trial() || (!wasOn && !state.kernel())) bringBack();
        update();
    } else if(choice>=rotationFirst && choice<=rotationLast && !closing) setRotationPreference(choice);
    else if(choice==3) PostMessageW(window,WM_CLOSE,0,0);
}
void tick() {
    // KillTimer does not discard already queued messages.
    if(!clockState.interval) return;
    const auto now=GetTickCount64();
    const auto old=report;
    const bool live=connected(), enabled=state.kernel(), busy=worker!=nullptr, ready=available();
    const auto error=systemError;
    finishJob();
    if(closing) {if(!worker) DestroyWindow(window); return;}
    if(!notifications && now>=nextReconnect)
        notifications=WTSRegisterSessionNotification(window,NOTIFY_FOR_THIS_SESSION)!=FALSE;
    if(!connected() && now>=nextReconnect) {
        nextReconnect=now+4000;
        connectDriver();
    } else if(connected() && (state.kernel() || (!hidden && !IsIconic(window)))) {
        poll();
    }
    refreshTray();
    if(pendingTray && trayPresent) {hidden=true;pendingTray=false;}
    if((hidden || pendingTray) && !trayPresent && now>=trayDeadline) bringBack(false);
    syncClock();
    const bool changed=trial() || busy!=(worker!=nullptr) || live!=connected() ||
        enabled!=state.kernel() || ready!=available() || error!=systemError ||
        old.flags!=report.flags || old.error!=report.error || old.reads!=report.reads ||
        old.frames!=report.frames || old.version!=report.version;
    if(changed && !hidden && !pendingTray && !IsIconic(window)) update();
}

// Read the input source on the actual button message, before the button
// sends its nested BN_CLICKED notification. Never record coordinates.
LRESULT CALLBACK confirmSource(HWND h,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR) {
    if(msg==WM_NCDESTROY) RemoveWindowSubclass(h,confirmSource,id);
    if(msg!=WM_LBUTTONUP) return DefSubclassProc(h,msg,wp,lp);
    INPUT_MESSAGE_SOURCE source{};
    independentClick=GetCurrentInputMessageSource(&source) && source.originId==IMO_HARDWARE &&
        (source.deviceType==IMDT_MOUSE || source.deviceType==IMDT_TOUCHPAD);
    LRESULT result=DefSubclassProc(h,msg,wp,lp);
    independentClick=false;
    return result;
}
LRESULT CALLBACK procedure(HWND h,UINT msg,WPARAM wp,LPARAM lp) {
    if(closing && (msg==revealEvent || msg==trayEvent || msg==WM_COMMAND)) return 0;
    if(taskbarCreated && msg==taskbarCreated) {
        trayPresent=false;nextIconTry=0;
        trayDeadline=GetTickCount64()+8000;
        refreshTray();syncClock();return 0;
    }
    switch(msg) {
    case WM_CREATE: {
        window=h;
        auto button=[&](int id,const wchar_t* name) {
            return CreateWindowExW(0,L"BUTTON",name,WS_CHILD|WS_TABSTOP|BS_OWNERDRAW,
                0,0,1,1,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                reinterpret_cast<LPCREATESTRUCTW>(lp)->hInstance,nullptr);
        };
        toggle=button(toggleId,L"Touchpad off");
        keep=button(keepId,L"Keep on");
        displays=button(displaysId,L"Keep pad on when displays change");
        minimize=button(minimizeId,L"Minimize to system tray");
        startup=button(startupId,L"Start in tray at sign-in");
        if(!toggle || !keep || !displays || !minimize || !startup) return -1;
        if(!SetWindowSubclass(keep,confirmSource,1,0)) return -1;
        ShowWindow(toggle,SW_SHOWNA);ShowWindow(displays,SW_SHOWNA);
        ShowWindow(minimize,SW_SHOWNA);ShowWindow(startup,SW_SHOWNA);
        makeFonts(static_cast<int>(GetDpiForWindow(h)));
        return 0;
    }
    case WM_COMMAND: {
        if(HIWORD(wp)!=BN_CLICKED || !available()) return 0;
        const HWND button=reinterpret_cast<HWND>(lp);
        if(button==toggle && LOWORD(wp)==toggleId) switchMode();
        else if(button==keep && LOWORD(wp)==keepId && trial()) poll(true,independentClick);
        else if(button==displays && LOWORD(wp)==displaysId)
            changeOption(L"KeepOnDisplayChange",keepPad);
        else if(button==minimize && LOWORD(wp)==minimizeId)
            changeOption(L"MinimizeToTray",toTray);
        else if(button==startup && LOWORD(wp)==startupId && !worker)
            startJob(!startupKnown ? StartupOp::Read :
                startupEnabled ? StartupOp::Disable : StartupOp::Enable);
        if(button==displays || button==minimize || button==startup) InvalidateRect(button,nullptr,FALSE);
        update();return 0;
    }
    case WM_SIZE:
        if(h==window && timer && !closing) {
            if(wp!=SIZE_MINIMIZED && !hidden) {refreshDirect();update();}
            syncClock();
        }
        break;
    case WM_DEVICECHANGE:
        if(wp==DBT_DEVNODES_CHANGED && timer && !closing) {
            if(!state.kernel()) {refreshDirect();update();}
            if(available() && supportsRotation()) SetTimer(h,panelTimer,500,nullptr);
        }
        break;
    case WM_SETTINGCHANGE:
        // A 180-degree change can preserve the desktop dimensions. Also
        // allow a hot-plug topology to settle before the final observation.
        if(!closing && available() && supportsRotation()) SetTimer(h,panelTimer,500,nullptr);
        break;
    case WM_TIMER:
        if(wp==heartbeat) tick();
        else if(wp==panelTimer) {
            KillTimer(h,panelTimer);
            if(!closing && available() && supportsRotation()) {
                observeRotation(keepPad);
                update();
            }
        }
        return 0;
    case WM_SYSCOMMAND:
        if((wp&0xfff0)==SC_MINIMIZE && toTray && timer) {
            minimizeWindow();return 0;
        }
        break;
    case revealEvent:
        bringBack();update();return 0;
    case trayEvent:
        if(HIWORD(lp)==1 && !closing) {
            if(LOWORD(lp)==NIN_SELECT || LOWORD(lp)==NIN_KEYSELECT) {
                fromTray(false,{});update();
            } else if(LOWORD(lp)==WM_CONTEXTMENU)
                fromTray(true,{static_cast<short>(LOWORD(wp)),static_cast<short>(HIWORD(wp))});
        }
        return 0;
    case WM_DPICHANGED:
        makeFonts(LOWORD(wp));layout(reinterpret_cast<RECT*>(lp));return 0;
    case WM_WTSSESSION_CHANGE:
        if(wp==WTS_SESSION_LOCK || wp==WTS_SESSION_LOGOFF || wp==WTS_CONSOLE_DISCONNECT ||
           wp==WTS_REMOTE_CONNECT) sessionChange(false);
        else if(wp==WTS_SESSION_UNLOCK || wp==WTS_CONSOLE_CONNECT) sessionChange(true);
        update();return 0;
    case WM_DISPLAYCHANGE:
        displayChange(keepPad);
        if(!closing && available() && supportsRotation()) SetTimer(h,panelTimer,500,nullptr);
        if(IsWindowVisible(h) && !IsIconic(h)) bringBack(false);
        update();return 0;
    case WM_POWERBROADCAST:
        if(wp==PBT_APMSUSPEND) powerChange(false);
        else if(wp==PBT_APMRESUMEAUTOMATIC || wp==PBT_APMRESUMESUSPEND ||
                wp==PBT_APMRESUMECRITICAL) powerChange(true);
        update();return TRUE;
    case WM_QUERYENDSESSION: sessionChange(false);update();return TRUE;
    case WM_ENDSESSION: if(!wp) {sessionChange(true);update();} return 0;
    case WM_DRAWITEM:
        if(wp && lp) {drawButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));return TRUE;}
        break;
    case WM_ERASEBKGND:return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc=BeginPaint(h,&ps);
        HDC mem=CreateCompatibleDC(dc);
        HBITMAP buffer=CreateCompatibleBitmap(dc,px(width),px(height));
        if(mem && buffer) {
            auto old=SelectObject(mem,buffer);
            paint(mem);
            BitBlt(dc,0,0,px(width),px(height),mem,0,0,SRCCOPY);
            SelectObject(mem,old);
        } else paint(dc);
        if(buffer) DeleteObject(buffer);
        if(mem) DeleteDC(mem);
        EndPaint(h,&ps);return 0;
    }
    case WM_CLOSE:
        if(worker && job.op!=StartupOp::Read && !closing) {
            stop(L"Finishing the sign-in setting...");
            closing=true;
            EnableWindow(h,FALSE);
            if(!hidden) InvalidateRect(h,nullptr,FALSE);
            return 0;
        }
        DestroyWindow(h);return 0;
    case WM_DESTROY:
        closing=true;
        KillTimer(h,panelTimer);
        if(clockState.interval) KillTimer(h,heartbeat);
        clockState.interval=0;timer=false;
        if(notifications) WTSUnRegisterSessionNotification(h);
        stop(nullptr,true);
        removeTray();
        DeleteObject(caption);DeleteObject(title);DeleteObject(body);
        PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(h,msg,wp,lp);
}
} // namespace

int WINAPI WinMain(HINSTANCE instance,HINSTANCE,LPSTR args,int) {
    INITCOMMONCONTROLSEX init{sizeof(init),ICC_STANDARD_CLASSES};
    if(!InitCommonControlsEx(&init)) return 1;
    const bool atLogon=args && lstrcmpiA(args,"--tray")==0;
    // Keep repeated launches in this interactive session on one controller.
    HANDLE singleton=CreateMutexW(nullptr,FALSE,L"Local\\TouchPTPPortable.Controller");
    if(!singleton) return 1;
    if(GetLastError()==ERROR_ALREADY_EXISTS) {
        if(!atLogon) {
            HWND existing=FindWindowW(windowClass,nullptr);
            if(existing) {DWORD pid=0;GetWindowThreadProcessId(existing,&pid);if(pid) AllowSetForegroundWindow(pid);PostMessageW(existing,revealEvent,0,0);}
        }
        CloseHandle(singleton);return 0;
    }
    for(int i=0;i<3;++i) {
        icons[i]=static_cast<HICON>(LoadImageW(instance,MAKEINTRESOURCEW(11+i),IMAGE_ICON,
            GetSystemMetrics(SM_CXSMICON),GetSystemMetrics(SM_CYSMICON),LR_SHARED));
        if(!icons[i]) icons[i]=LoadIconW(nullptr,MAKEINTRESOURCEW(32512));
    }
    WNDCLASSW cls{};
    cls.hInstance=instance;cls.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(11));
    cls.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));
    cls.lpfnWndProc=procedure;cls.lpszClassName=windowClass;
    if(!RegisterClassW(&cls)) return 1;
    rotation.restore(readRotation(L"RotationMode"),readRotation(L"LastPanelRotation"));
    keepPad=readOption(L"KeepOnDisplayChange",true);
    toTray=readOption(L"MinimizeToTray",true);
    if(!CreateWindowExW(0,windowClass,L"TouchPTP Portable   \u00b7   0.6.0",style,
            CW_USEDEFAULT,CW_USEDEFAULT,width,height,nullptr,nullptr,instance,nullptr)) return 2;
    taskbarCreated=RegisterWindowMessageW(L"TaskbarCreated");
    if(taskbarCreated) ChangeWindowMessageFilterEx(window,taskbarCreated,MSGFLT_ALLOW,nullptr);
    // Explorer can run below the controller. This private callback only opens
    // the UI or a user-selected menu. Never change the WM_COMMAND filter.
    ChangeWindowMessageFilterEx(window,trayEvent,MSGFLT_ALLOW,nullptr);
    notifications=WTSRegisterSessionNotification(window,NOTIFY_FOR_THIS_SESSION)!=FALSE;
    timer=true;
    schedule(period);
    connectDriver();
    startJob(StartupOp::Read);
    layout();
    if(atLogon && timer) {
        trayDeadline=GetTickCount64()+10000;
        pendingTray=!trayPresent;hidden=trayPresent;
    } else bringBack(false);
    syncClock();
    MSG msg{};
    while(GetMessageW(&msg,nullptr,0,0)>0) {
        if(msg.message==WM_KEYDOWN && msg.wParam==VK_ESCAPE && state.kernel()) {
            stop(L"Direct touch restored.");update();continue;
        }
        if(msg.message==WM_KEYDOWN && msg.wParam==VK_TAB && IsDialogMessageW(window,&msg)) continue;
        TranslateMessage(&msg);DispatchMessageW(&msg);
    }
    if(connected()) stop(nullptr,true);
    CloseHandle(singleton);
    return 0;
}
