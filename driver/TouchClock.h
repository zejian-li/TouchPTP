#pragma once
#include "TouchFrame.h"

// The caller must independently verify the ELAN9008 Col01 hardware ID. This
// gate narrows that match to the descriptor whose 100 us tick was measured
// on the Z13. An unlabelled counter on another layout is only a frame key.
// Template form keeps the clock usable without the Windows HID headers.
template<class Parser>
inline bool TpElanScanLayout(const Parser& p) {
    if(!p.ready || !p.hasScan || p.useSensorTime || p.scanBits!=32 ||
       p.reportId!=1 || p.reportBytes!=61 || p.slots!=5 || p.countMax!=127 ||
       p.caps.UsagePage!=13 || p.caps.Usage!=4 ||
       p.caps.NumberInputValueCaps!=27 || p.caps.NumberInputButtonCaps!=5 ||
       p.caps.NumberInputDataIndices!=32 || p.caps.NumberLinkCollectionNodes!=6 ||
       p.caps.FeatureReportByteLength!=257) return false;
    for(unsigned i=0;i<5;++i) {
        const auto& c=p.slot[i];
        if(c.link!=i+1 || c.order!=6*i+1 || !c.tip || c.confidence ||
           c.idMax!=63 || c.xLo || c.yLo || c.xHi!=3408 || c.yHi!=2064 ||
           c.xCount!=2 || c.yCount!=2) return false;
    }
    // TpParserInit already established unique scan, count and axis usages.
    // Inspect their metadata by usage rather than assuming enumeration order.
    unsigned matched=0;
    for(unsigned i=0;i<27;++i) {
        const auto& v=p.values[i];
        if(v.IsRange || v.IsAlias || v.ReportID!=1) return false;
        const auto usage=v.NotRange.Usage;
        if(v.UsagePage==13 && usage==0x56) {
            if(v.LinkCollection || v.BitSize!=32 || v.ReportCount!=1 ||
               v.LogicalMin || v.LogicalMax!=2147483647 || v.Units || v.UnitsExp)
                return false;
            ++matched;
        } else if(v.UsagePage==1 && (usage==0x30 || usage==0x31)) {
            if(v.BitSize!=16 || v.ReportCount!=2 || v.PhysicalMin ||
               v.PhysicalMax!=(usage==0x30 ? 288 : 180) ||
               v.Units!=0x11 || (v.UnitsExp&15u)!=15u) return false;
            ++matched;
        }
    }
    return matched==11;
}

// Zero-initialize one POD per stream. Use only on complete frames. Inputs
// are a raw sensor counter and a monotonic host clock in 100 ns units.
// Output stays in full 100 us ticks until the wire report is serialized.
struct TP_SCAN_CLOCK {
    ULONGLONG ticks, lastArrival;
    ULONG lastRaw;
    bool primed, usedSensor;

    void idle() {
        primed=usedSensor=false;
        lastRaw=0;
        lastArrival=0;
    }

    ULONGLONG next(ULONG raw,ULONGLONG arrival100ns,bool elan32) {
        // The observed scan interval is about 6.9 ms. Allow a short batch of
        // reports in one host tick, but re-anchor after a 100 ms pause or if
        // the accumulated clock offset exceeds 20 ms. No waiting or replay.
        constexpr ULONG gap=1000, skew=200;
        const ULONGLONG host=arrival100ns/1000u;
        ULONGLONG result=host>ticks ? host : ticks+1;
        usedSensor=false;
        if(elan32 && primed && host>=lastArrival && host-lastArrival<gap) {
            // The descriptor declares a 31-bit maximum in a 32-bit field.
            // Accept either roll only when the elapsed interval is plausible.
            const ULONG delta=raw<lastRaw && lastRaw<=0x7fffffffu
                ? (0x80000000u-lastRaw)+raw : static_cast<ULONG>(raw-lastRaw);
            if(delta && delta<gap) {
                const ULONGLONG predicted=ticks+delta;
                const ULONGLONG offset=predicted>=host ? predicted-host : host-predicted;
                if(offset<=skew) {
                    result=predicted;
                    usedSensor=true;
                }
            }
        }
        // Every fallback becomes a new baseline. A missing or unverified
        // counter cannot seed a subsequent sensor delta.
        primed=elan32;
        lastRaw=raw;
        lastArrival=host;
        ticks=result;
        return result;
    }
};

// The NT interrupt clock is in 100 ns units. The Precision Touchpad wire
// protocol requires 100 us units. Round down and ensure forward progress for
// consecutive arrivals in the same quantum. A standard 16-bit counter passes
// through verbatim. The ELAN adapter supplies its effective arrival time.
inline ULONGLONG TpNextTime(ULONGLONG previous, const TP_FRAME* sensor, ULONGLONG arrival100ns) {
    if(!sensor) return previous+1;
    if(sensor->hasScan && sensor->useSensorTime) return sensor->scan;
    const ULONGLONG arrivalTicks=arrival100ns/1000u;
    return arrivalTicks>previous ? arrivalTicks : previous+1;
}
inline USHORT TpTimeWord(ULONGLONG ticks) {
    return static_cast<USHORT>(ticks & 0xffffu);
}
