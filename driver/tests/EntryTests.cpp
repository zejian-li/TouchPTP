#include "../ServiceName.h"
#include <cassert>
#include <cwchar>
#include <cstdio>

int main() {
    struct Case {const wchar_t* s; TpEntryRole expected;};
    using R=TpEntryRole;
    const Case checks[]={
        {L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\TouchPTPPortableLoadTest",R::Probe},
        {L"\\Services\\TouchPTP31LoadTest",R::Reject},
        {L"\\REGISTRY\\MACHINE\\SYSTEM\\ControlSet001\\Services\\TOUCHPTPPORTABLE",R::Filter},
        {L"\\Services\\TouchPTPPortable",R::Filter},
        {L"\\Services\\NotTouchPTPPortable",R::Reject},
        {L"\\Services\\TouchPTPPortable1",R::Reject},
        {L"\\Services\\TouchPTPPortableLoadTest\\Parameters",R::Reject},
        {L"\\TouchPTPPortableLoadTest_",R::Reject},
        {L"TouchPTPPortableLoadTest",R::Reject},
        {L"\\Services\\TouchPTPElan",R::Reject},
        {L"\\Services\\TouchPTP32LoadTest",R::Reject},
        {L"",R::Reject}
    };
    for(auto c : checks) assert(TpRole(c.s,static_cast<unsigned>(std::wcslen(c.s)))==c.expected);
    assert(TpRole(nullptr,100)==R::Reject);
    const wchar_t value[]=L"\\TouchPTPPortableLoadTest<unrelated memory>";
    assert(TpRole(value,static_cast<unsigned>(std::wcslen(L"\\TouchPTPPortableLoadTest")))==R::Probe);
    std::puts("Entry service roles passed");
}
