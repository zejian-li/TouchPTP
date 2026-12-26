// Test the real selector with simulated, local SetupAPI calls.
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <cstdlib>
#ifndef _WIN32
#define _wcsicmp wcscasecmp
#endif
#define SecureZeroMemory(ptr,len) std::memset(ptr,0,len)
#define CHECK(x) do { if(!(x)) {std::fprintf(stderr,"Check failed at %d\n",__LINE__);std::abort();} } while(0)
using BYTE=unsigned char;
using DWORD=uint32_t;
using PBYTE=BYTE*;
using HDEVINFO=int;
struct GUID {};
struct SP_DEVINFO_DATA {DWORD cbSize,index;};
struct SP_DEVICE_INTERFACE_DATA {DWORD cbSize,index;};
struct SP_DEVICE_INTERFACE_DETAIL_DATA_W {DWORD cbSize; wchar_t DevicePath[64];};
constexpr int INVALID_HANDLE_VALUE=-1;
constexpr DWORD SPDRP_HARDWAREID=1,SPDRP_COMPATIBLEIDS=2,ERROR_INVALID_DATA=13,
    ERROR_NO_MORE_ITEMS=259,DIGCF_DEVICEINTERFACE=16,DIGCF_PRESENT=2,REG_MULTI_SZ=7,REG_SZ=1;
struct Device {const wchar_t *path, *hardware, *compatible;};
Device devices[4]{};
unsigned count=0,closed=0;
DWORD reason=0;
DWORD GetLastError() {return reason;}
void HidD_GetHidGuid(GUID*) {}
HDEVINFO SetupDiGetClassDevsW(GUID*,void*,void*,DWORD flags) {
    CHECK(flags==(DIGCF_DEVICEINTERFACE|DIGCF_PRESENT));
    return 7;
}
bool SetupDiEnumDeviceInterfaces(HDEVINFO set,void*,GUID*,DWORD i,SP_DEVICE_INTERFACE_DATA* out) {
    CHECK(set==7 && out->cbSize==sizeof(*out));
    if(i>=count) {reason=ERROR_NO_MORE_ITEMS;return false;}
    out->index=i;return true;
}
bool SetupDiGetDeviceInterfaceDetailW(HDEVINFO,SP_DEVICE_INTERFACE_DATA* iface,
    SP_DEVICE_INTERFACE_DETAIL_DATA_W* out,DWORD size,void*,SP_DEVINFO_DATA* info) {
    CHECK(out->cbSize==sizeof(*out) && size>=sizeof(*out) && info->cbSize==sizeof(*info));
    info->index=iface->index;
    const auto* path=devices[info->index].path;
    if(!path) return false;
    std::wcscpy(out->DevicePath,path);
    return true;
}
bool SetupDiGetDeviceRegistryPropertyW(HDEVINFO,SP_DEVINFO_DATA* device,DWORD key,
    DWORD* type,PBYTE bytes,DWORD capacity,void*) {
    const auto& d=devices[device->index];
    auto p=key==SPDRP_HARDWAREID ? d.hardware : d.compatible;
    if(!p) {reason=ERROR_INVALID_DATA;return false;}
    const size_t n=(std::wcslen(p)+1)*sizeof(*p);
    CHECK(n+sizeof(*p)<=capacity);
    *type=REG_MULTI_SZ;
    std::memcpy(bytes,p,n);
    return true;
}
void SetupDiDestroyDeviceInfoList(HDEVINFO set) {CHECK(set==7);++closed;}
#include "TouchLookup.h"
int main() {
    live::TouchLookup lookup;
    wchar_t result[2048]{};
    devices[0]={L"pen",L"HID_DEVICE_UP:000D_U:0002",nullptr};
    devices[1]={L"pad",L"HID_DEVICE_UP:000D_U:0005",nullptr};
    devices[2]={L"touch",L"HID\\PANEL",L"HID_DEVICE_UP:000D_U:0004"};
    devices[3]={L"touch2",L"HID\\VID_0001&UP:000d_U:0004",nullptr};
    count=2;
    CHECK(!lookup.locate(result) && !lookup.matches && !result[0]);
    count=3;
    CHECK(lookup.locate(result) && lookup.matches==1 && !std::wcscmp(result,L"touch"));
    count=4;
    CHECK(!lookup.locate(result) && lookup.matches==2 && !result[0]);
    devices[2].compatible=L"HID_DEVICE_UP:000D_U:00040";
    CHECK(lookup.locate(result) && !std::wcscmp(result,L"touch2"));
    devices[2].hardware=devices[2].compatible=nullptr;
    CHECK(!lookup.locate(result) && lookup.errors==1 && !result[0]);
    devices[2].compatible=L"HID_DEVICE_UP:000D_U:0004";
    count=3;
    CHECK(lookup.locate(result) && !std::wcscmp(result,L"touch"));
    devices[2].hardware=devices[2].compatible;
    CHECK(lookup.locate(result) && lookup.matches==1);
    devices[0].path=nullptr;
    CHECK(!lookup.locate(result) && lookup.errors==1 && !result[0]);
    CHECK(closed==8);
    devices[0]={L"pen",L"HID\\VEN_WCOM&DEV_511A&Col04",L"HID_DEVICE_UP:000D_U:0002"};
    devices[2]={L"panel",L"hid\\ven_wcom&dev_511a&col01",L"HID_DEVICE_UP:000D_U:0004"};
    CHECK(lookup.locate(result) && lookup.wacomCol01);
    count=4;
    CHECK(!lookup.locate(result) && !lookup.wacomCol01);
    count=3;
    devices[2].hardware=L"HID\\VEN_WCOM&DEV_511A&Col010";
    CHECK(lookup.locate(result) && !lookup.wacomCol01);
    devices[2].hardware=L"HID_DEVICE_UP:000D_U:0004";
    devices[2].compatible=TpWacomHardwareId;
    CHECK(lookup.locate(result) && !lookup.wacomCol01);
    std::puts("Touchscreen selector checks passed.");
}
