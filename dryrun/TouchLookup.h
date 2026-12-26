#pragma once
#include "../preflight/WacomId.h"
// Identify the single present touchscreen interface on demand. A usage
// suffix is useful for diagnostics only. It is not a driver binding rule.
namespace live {
inline bool screenUsage(const wchar_t* id) {
    constexpr wchar_t suffix[]=L"UP:000D_U:0004";
    constexpr size_t n=sizeof(suffix)/sizeof(*suffix)-1;
    const auto len=wcslen(id);
    return len>n && (id[len-n-1]==L'_' || id[len-n-1]==L'&') &&
           !_wcsicmp(id+len-n,suffix);
}
inline bool inspectIds(HDEVINFO set,SP_DEVINFO_DATA& device,DWORD key,bool& screen,bool& read,bool& wacom) {
    wchar_t ids[4098]{};
    DWORD type=0;
    if(!SetupDiGetDeviceRegistryPropertyW(set,&device,key,&type,
        reinterpret_cast<PBYTE>(ids),4096*sizeof(*ids),nullptr)) {
        // Either list can be absent. At least one must be readable.
        return GetLastError()==ERROR_INVALID_DATA;
    }
    if(type!=REG_MULTI_SZ && type!=REG_SZ) return false;
    if(ids[0]) read=true;
    for(const wchar_t* id=ids; *id; id+=wcslen(id)+1) {
        if(screenUsage(id)) screen=true;
        if(key==SPDRP_HARDWAREID && !_wcsicmp(id,TpWacomHardwareId)) wacom=true;
    }
    return true;
}
struct TouchLookup {
    unsigned matches=0, errors=0;
    bool attempted=false,wacomCol01=false;
    bool locate(wchar_t (&path)[2048]) {
        attempted=true; wacomCol01=false;
        matches=errors=0;
        path[0]=0;
        GUID hid{};
        HidD_GetHidGuid(&hid);
        HDEVINFO set=SetupDiGetClassDevsW(&hid,nullptr,nullptr,DIGCF_DEVICEINTERFACE|DIGCF_PRESENT);
        if(set==INVALID_HANDLE_VALUE) { ++errors; return false; }
        bool complete=false;
        for(DWORD i=0;i<4096;++i) {
            SP_DEVICE_INTERFACE_DATA iface{};
            iface.cbSize=sizeof(iface);
            if(!SetupDiEnumDeviceInterfaces(set,nullptr,&hid,i,&iface)) {
                complete=GetLastError()==ERROR_NO_MORE_ITEMS;
                break;
            }
            alignas(SP_DEVICE_INTERFACE_DETAIL_DATA_W)
                BYTE bytes[sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W)+2048*sizeof(wchar_t)]{};
            auto detail=reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(bytes);
            detail->cbSize=sizeof(*detail);
            SP_DEVINFO_DATA dev{};
            dev.cbSize=sizeof(dev);
            if(!SetupDiGetDeviceInterfaceDetailW(set,&iface,detail,static_cast<DWORD>(sizeof(bytes)-sizeof(wchar_t)),nullptr,&dev)) {
                ++errors; continue;
            }
            bool screen=false,read=false,wacom=false;
            if(!inspectIds(set,dev,SPDRP_HARDWAREID,screen,read,wacom) ||
               (!screen && !inspectIds(set,dev,SPDRP_COMPATIBLEIDS,screen,read,wacom)) || !read) {
                ++errors; continue;
            }
            if(!screen) continue;
            ++matches;
            const size_t n=wcslen(detail->DevicePath);
            if(!n || n>=2048) { ++errors; continue; }
            if(matches==1) {
                memcpy(path,detail->DevicePath,(n+1)*sizeof(*path));
                wacomCol01=wacom;
            }
        }
        SetupDiDestroyDeviceInfoList(set);
        if(!complete) ++errors;
        if(matches==1 && !errors) return true;
        wacomCol01=false;
        SecureZeroMemory(path,sizeof(path));
        return false;
    }
};
} // namespace live
