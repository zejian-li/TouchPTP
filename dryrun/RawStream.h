#pragma once
// Foreground-only touchscreen live check. The caller still passes WM_INPUT to
// DefWindowProc for cleanup. Only the exact SetupDi target is decoded.
// The HID handle has zero access and is used only to fetch metadata.
// https://learn.microsoft.com/windows/win32/api/winuser/ns-winuser-rawhid
#include <stddef.h>
#include "../driver/TouchFrame.h"
#include "../hid/TouchParser.h"
#include "../preflight/Assessment.h"
#include "IdComparison.h"

namespace live {
struct RawMeasurements {
    unsigned frames=0, peak=0, invalid=0, partials=0;
    unsigned downFrames=0, liftFrames=0, settled=0;
    unsigned ignored=0, unknown=0, readErrors=0, interrupted=0;
    bool started=false;
    unsigned lowConfidence=0;
    USHORT reportBytes=0, slots=0;
    UCHAR reportId=0,scanBits=0;
    bool declaredClock=false;
    bool attributes=false, assessed=false;
    USHORT vid=0,pid=0;
    ULONGLONG layoutTag=0;
    TP_FIT fit=TP_FIT::Unsupported;
    TrialStats trial{};
    bool verifiedFive(bool interruptedRun,unsigned virtualPeak,unsigned remaining,unsigned errors) const {
        return !interruptedRun && started && assessed && fit==TP_FIT::Candidate &&
               (!trial.enabled || (trial.confirmed() && peak==5 && !ignored)) &&
               peak>=5 && virtualPeak==5 && settled && !remaining && !errors &&
               !interrupted && !invalid && !readErrors && !unknown && !cleanupError;
    }
    void describeLayout(wchar_t* dest,size_t capacity) const {
        if(!dest || !capacity) return;
        wchar_t label[64]=L"VID/PID unavailable";
        if(attributes) swprintf(label,64,L"VID %04X, PID %04X",unsigned(vid),unsigned(pid));
        const int n=trial.enabled ?
            swprintf(dest,capacity,L"%ls. Layout tag v1 = %016llX. Declared ID range 0..1. X1 profile, 16-bit ID correction. In-memory test only.",
                     label,static_cast<unsigned long long>(layoutTag)) : assessed ?
            swprintf(dest,capacity,L"%ls. Layout tag v1 = %016llX. Routing assessment = %ls.",
                     label,static_cast<unsigned long long>(layoutTag),assessment::fitText(fit)) :
            swprintf(dest,capacity,L"%ls. Layout unavailable.",label);
        if(n<0 || static_cast<size_t>(n)>=capacity) dest[0]=0;
    }
    DWORD setupError=0, cleanupError=0;
    TP_LAYOUT_ERROR layoutError=TpLayoutOK;
    // Keep only the longest uninterrupted scan interval. Differences allow
    // startup offsets to cancel. A wrap, reset or long pause starts a new span.
    LONGLONG frequency=0, bestDuration=0;
    ULONG bestDelta=0;
    unsigned bestSteps=0;
};

struct RawStream : RawMeasurements {
    bool registered=false;
    // Install after begin(). This synchronous consumer must not retain
    // the stack frame or re-enter input(), begin() or end().
    void (*onFrame)(const TP_FRAME*)=nullptr;
    RawStream()=default;
    RawStream(const RawStream&)=delete;
    RawStream& operator=(const RawStream&)=delete;
    ~RawStream() { end(); }

    void begin(HWND hwnd, const wchar_t* targetPath,bool wacomCol01=false) {
        end();
        static_cast<RawMeasurements&>(*this)=RawMeasurements{};
        if(!hwnd || !targetPath || !*targetPath || wcslen(targetPath)>=pathChars) {
            setupError=ERROR_NOT_FOUND;
            return;
        }
        memcpy(path,targetPath,(wcslen(targetPath)+1)*sizeof(*path));
        if(!metadata()) return;
        assessed=true;
        layoutTag=TpLayoutTag(parser);
        if(wacomCol01 && attributes) {
            strict=parser;
            trial.enabled=TpWacomTrial(parser,vid,pid);
            if(!trial.enabled) SecureZeroMemory(&strict,sizeof(strict));
        }
        fit=TpProtocolFit(parser);
        reportId=parser.reportId;
        reportBytes=parser.reportBytes;
        slots=parser.slots;
        scanBits=parser.scanBits;
        declaredClock=parser.useSensorTime!=0;
        LARGE_INTEGER hz{};
        if(QueryPerformanceFrequency(&hz)) frequency=hz.QuadPart;
        RAWINPUTDEVICE request{0x0d,0x04,0,hwnd};
        if(!RegisterRawInputDevices(&request,1,sizeof(request))) {
            setupError=GetLastError();
            releaseMetadata();
            return;
        }
        registered=started=true;
    }

    void input(HRAWINPUT data) {
        if(!registered || !data) return;
        RAWINPUTHEADER header{};
        UINT size=sizeof(header);
        if(GetRawInputData(data,RID_HEADER,&header,&size,sizeof(header))!=sizeof(header)) {
            ++readErrors; breakSequence(); return;
        }
        if(header.dwType!=RIM_TYPEHID || GET_RAWINPUT_CODE_WPARAM(header.wParam)!=RIM_INPUT)
            return;
        // Check the source before requesting its payload, including when a
        // new device has been assigned a previously observed handle.
        alignas(DWORD) wchar_t name[pathChars+1]{};
        UINT chars=pathChars;
        const UINT got=header.hDevice ?
            GetRawInputDeviceInfoW(header.hDevice,RIDI_DEVICENAME,name,&chars) : 0;
        if(!got || got>pathChars) { ++unknown; breakSequence(); return; }
        if(_wcsicmp(name,path)) { ++ignored; return; }
        // Never join contacts across device lifetimes. A new handle
        // requires a fresh run and a new unique-interface check.
        if(source && source!=header.hDevice) { ++unknown; breakSequence(); return; }
        if(!source) {
            breakSequence();
            source=header.hDevice;
        }
        constexpr UINT offset=offsetof(RAWINPUT,data)+offsetof(RAWHID,bRawData);
        if(header.dwSize<offset || header.dwSize>65536u) {
            ++readErrors; breakSequence(); return;
        }
        // Normal reports fit on the stack. Allow larger batches with a
        // bounded allocation. Never keep raw input in the object's state.
        alignas(RAWINPUT) BYTE local[2048];
        BYTE* bytes=header.dwSize<=sizeof(local) ? local :
                    static_cast<BYTE*>(malloc(header.dwSize));
        if(!bytes) { ++readErrors; breakSequence(); return; }
        size=header.dwSize;
        const UINT read=GetRawInputData(data,RID_INPUT,bytes,&size,sizeof(header));
        if(read!=header.dwSize) {
            ++readErrors; breakSequence();
        } else {
            RAWINPUTHEADER copy{};
            DWORD stride=0, count=0;
            memcpy(&copy,bytes,sizeof(copy));
            memcpy(&stride,bytes+offsetof(RAWINPUT,data)+offsetof(RAWHID,dwSizeHid),sizeof(stride));
            memcpy(&count,bytes+offsetof(RAWINPUT,data)+offsetof(RAWHID,dwCount),sizeof(count));
            if(copy.dwSize!=read || copy.dwType!=RIM_TYPEHID || copy.hDevice!=source ||
               GET_RAWINPUT_CODE_WPARAM(copy.wParam)!=RIM_INPUT) {
                ++readErrors; breakSequence();
            } else if(!stride || stride!=parser.reportBytes ||
                      !count || count>(read-offset)/stride) {
                ++invalid; breakSequence();
            } else {
                LARGE_INTEGER now{};
                QueryPerformanceCounter(&now);
                for(DWORD i=0;i<count;++i)
                    packet(bytes+offset+i*stride,stride,now.QuadPart);
            }
        }
        SecureZeroMemory(bytes,header.dwSize);
        if(bytes!=local) free(bytes);
    }

    void end() {
        onFrame=nullptr;
        if(registered) {
            RAWINPUTDEVICE request{0x0d,0x04,RIDEV_REMOVE,nullptr};
            if(!RegisterRawInputDevices(&request,1,sizeof(request))) cleanupError=GetLastError();
            registered=false;
        }
        breakSequence();
        releaseMetadata();
        source=nullptr;
        SecureZeroMemory(path,sizeof(path));
    }

    void describe(wchar_t* dest, size_t capacity) const {
        if(!dest || !capacity) return;
        wchar_t clock[144]{};
        if(bestDelta && frequency>0 && bestSteps>=16 && bestDuration>=frequency/4) {
            const double us=1000000.0*static_cast<double>(bestDuration)/
                            static_cast<double>(frequency);
            swprintf(clock,144,L"HID scan tick estimate %.4f us over %.0f ms (%u increments).",
                     us/bestDelta,us/1000.0,bestSteps);
        } else {
            swprintf(clock,144,L"HID scan tick estimate unavailable.");
        }
        const int n=swprintf(dest,capacity,
            L"Touchscreen foreground Raw Input %ls. Frames %u, with contact %u, with lift %u, all-up transitions %u, peak %u.\r\n"
            L"Partial packets %u, interrupted %u, invalid %u, read errors %u, unverified sources %u, other messages %u.\r\n"
            L"Report ID %02X, %u bytes, %u slots, %u-bit scan, low-confidence samples %u.\r\n"
            L"PTP timing %ls. Setup error %lu, layout code %u, cleanup error %lu. %ls",
            !started ? L"unavailable" : (frames ? L"received" : L"registered, no complete frames"),
            frames,downFrames,liftFrames,settled,peak,partials,interrupted,invalid,readErrors,
            unknown,ignored,static_cast<unsigned>(reportId),static_cast<unsigned>(reportBytes),
            static_cast<unsigned>(slots),static_cast<unsigned>(scanBits),lowConfidence,
            !started ? L"unavailable" : (declaredClock ? L"declared sensor clock" : L"host arrival"),
            static_cast<unsigned long>(setupError),static_cast<unsigned>(layoutError),
            static_cast<unsigned long>(cleanupError),clock);
        if(n<0 || static_cast<size_t>(n)>=capacity) dest[0]=0;
    }

private:
    static constexpr UINT pathChars=2048;
    wchar_t path[pathChars]{};
    HANDLE source=nullptr;
    PHIDP_PREPARSED_DATA ppd=nullptr;
    TP_PARSER parser{},strict{};
    FiveHold hold{};
    bool active=false, tracking=false;
    LONGLONG anchorTime=0, previousTime=0;
    ULONG anchorScan=0, previousScan=0;
    unsigned steps=0;

    bool metadata() {
        HANDLE dev=CreateFileW(path,0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,
                               OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(dev==INVALID_HANDLE_VALUE) { setupError=GetLastError(); return false; }
        HIDD_ATTRIBUTES a{};
        a.Size=sizeof(a);
        if(HidD_GetAttributes(dev,&a)) {
            attributes=true; vid=a.VendorID; pid=a.ProductID;
        }
        PHIDP_PREPARSED_DATA fresh=nullptr;
        const bool ok=HidD_GetPreparsedData(dev,&fresh)!=FALSE;
        if(!ok || !fresh) setupError=GetLastError();
        CloseHandle(dev);
        if(!ok || !fresh) return false;
        ppd=fresh;
        if(TpParserInit(&parser,ppd)!=0) {
            layoutError=parser.layoutError;
            releaseMetadata();
            return false;
        }
        return true;
    }
    void releaseMetadata() {
        SecureZeroMemory(&strict,sizeof(strict));
        SecureZeroMemory(&parser,sizeof(parser));
        if(ppd) HidD_FreePreparsedData(ppd);
        ppd=nullptr;
    }
    void breakSequence() {
        if(parser.expected) ++interrupted;
        if(trial.enabled) {
            hold=FiveHold{};
            TpParserReset(&strict);
            SecureZeroMemory(&strict.pending,sizeof(strict.pending));
        }
        TpParserReset(&parser);
        SecureZeroMemory(&parser.pending,sizeof(parser.pending));
        active=tracking=false;
        anchorTime=previousTime=0;
        anchorScan=previousScan=0;
        steps=0;
    }
    void sample(ULONG scan,LONGLONG t) {
        if(!tracking || t<previousTime || t-previousTime>frequency/10 || scan<previousScan) {
            tracking=true;
            anchorTime=t; anchorScan=scan; steps=0;
        } else if(scan>previousScan) {
            ++steps;
            if(steps>=16 && t-anchorTime>bestDuration) {
                bestDuration=t-anchorTime;
                bestDelta=scan-anchorScan;
                bestSteps=steps;
            }
        }
        previousTime=t;
        previousScan=scan;
    }
    void packet(PUCHAR bytes, ULONG length, LONGLONG t) {
        TP_FRAME frame{};
        const TP_PARSE result=trial.enabled ? comparePacket(trial,strict,parser,bytes,length,frame)
                                            : TpParseReport(&parser,bytes,length,&frame);
        // A hybrid frame needs the first packet until completion. Clear
        // pending data immediately on completion, failure or interruption.
        if(result==TpPartial) {
            ++partials;
            return;
        }
        SecureZeroMemory(&parser.pending,sizeof(parser.pending));
        if(result!=TpComplete) {
            if(result==TpUnrelated) ++ignored;
            else ++invalid;
            breakSequence();
            return;
        }
        ++frames;
        unsigned contacts=0;
        for(ULONG i=0;i<frame.count;++i) if(frame.fingers[i].down) {
            ++contacts;
            if(!frame.fingers[i].confident) ++lowConfidence;
        }
        if(trial.enabled) hold.update(trial,frame,contacts,t,frequency);
        if(contacts) ++downFrames;
        if(contacts<frame.count) ++liftFrames;
        if(active && !contacts) ++settled;
        active=contacts>0;
        if(contacts>peak) peak=contacts;
        if(active && frame.hasScan && frequency>0) sample(frame.scan,t);
        else tracking=false;
        if(onFrame) onFrame(&frame);
        SecureZeroMemory(&frame,sizeof(frame));
    }
};
} // namespace live
