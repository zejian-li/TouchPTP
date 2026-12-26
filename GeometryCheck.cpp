// TouchPTP Portable 0.6.0 | Optional descriptor check. Zero-access handles only.
// No device input, feature reports, state changes or elevation.
// x64 C++17 console program, link SetupAPI and HID.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <setupapi.h>
extern "C" {
#include <hidsdi.h>
}
#include <stdio.h>

namespace {
enum class Result { Verified, Mismatch, Unknown, Other };
unsigned expectedSide10=0,actualSide10=0;

// Accept one optional decimal side length in tenths of a millimetre.
bool parseSide(const char* s,unsigned& side) {
    if(!s || !*s) return false;
    unsigned n=0;
    while(*s) {
        if(*s<'0' || *s>'9') return false;
        n=10*n+static_cast<unsigned>(*s-'0');
        if(n>32767) return false;
        ++s;
    }
    if(!n) return false;
    side=n;
    return true;
}

Result geometry(const HIDP_VALUE_CAPS* caps, unsigned count) {
    struct Pair { unsigned link, axes; };
    Pair fingers[5]{};
    unsigned pairs=0,side=expectedSide10;
    for(unsigned i=0;i<count;++i) {
        const auto& v=caps[i];
        if(v.UsagePage!=1) continue;
        const unsigned lo=v.IsRange?v.Range.UsageMin:v.NotRange.Usage;
        const unsigned hi=v.IsRange?v.Range.UsageMax:lo;
        if(hi<0x30 || lo>0x31) continue;
        if(lo<0x30 || hi>0x31 || lo>hi || !v.LinkCollection ||
           v.LinkUsagePage!=13 || v.LinkUsage!=0x22 || v.IsAlias || !v.IsAbsolute ||
           v.ReportID!=1 || v.BitSize!=16 || (!v.IsRange && v.ReportCount!=1) ||
           v.LogicalMin!=0 || v.LogicalMax!=65535 || v.PhysicalMin!=0 ||
           v.PhysicalMax<=0 || v.PhysicalMax>32767 ||
           (side && static_cast<unsigned>(v.PhysicalMax)!=side) ||
           v.Units!=0x11 || (v.UnitsExp&15u)!=14u) {
            printf("Unexpected axis at link %u, usage %02X-%02X. Logical %ld..%ld, physical %ld..%ld, unit %lX, exp %lX.\n",
                        unsigned(v.LinkCollection),lo,hi,long(v.LogicalMin),long(v.LogicalMax),
                        long(v.PhysicalMin),long(v.PhysicalMax),static_cast<unsigned long>(v.Units),
                        static_cast<unsigned long>(v.UnitsExp));
            return Result::Mismatch;
        }
        side=static_cast<unsigned>(v.PhysicalMax);
        unsigned j=0;
        while(j<pairs && fingers[j].link!=v.LinkCollection) ++j;
        if(j==pairs) {
            if(pairs==5) return Result::Mismatch;
            fingers[pairs++].link=v.LinkCollection;
        }
        const unsigned axes=lo!=hi?3u:(lo==0x30?1u:2u);
        if(fingers[j].axes & axes) return Result::Mismatch;
        fingers[j].axes|=axes;
    }
    for(const auto& f:fingers) if(f.axes!=3u) return Result::Mismatch;
    actualSide10=side;
    return Result::Verified;
}

Result inspect(PHIDP_PREPARSED_DATA ppd, unsigned version) {
    HIDP_CAPS top{};
    if(HidP_GetCaps(ppd,&top)!=HIDP_STATUS_SUCCESS) return Result::Unknown;
    // The device also exposes a separate configuration collection.
    if(top.UsagePage==13 && top.Usage==14) return Result::Other;
    printf("PID 7056, revision %04X, usage %04X/%04X, input %u bytes.\n",
                version,unsigned(top.UsagePage),unsigned(top.Usage),unsigned(top.InputReportByteLength));
    if(version!=3 || top.UsagePage!=13 || top.Usage!=5 ||
       top.InputReportByteLength!=30 || !top.NumberInputValueCaps) return Result::Mismatch;
    HIDP_VALUE_CAPS values[64]{};
    USHORT n=top.NumberInputValueCaps;
    if(n>64 || HidP_GetValueCaps(HidP_Input,values,&n,ppd)!=HIDP_STATUS_SUCCESS ||
       n!=top.NumberInputValueCaps) return Result::Unknown;
    return geometry(values,n);
}

// Opening a handle requests neither read nor write access.
Result examine(HANDLE h) {
    HIDD_ATTRIBUTES a{};
    a.Size=sizeof(a);
    if(!HidD_GetAttributes(h,&a) || a.ProductID!=0x7056) return Result::Other;
    PHIDP_PREPARSED_DATA ppd=nullptr;
    if(!HidD_GetPreparsedData(h,&ppd)) return Result::Unknown;
    Result result=inspect(ppd,a.VersionNumber);
    HidD_FreePreparsedData(ppd);
    return result;
}

Result check() {
    GUID hid{};
    HidD_GetHidGuid(&hid);
    HDEVINFO devices=SetupDiGetClassDevsW(&hid,nullptr,nullptr,DIGCF_DEVICEINTERFACE|DIGCF_PRESENT);
    if(devices==INVALID_HANDLE_VALUE) return Result::Unknown;
    unsigned matches=0;
    Result outcome=Result::Unknown;
    for(DWORD i=0;;++i) {
        SP_DEVICE_INTERFACE_DATA iface{};
        iface.cbSize=sizeof(iface);
        if(!SetupDiEnumDeviceInterfaces(devices,nullptr,&hid,i,&iface)) {
            if(GetLastError()!=ERROR_NO_MORE_ITEMS) outcome=Result::Unknown;
            break;
        }
        alignas(SP_DEVICE_INTERFACE_DETAIL_DATA_W) BYTE storage[sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W)+4096*sizeof(wchar_t)]{};
        auto detail=reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(storage);
        detail->cbSize=sizeof(*detail);
        if(!SetupDiGetDeviceInterfaceDetailW(devices,&iface,detail,sizeof(storage),nullptr,nullptr)) continue;
        HANDLE h=CreateFileW(detail->DevicePath,0,FILE_SHARE_READ|FILE_SHARE_WRITE,
                             nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(h==INVALID_HANDLE_VALUE) continue;
        Result result=examine(h);
        CloseHandle(h);
        if(result==Result::Other) continue;
        ++matches;
        outcome=result;
    }
    SetupDiDestroyDeviceInfoList(devices);
    if(matches>1) puts("Multiple possible collections. A unique match could not be established.");
    if(!matches) puts("No readable matching touchpad. Install the portable driver first and allow device startup to finish.");
    return matches==1?outcome:Result::Unknown;
}
}

int main(int argc,char** argv) {
    if(argc>2 || (argc==2 && !parseSide(argv[1],expectedSide10))) {
        puts("Usage: GeometryCheck.exe [expected square side in tenths of a mm, 1..32767]");
        return 2;
    }
    puts("TouchPTP Portable 0.6.0 | Read-only virtual touchpad geometry");
    if(expectedSide10) printf("Expected square side %u.%u mm.\n",expectedSide10/10,expectedSide10%10);
    switch(check()) {
        case Result::Verified:
            printf("VERIFIED. Windows reports a %u.%u mm square and 0..65535 on both axes for all five fingers.\n",
                   actualSide10/10,actualSide10%10);
            puts("This validates the descriptor only. Test physical swipes separately.");
            return 0;
        case Result::Mismatch:
            puts("MISMATCH. Expected revision 0003, usage 000D/0005, 30 bytes and five matching square X/Y pairs.");
            return 1;
        default:
            puts("INCONCLUSIVE. Missing, inaccessible or ambiguous metadata alone does not establish a driver fault.");
            return 2;
    }
}
