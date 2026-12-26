#include <cassert>
#include <cstdint>
#include <cstdio>
#include <type_traits>
using ULONG=std::uint32_t;
using ULONGLONG=std::uint64_t;
using USHORT=std::uint16_t;
using UCHAR=std::uint8_t;
using BOOLEAN=std::uint8_t;
#include "TouchReport.h"
static_assert(std::is_trivial<TP_SCAN_CLOCK>::value &&
              std::is_standard_layout<TP_SCAN_CLOCK>::value,"KMDF zeroes the clock");

static void standardClock() {
    TP_FRAME f{};
    f.hasScan=1;
    f.scan=0x10001;
    auto t=TpNextTime(0,&f,65535999);
    assert(t==65535 && TpTimeWord(t)==65535);
    f.scan=0x60001;
    t=TpNextTime(t,&f,65536000);
    assert(t==65536 && TpTimeWord(t)==0);
    t=TpNextTime(t,&f,65536001);
    assert(t==65537 && TpTimeWord(t)==1);
    assert(TpNextTime(t,nullptr,0)==65538);
    f.scan=1234; f.useSensorTime=1;
    assert(TpNextTime(t,&f,30000000)==1234);
    f.scan=0; assert(TpNextTime(65535,&f,990000)==0);
    f.hasScan=0; f.useSensorTime=0;
    assert(TpNextTime(10,&f,25000)==25);
    assert(TpTimeWord(0x100000003ULL)==3);
}

static void fallback() {
    TP_SCAN_CLOCK c{};
    auto step=[&](ULONG raw,ULONGLONG host,bool eligible,bool sensor,ULONGLONG expected) {
        const auto previous=c.ticks;
        const auto t=c.next(raw,host*1000u+543u,eligible);
        assert(t>previous && t==expected && t==c.ticks && c.usedSensor==sensor);
    };
    step(1000,10000,false,false,10000); // Unverified source.
    step(1069,10071,false,false,10071);
    step(1138,10143,true,false,10143);   // First trusted sample anchors to host.
    step(1207,10215,true,true,10212);
    step(1276,10215,true,true,10281);    // Batched reports may share one arrival.
    step(1276,10350,true,false,10350);   // Repeat.
    step(1207,10421,true,false,10421);   // Backwards, away from a wrap.
    step(1276,10490,true,true,10490);
    step(0x70000000u,10561,true,false,10561);
    step(0x70000045u,10630,true,true,10630);
    step(0x7000008au,10629,true,false,10631); // Backward host value.
    step(0x700000cfu,11629,true,false,11629); // 100 ms of inactivity.
    step(0,11629,false,false,11630);
    step(69,11702,true,false,11702);
    step(138,11773,true,true,11771);
    c.idle();
    assert(!c.primed && !c.usedSensor);
    step(207,11773,true,false,11773);
    c.idle();
    step(276,11773,true,false,11774);
    c={};
    step(50,1000,true,false,1000);
    step(100,1110,true,true,1050);
    step(150,1220,true,true,1100);
    step(200,1330,true,true,1150);
    step(250,1440,true,false,1440); // Slow sensor drift accumulates past 20 ms.
    step(320,1511,true,true,1510);
    step(700,1580,true,false,1580); // Fast sensor, ahead of host by >20 ms.
    step(1700,2510,true,false,2510); // Jump of 100 ms, even with small skew.
}

static void wraps() {
    for(unsigned width=31;width<=32;++width) {
        const auto start=static_cast<ULONG>((1ULL<<width)-32u);
        TP_SCAN_CLOCK c{};
        assert(c.next(start,65500000,true)==65500 && !c.usedSensor);
        auto t=c.next(37,65578000,true);
        assert(c.usedSensor && t==65569 && TpTimeWord(t)==33);
        assert(c.next(106,65645000,true)==65638 && c.usedSensor);
    }
}

static void measuredSpan() {
    // Similar to the measured 381 intervals over 2.628 s. Host arrival
    // jitter is synthetic. The sensor advances by 26,266 ticks over the run.
    constexpr ULONGLONG base=0x10000ffffULL;
    TP_SCAN_CLOCK c{};
    Mapper slots{};
    TP_FRAME f{};
    f.count=f.hasScan=1;
    f.fingers[0]={63,3000,4000,1,1};
    for(ULONG i=0;i<=381;++i) {
        const ULONG elapsed=(i*26266u)/381u;
        f.scan=0xfffff000u+elapsed;
        const auto host=base+(i*26280u)/381u+(i*29u)%48u;
        const auto previous=c.ticks;
        const auto time=c.next(f.scan,host*1000u,true);
        assert(c.usedSensor==(i>0) && time==base+elapsed);
        TP_REPORT report{};
        assert(TpBuildReport(slots,&f,previous,time*1000u,report));
        assert(report.bytes[28]==1 && report.ticks==time);
        assert(report.bytes[26]==(time&255u) && report.bytes[27]==((time>>8)&255u));
    }
}

int main() {
    standardClock();
    fallback();
    wraps();
    measuredSpan();
    std::puts("ClockTests passed");
}
