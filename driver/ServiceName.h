#pragma once
// DriverEntry receives a counted path. Match only the final service name,
// regardless of which control set the system selected. Service names here
// are restricted to ASCII. No reliance on a trailing NUL in RegistryPath.
enum class TpEntryRole { Reject, Probe, Filter };

template <typename Char, unsigned N>
inline bool TpIsService(const Char* path, unsigned count, const Char (&name)[N]) {
    if (!path || count<N || path[count-N]!=static_cast<Char>('\\')) return false;
    for (unsigned i=0;i<N-1;++i) {
        auto c=path[count-(N-1)+i];
        if (c>='A' && c<='Z') c=static_cast<Char>(c-'A'+'a');
        if (c!=name[i]) return false;
    }
    return true;
}

inline TpEntryRole TpRole(const wchar_t* path, unsigned count) {
    if (TpIsService(path,count,L"touchptpportableloadtest")) return TpEntryRole::Probe;
    if (TpIsService(path,count,L"touchptpportable")) return TpEntryRole::Filter;
    return TpEntryRole::Reject;
}
