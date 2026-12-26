// Build from preflight/ with g++ -std=c++17 -Wall -Wextra -Werror GeometryTests.cpp
#include <initializer_list>
#define main simulated_parser_tests_main
#include "../hid/TouchParserTests.cpp"
#undef main
using ULONGLONG=std::uint64_t;
#include "Assessment.h"

int main() {
    TP_PARSER p{};
    CHECK(!assessment::dimensions(p).x);
    auto z=elanLayout();
    CHECK(TpParserInit(&p,&z)==0);
    const auto measured=assessment::dimensions(p);
    CHECK(measured.x==2880 && measured.y==1800);
    p.values[3].PhysicalMax=289;
    CHECK(!assessment::dimensions(p).x);
    auto scalar=layout();
    CHECK(TpParserInit(&p,&scalar)==0);
    CHECK(!assessment::dimensions(p).x);
    for(const unsigned i:{3u,4u,6u,7u}) {
        auto& c=p.values[i];
        c.Units=0x13; c.UnitsExp=0xe; c.PhysicalMin=10;
        c.PhysicalMax=(i==3 || i==6) ? 1215 : 916;
    }
    const auto inches=assessment::dimensions(p);
    CHECK(inches.x==3061 && inches.y==2301);
    auto& a=p.values[3];
    a.UnitsExp=0xfffffffeu;
    CHECK(assessment::span10(a)==3061);
    a.UnitsExp=0x1e;
    CHECK(!assessment::span10(a));
    a.UnitsExp=0xe; a.Units=0x1001;
    CHECK(!assessment::dimensions(p).x);
    a.Units=0x11; a.PhysicalMax=a.PhysicalMin;
    CHECK(!assessment::span10(a));
    a.PhysicalMax=2147483647; a.PhysicalMin=-2147483647-1;
    a.Units=0x13; a.UnitsExp=7;
    CHECK(!assessment::span10(a));
    std::puts("Geometry tests passed for cm, inches, signed exponents and invalid dimensions.");
}
