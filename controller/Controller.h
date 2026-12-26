#pragma once
// Shared between the Windows UI and the host test. Only the message thread
// owns the exclusive handle, polls the driver or changes routing.
#include "PanelRotation.h"
PanelRotation rotation;
HANDLE channel=INVALID_HANDLE_VALUE;
SwitchState state;
TP_STATUS report{};
bool notifications=false, timer=false, locked=false, sleeping=false;
DWORD systemError=0;
const wchar_t* notice=nullptr;
bool connected() {return channel!=INVALID_HANDLE_VALUE;}
bool trial() {return state.mode==SwitchState::Mode::Confirm;}
bool flag(ULONG f) {return (report.flags&f)!=0;}
bool available() {return !locked && !sleeping && notifications && timer;}

// Retain the last aggregate snapshot for troubleshooting on disconnection.
void drop(DWORD error) {
    if(connected()) CloseHandle(channel);
    channel=INVALID_HANDLE_VALUE;
    rotation.sent=0;
    systemError=error;
    state.reset();
}
bool command(DWORD code) {
    TP_STATUS next{};
    DWORD n=0;
    if(!DeviceIoControl(channel,code,nullptr,0,&next,sizeof(next),&n,nullptr)) {
        drop(GetLastError()); return false;
    }
    if(n!=sizeof(next) || next.version!=TP_ABI_VERSION) {
        drop(ERROR_REVISION_MISMATCH); return false;
    }
    report=next;
    systemError=0;
    return true;
}
void stop(const wchar_t* why,bool close=false) {
    notice=why;
    if(connected() && state.kernel()) {
        if(!command(IOCTL_TP_DISABLE)) return;
        if(flag(TP_ENABLED)) {drop(ERROR_INVALID_DATA); return;}
    }
    state.direct();
    if(close) drop(0);
}
bool supportsRotation() {return connected() && flag(TP_ROTATION_OK);}
bool syncRotation(bool beforeEnable) {
    if(!supportsRotation() || !available()) return true;
    if(beforeEnable) rotation.observe();
    if(!beforeEnable && (!state.kernel() || rotation.sent==rotation.requested())) return true;
    // Requests only configure orientation. The driver applies the latest
    // request between gestures and never enables routing via this command.
    const auto requested=rotation.requested();
    if(!command(rotation.requestCode())) return false;
    rotation.sent=requested;
    if(state.kernel() && !flag(TP_ENABLED)) {
        state.reset();
        notice=L"Touchpad stopped. Lift all fingers.";
    }
    return true;
}
void observeRotation(bool keepPad) {
    if(!available() || !supportsRotation()) return;
    rotation.observe();
    if(!state.kernel() || rotation.sent==rotation.requested()) return;
    if(keepPad) syncRotation(false);
    else {
        stop(L"Display changed. Direct touch restored.");
        state.reset();
    }
}

void connectDriver() {
    if(!available() || connected()) return;
    notice=nullptr;
    channel=CreateFileW(TP_DEVICE_PATH,GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL,nullptr);
    if(!connected()) {systemError=GetLastError(); return;}
    if(command(IOCTL_TP_STATUS) && flag(TP_ENABLED)) {
        // Never adopt an already running session.
        if(command(IOCTL_TP_DISABLE) && flag(TP_ENABLED)) drop(ERROR_INVALID_DATA);
    }
    if(supportsRotation()) rotation.observe();
}
void flip() {
    if(state.kernel()) {stop(L"Direct touch restored.");return;}
    if(!connected()) {connectDriver();return;}
    notice=nullptr;
    if(!available() || !command(IOCTL_TP_STATUS)) return;
    if(!flag(TP_READY) || flag(TP_CONTACTS)) return;
    if(!syncRotation(true) || !flag(TP_READY) || flag(TP_CONTACTS)) return;
    if(!flag(TP_SEEN) && !flag(TP_MOUSE_OK)) {
        notice=L"Tap the screen once before switching.";
        return;
    }
    // After a touch sample the standard enable request is sufficient.
    // The mouse-only route requires an explicit capability bit.
    if(!command(flag(TP_SEEN) ? IOCTL_TP_ENABLE : IOCTL_TP_ENABLE_MOUSE)) return;
    if(flag(TP_ENABLED)) state.activated(GetTickCount64());
    else notice=L"Could not enable the touchpad.";
}
void poll(bool confirm=false,bool externalClick=false) {
    if(!connected()) return;
    if(state.timedOut(GetTickCount64())) {stop(L"Trial expired. Direct touch restored.");return;}
    if(!command(state.kernel() ? IOCTL_TP_PING : IOCTL_TP_STATUS)) return;
    if(!state.kernel()) return;
    if(!flag(TP_ENABLED)) {
        state.reset();
        notice=L"Touchpad stopped. Lift all fingers.";
        return;
    }
    const auto now=GetTickCount64();
    if(state.timedOut(now)) {stop(L"Trial expired. Direct touch restored.");return;}
    // First confirmation with zero frames needs an independent physical
    // mouse click. Other devices must produce at least one frame.
    if(confirm && trial()) state.confirm(now,report.frames,externalClick && flag(TP_MOUSE_OK));
}

void displayChange(bool keepPad) {
    // A display event never starts routing or extends the first-use trial.
    if(!keepPad) {
        stop(L"Display changed. Direct touch restored.");
        state.reset();
    }
    observeRotation(keepPad);
}
void sessionChange(bool active) {
    locked=!active;
    if(locked) stop(nullptr,true);
    else connectDriver();
}
void powerChange(bool resume) {
    sleeping=!resume;
    // Some machines report resume without first reporting suspend.
    stop(nullptr,true);
    if(resume) connectDriver();
}
