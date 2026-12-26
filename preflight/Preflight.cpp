// TouchPTP port assessment. Only local, present digitizer metadata.
// No input registration or reads, output or feature requests, install, or PnP changes.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <setupapi.h>
#include <cfgmgr32.h>
extern "C" {
#include <hidsdi.h>
}
#include <wchar.h>
#include <stdio.h>
#include <stdlib.h>
#include "../driver/TouchFrame.h"
#include "../hid/TouchParser.h"
#include "Assessment.h"
#include "WacomId.h"
#include "../driver/Bindings.h"
#include "MemoryCheck.h"

namespace {
const wchar_t* reason(TP_LAYOUT_ERROR e) {
    switch(e) {
    case TpLayoutOK: return L"accepted";
    case TpBadCollection: return L"collection or its metadata does not match 0D/04";
    case TpCapsLimit: return L"report length or cap counts outside current parser limits";
    case TpCapsFailure: return L"could not read complete input capabilities";
    case TpBadCount: return L"expected a root contact count with nonzero report ID";
    case TpBadScan: return L"unrecognized scan field";
    case TpBadId: return L"unrecognized finger collection or contact identifier";
    case TpBadAxis: return L"unrecognized axis or array";
    case TpBadButton: return L"expected tip and optional confidence as absolute buttons";
    case TpAmbiguous: return L"ambiguous or duplicated fields";
    case TpNoSlots: return L"no usable contact slots";
    case TpInconsistent: return L"inconsistent or missing fields across contacts";
    case TpAdditionalInput: return L"more than one input report ID";
    }
    return L"unknown";
}

struct Property {
    wchar_t text[4098]{};
    DWORD error=0;
    Property(HDEVINFO list,SP_DEVINFO_DATA& dev,DWORD which) {
        DWORD type=0;
        if(!SetupDiGetDeviceRegistryPropertyW(list,&dev,which,&type,
            reinterpret_cast<PBYTE>(text),4096*sizeof(wchar_t),nullptr)){
            error=GetLastError(); text[0]=0;
        } else if(type!=REG_MULTI_SZ && type!=REG_SZ) {
            error=ERROR_INVALID_DATATYPE; text[0]=0;
        }
    }
    void show(const wchar_t* key) const {
        wprintf(L"  %ls = ",key);
        if(!text[0]){
            if(error==ERROR_INVALID_DATA || !error) wprintf(L"(none reported)");
            else wprintf(L"(query error %lu)",error);
        }
        for(const auto* p=text;*p;p+=wcslen(p)+1)
            wprintf(L"%ls%ls",p==text?L"":L", ",p);
        wprintf(L"\n");
    }
    bool represents(const wchar_t* suffix) const {
        const auto n=wcslen(suffix);
        for(const auto* p=text;*p;p+=wcslen(p)+1) {
            const auto len=wcslen(p);
            if(len>n && !_wcsicmp(p+len-n,suffix) && (p[len-n-1]==L'_' || p[len-n-1]==L'&')) return true;
        }
        return false;
    }
};

enum Kind { Other, Screen, Pen, Pad };
Kind classify(const Property& h,const Property& c){
    auto is=[&](const wchar_t* suffix){return h.represents(suffix)||c.represents(suffix);};
    if(is(L"UP:000D_U:0004")) return Screen;
    if(is(L"UP:000D_U:0002")) return Pen;
    if(is(L"UP:000D_U:0005")) return Pad;
    return Other;
}

void showStack(HDEVINFO set,SP_DEVINFO_DATA& dev) {
    ULONG status=0,problem=0;
    CONFIGRET cr=CM_Get_DevNode_Status(&status,&problem,dev.DevInst,0);
    if(cr==CR_SUCCESS) wprintf(L"  PnP started %ls, status 0x%08lX, problem %lu\n",
        (status & 8u)?L"yes":L"no",status,problem);
    else wprintf(L"  PnP status unavailable (CM %lu)\n",static_cast<ULONG>(cr));
    Property(set,dev,SPDRP_SERVICE).show(L"Service");
    Property(set,dev,SPDRP_UPPERFILTERS).show(L"UpperFilters");
    Property(set,dev,SPDRP_LOWERFILTERS).show(L"LowerFilters");
    HKEY key=SetupDiOpenDevRegKey(set,&dev,DICS_FLAG_GLOBAL,0,DIREG_DRV,KEY_QUERY_VALUE);
    if(key!=INVALID_HANDLE_VALUE){
        const wchar_t* names[]={L"InfPath",L"DriverVersion"};
        for(auto name:names){
            wchar_t value[260]{};
            DWORD bytes=sizeof(value);
            if(RegGetValueW(key,nullptr,name,RRF_RT_REG_SZ,nullptr,value,&bytes)==ERROR_SUCCESS)
                wprintf(L"  %ls = %ls\n",name,value);
        }
        RegCloseKey(key);
    }
    DEVINST parent=0;
    if(CM_Get_Parent(&parent,dev.DevInst,0)==CR_SUCCESS){
        wchar_t service[260]{};
        ULONG type=0,len=sizeof(service)-sizeof(wchar_t);
        if(CM_Get_DevNode_Registry_PropertyW(parent,CM_DRP_SERVICE,&type,service,&len,0)==CR_SUCCESS && type==REG_SZ)
            wprintf(L"  Parent service = %ls\n",service);
    }
}

void printInput(PHIDP_PREPARSED_DATA ppd,const HIDP_CAPS& caps){
    // Dump independently of the parser, including rejected formats. Bound all arrays.
    static HIDP_VALUE_CAPS values[512];
    static HIDP_BUTTON_CAPS buttons[256];
    USHORT n=caps.NumberInputValueCaps;
    wprintf(L"  Input values %u, buttons %u, data indices %u. Pages/usages are hexadecimal.\n",
            n,caps.NumberInputButtonCaps,caps.NumberInputDataIndices);
    if(n && n<=512 && HidP_GetValueCaps(HidP_Input,values,&n,ppd)==HIDP_STATUS_SUCCESS && n<=512) {
        for(USHORT i=0;i<n;++i){
            const auto& v=values[i];
            wprintf(L"  V id %02X link %u (%02X/%02X) %02X/%02X-%02X idx %u bits %ux%u L %ld..%ld P %ld..%ld unit %lX exp %lX abs %u range %u alias %u\n",
                v.ReportID,v.LinkCollection,v.LinkUsagePage,v.LinkUsage,v.UsagePage,
                v.IsRange?v.Range.UsageMin:v.NotRange.Usage,v.IsRange?v.Range.UsageMax:v.NotRange.Usage,
                v.IsRange?v.Range.DataIndexMin:v.NotRange.DataIndex,v.BitSize,v.ReportCount,
                v.LogicalMin,v.LogicalMax,v.PhysicalMin,v.PhysicalMax,v.Units,v.UnitsExp,
                v.IsAbsolute,v.IsRange,v.IsAlias);
        }
    } else if(n) wprintf(L"  Input value caps unavailable or over diagnostic limit.\n");
    n=caps.NumberInputButtonCaps;
    if(n && n<=256 && HidP_GetButtonCaps(HidP_Input,buttons,&n,ppd)==HIDP_STATUS_SUCCESS && n<=256) {
        for(USHORT i=0;i<n;++i){
            const auto& b=buttons[i];
            wprintf(L"  B id %02X link %u (%02X/%02X) %02X/%02X-%02X idx %u abs %u range %u alias %u\n",
                b.ReportID,b.LinkCollection,b.LinkUsagePage,b.LinkUsage,b.UsagePage,
                b.IsRange?b.Range.UsageMin:b.NotRange.Usage,b.IsRange?b.Range.UsageMax:b.NotRange.Usage,
                b.IsRange?b.Range.DataIndexMin:b.NotRange.DataIndex,b.IsAbsolute,b.IsRange,b.IsAlias);
        }
    } else if(n) wprintf(L"  Input button caps unavailable or over diagnostic limit.\n");
}

struct ScreenInfo {
    const TP_PROFILE* binding;
    USHORT vid=0,pid=0;
    bool accepted=false,attributes=false,wacomCol01=false;
};
bool inspect(PHIDP_PREPARSED_DATA ppd, ScreenInfo& screen) {
    HIDP_CAPS caps{};
    if(HidP_GetCaps(ppd,&caps)!=HIDP_STATUS_SUCCESS) return false;
    wprintf(L"  Actual HID usage %04X/%04X. Input %u, feature %u, output %u bytes, links %u.\n",
        caps.UsagePage,caps.Usage,caps.InputReportByteLength,caps.FeatureReportByteLength,
        caps.OutputReportByteLength,caps.NumberLinkCollectionNodes);
    if(caps.UsagePage!=13 || caps.Usage!=4){
        wprintf(L"  Unexpected usage. No touchscreen analysis attempted.\n");
        return false;
    }
    static TP_PARSER s{};
    const auto rc=TpParserInit(&s,ppd);
    if(rc==0){
        screen.accepted=true;
        wprintf(L"  Shared parser ACCEPTED. ID %02X, %u bytes, %u slots per packet, count field maximum %lu.\n",
            s.reportId,s.reportBytes,s.slots,s.countMax);
        const auto& f=s.slot[0];
        wprintf(L"  X %lu..%lu, Y %lu..%lu, values per axis %u, contact ID max %lu, confidence %ls.\n",
            f.xLo,f.xHi,f.yLo,f.yHi,f.xCount,f.idMax,f.confidence?L"present":L"absent");
        wprintf(L"  Scan %u bits. Proposed timing %ls.\n",s.scanBits,
            s.useSensorTime?L"declared 100 us units":L"host clock until verified");
        wprintf(L"  Z13 layout fingerprint %ls. Device identity is a separate check.\n",TpElanScanLayout(s)?L"matches":L"differs");
        wprintf(L"  Layout tag v1 = %016llX\n",static_cast<unsigned long long>(TpLayoutTag(s)));
        const auto size=assessment::dimensions(s);
        if(size.x && size.y){
            wprintf(L"  Native dimensions (tenths of mm) = %u x %u\n",size.x,size.y);
            wprintf(L"  HID estimate %u.%u x %u.%u mm. Verify active size and mounting before profile review.\n",
                    size.x/10,size.x%10,size.y/10,size.y%10);
        } else {
            wprintf(L"  Native dimensions unavailable or inconsistent. Confirm active panel size separately.\n");
        }
        const auto strictFit=TpProtocolFit(s);
        const bool allowed=screen.attributes && screen.binding &&
                           TpPrepareProfile(*screen.binding,screen.vid,screen.pid,s);
        if(allowed && screen.wacomCol01 && strictFit==TP_FIT::TooFew)
            wprintf(L"  WCOM511A Col01 correction applied. Effective contact ID range 0..65535.\n");
        wprintf(L"  Routing assessment = %ls.\n",assessment::fitText(TpProtocolFit(s)));
        if(!screen.attributes) wprintf(L"  VID/PID unavailable. Device identity remains unverified.\n");
        else if(screen.binding){
            wprintf(L"  Compiled profile %ls.\n",allowed ?
                L"matched the descriptor and device attributes" :
                L"rejected the descriptor or device attributes");
        } else {
            wprintf(L"  A new reviewed profile is required before driver testing.\n");
        }
        X1MemoryCheck(&s);
    }else{
        wprintf(L"  Shared parser REJECTED (%d) - %ls. The layout may need a parser change.\n",
            static_cast<int>(s.layoutError),reason(s.layoutError));
    }
    printInput(ppd,caps);
    return true;
}

bool samePath(HANDLE device,const wchar_t* path) {
    wchar_t name[4097]{};
    UINT size=4096;
    UINT n=GetRawInputDeviceInfoW(device,RIDI_DEVICENAME,name,&size);
    return n && n<=4096 && !_wcsicmp(path,name);
}
bool tryRaw(HANDLE device,const wchar_t* path,ScreenInfo& screen){
    if(!samePath(device,path)) return false;
    UINT size=0;
    if(GetRawInputDeviceInfoW(device,RIDI_PREPARSEDDATA,nullptr,&size)!=0 || !size || size>1048576u)
        return false;
    auto* blob=malloc(size);
    if(!blob) return false;
    UINT capacity=size;
    bool ok=false;
    if(GetRawInputDeviceInfoW(device,RIDI_PREPARSEDDATA,blob,&size)==capacity) {
        wprintf(L"  Metadata from matching Raw Input interface.\n");
        if(!screen.attributes){
            RID_DEVICE_INFO ri{};
            ri.cbSize=sizeof(ri);
            UINT n=sizeof(ri);
            if(GetRawInputDeviceInfoW(device,RIDI_DEVICEINFO,&ri,&n)==sizeof(ri) &&
               ri.dwType==RIM_TYPEHID && ri.hid.usUsagePage==13 && ri.hid.usUsage==4 &&
               ri.hid.dwVendorId<=65535 && ri.hid.dwProductId<=65535){
                screen.vid=static_cast<USHORT>(ri.hid.dwVendorId);
                screen.pid=static_cast<USHORT>(ri.hid.dwProductId);
                screen.attributes=true;
                wprintf(L"  VID %04X, PID %04X, revision %04lX (Raw Input).\n",
                        screen.vid,screen.pid,ri.hid.dwVersionNumber);
            }
        }
        ok=inspect(static_cast<PHIDP_PREPARSED_DATA>(blob),screen);
    }
    free(blob);
    return ok;
}
bool queryScreen(const wchar_t* path,ScreenInfo& screen){
    HANDLE dev=CreateFileW(path,0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(dev!=INVALID_HANDLE_VALUE){
        HIDD_ATTRIBUTES a{};
        a.Size=sizeof(a);
        if(HidD_GetAttributes(dev,&a)){
            screen.vid=a.VendorID;
            screen.pid=a.ProductID;
            screen.attributes=true;
            wprintf(L"  VID %04X, PID %04X, revision %04X.\n",a.VendorID,a.ProductID,a.VersionNumber);
        }
        PHIDP_PREPARSED_DATA ppd=nullptr;
        if(HidD_GetPreparsedData(dev,&ppd)){
            wprintf(L"  Metadata from zero-access HID handle.\n");
            const bool ok=inspect(ppd,screen);
            HidD_FreePreparsedData(ppd);
            CloseHandle(dev);
            if(ok) return true;
        } else {
            wprintf(L"  HID metadata error %lu.\n",GetLastError());
            CloseHandle(dev);
        }
    }else wprintf(L"  HID metadata open error %lu.\n",GetLastError());
    UINT n=0;
    if(GetRawInputDeviceList(nullptr,&n,sizeof(RAWINPUTDEVICELIST))==0 && n && n<=2048){
        auto* list=static_cast<RAWINPUTDEVICELIST*>(calloc(n,sizeof(RAWINPUTDEVICELIST)));
        if(list){
            const auto capacity=n;
            const auto got=GetRawInputDeviceList(list,&n,sizeof(RAWINPUTDEVICELIST));
            if(got<=capacity) for(UINT i=0;i<got;++i)
                if(list[i].dwType==RIM_TYPEHID && tryRaw(list[i].hDevice,path,screen)){free(list); return true;}
            free(list);
        }
    }
    UINT32 count=0;
    if(GetPointerDevices(&count,nullptr) && count && count<=256){
        auto* p=static_cast<POINTER_DEVICE_INFO*>(calloc(count,sizeof(POINTER_DEVICE_INFO)));
        if(p){
            const auto capacity=count;
            if(GetPointerDevices(&count,p) && count<=capacity) for(UINT i=0;i<count;++i)
                if(p[i].pointerDeviceType==POINTER_DEVICE_TYPE_TOUCH && tryRaw(p[i].device,path,screen)){
                    free(p); return true;
                }
            free(p);
        }
    }
    wprintf(L"  Could not obtain preparsed touchscreen data. Compatibility remains unknown.\n");
    return false;
}

void osInfo(){
    const auto key=L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    wchar_t build[40]{},release[40]{};
    DWORD size=sizeof(build),ubr=0;
    if(RegGetValueW(HKEY_LOCAL_MACHINE,key,L"CurrentBuildNumber",RRF_RT_REG_SZ,nullptr,build,&size)==ERROR_SUCCESS){
        size=sizeof(release);
        if(RegGetValueW(HKEY_LOCAL_MACHINE,key,L"DisplayVersion",RRF_RT_REG_SZ,nullptr,release,&size)!=ERROR_SUCCESS)
            release[0]=0;
        size=sizeof(ubr);
        wprintf(L"Windows build %ls",build);
        if(RegGetValueW(HKEY_LOCAL_MACHINE,key,L"UBR",RRF_RT_REG_DWORD,nullptr,&ubr,&size)==ERROR_SUCCESS)
            wprintf(L".%lu",ubr);
        if(release[0]) wprintf(L" (%ls)",release);
        SYSTEM_INFO info{};
        GetNativeSystemInfo(&info);
        wprintf(L", native architecture %ls\n",info.wProcessorArchitecture==PROCESSOR_ARCHITECTURE_AMD64?L"x64":L"other");
        const auto number=wcstoul(build,nullptr,10);
        if(number && number<19041) wprintf(L"Earlier than the portable branch's build 19041 minimum.\n");
    }else wprintf(L"Windows build unavailable.\n");
    DWORD state=0;
    size=sizeof(state);
    const LONG err=RegGetValueW(HKEY_LOCAL_MACHINE,L"SYSTEM\\CurrentControlSet\\Services\\vhf",L"Start",
        RRF_RT_REG_DWORD,nullptr,&state,&size);
    if(err==ERROR_SUCCESS) wprintf(L"VHF service Start = %lu\n",state);
    else wprintf(L"VHF service entry unavailable (Windows error %ld).\n",err);
    wprintf(L"System-wide touch contact limit %d (all touchscreens).\n",GetSystemMetrics(SM_MAXIMUMTOUCHES));
}
int run(){
    wprintf(L"TouchPTP  |  Portable HID preflight 0.6.0  |  Read-only\n");
    osInfo();
    GUID hid{};
    HidD_GetHidGuid(&hid);
    HDEVINFO devices=SetupDiGetClassDevsW(&hid,nullptr,nullptr,DIGCF_DEVICEINTERFACE|DIGCF_PRESENT);
    if(devices==INVALID_HANDLE_VALUE){wprintf(L"HID enumeration failed (Windows error %lu).\n",GetLastError());return 2;}
    unsigned screens=0,described=0,accepted=0,others=0,skips=0;
    for(DWORD i=0;;++i){
        SP_DEVICE_INTERFACE_DATA iface{};
        iface.cbSize=sizeof(iface);
        if(!SetupDiEnumDeviceInterfaces(devices,nullptr,&hid,i,&iface)){
            const auto err=GetLastError();
            if(err!=ERROR_NO_MORE_ITEMS){wprintf(L"HID enumeration error %lu.\n",err);++skips;}
            break;
        }
        alignas(SP_DEVICE_INTERFACE_DETAIL_DATA_W) BYTE storage[sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W)+4096*sizeof(wchar_t)]{};
        auto detail=reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(storage);
        detail->cbSize=sizeof(*detail);
        SP_DEVINFO_DATA info{};
        info.cbSize=sizeof(info);
        if(!SetupDiGetDeviceInterfaceDetailW(devices,&iface,detail,sizeof(storage),nullptr,&info)){++skips;continue;}
        const Property hw(devices,info,SPDRP_HARDWAREID), compat(devices,info,SPDRP_COMPATIBLEIDS);
        const auto k=classify(hw,compat);
        if(k==Other){if(hw.error && compat.error) ++skips;continue;}
        if(k==Screen) ++screens;
        else ++others;
        wprintf(L"\n%ls\n",k==Screen?L"Touchscreen (0D/04)":k==Pen?L"Pen (0D/02) - identity only":L"Touchpad (0D/05) - identity only");
        hw.show(L"Hardware IDs");
        compat.show(L"Compatible IDs");
        showStack(devices,info);
        if(k==Screen){
            const auto* binding=TpFindBinding(hw.text,static_cast<ULONG>(sizeof(hw.text)/sizeof(hw.text[0])),TpBindings);
            if(binding) wprintf(L"  Known hardware ID = %ls. The runtime also checks the actual layout and VID.\n",binding->hardwareId);
            else wprintf(L"  No matching hardware ID in this build's reviewed list. Diagnostic only.\n");
            ScreenInfo screen{binding};
            for(auto id=hw.text;*id;id+=wcslen(id)+1)
                if(TpIsExactId(id,TpWacomHardwareId)) screen.wacomCol01=true;
            if(queryScreen(detail->DevicePath,screen)) ++described;
            if(screen.accepted) ++accepted;
        }
    }
    SetupDiDestroyDeviceInfoList(devices);
    wprintf(L"\nSummary  |  %u touchscreen interface(s), %u described, %u pen or pad interface(s), %u enumeration issue(s).\n",
        screens,described,others,skips);
    if(!screens) wprintf(L"No active HID touchscreen usage found. Check ordinary touch and the vendor stack.\n");
    if(screens>1) wprintf(L"Multiple touchscreens. Disconnect external touch devices and repeat before selecting a target.\n");
    if(screens==1 && !skips && accepted)
        wprintf(L"Next step: use TouchDryRun.exe on the internal display with direct touch active.\n");
    else if(screens==1)
        wprintf(L"Next step: share this report before testing live input.\n");
    wprintf(L"Descriptor and memory checks only. Live input, device binding and driver loading remain untested.\n");
    return screens==1 && accepted==1 && !skips ? 0 : 1;
}
}
int main(int argc,char**){
    const int result=run();
    DWORD mode=0;
    if(argc==1 && GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE),&mode) &&
        GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE),&mode)){
        wprintf(L"\nPress Enter to close.\n");fflush(stdout);(void)getwchar();
    }
    return result;
}
