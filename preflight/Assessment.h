#pragma once
// Shared diagnostic labels. Neither probe changes the reviewed list.
#include "../driver/TouchClock.h"
#include "../driver/TouchProfile.h"

namespace assessment {
inline const wchar_t* fitText(TP_FIT fit) {
    switch(fit) {
    case TP_FIT::Candidate: return L"candidate for profile review";
    case TP_FIT::MixedInput: return L"mixed or additional controls, unsafe to clear the entire report";
    case TP_FIT::TooFew: return L"contact count or ID range cannot encode the five-finger escape";
    case TP_FIT::NeedsScan: return L"multi-packet contact frames need a common scan time";
    case TP_FIT::Unsupported: break;
    }
    return L"unsupported layout";
}

// Convert HID SI linear centimetres or English linear inches to 0.1 mm.
// The signed decimal exponent is represented by its low nibble. Accept
// sign-extended exponents too. Widen before subtracting signed LONGs.
inline unsigned span10(const HIDP_VALUE_CAPS& v) {
    if(v.PhysicalMax<=v.PhysicalMin || (v.Units!=0x11 && v.Units!=0x13)) return 0;
    int exponent=static_cast<int>(v.UnitsExp&15u);
    if(exponent>=8) exponent-=16;
    if(v.UnitsExp>15 && v.UnitsExp!=static_cast<ULONG>(exponent)) return 0;
    const auto span=static_cast<long long>(v.PhysicalMax)-v.PhysicalMin;
    ULONGLONG n=static_cast<ULONGLONG>(span)*(v.Units==0x11 ? 100u : 254u), d=1;
    // The full 32-bit physical span, times 254, times 10^7 fits uint64.
    for(int e=0;e<exponent;++e) n*=10u;
    for(int e=0;e>exponent;--e) d*=10u;
    n=(n+d/2u)/d;
    return n && n<=32767 ? static_cast<unsigned>(n) : 0;
}

struct Size { unsigned x=0,y=0; };
inline Size dimensions(const TP_PARSER& parser) {
    if(!parser.ready || !parser.slots || parser.slots>16 || parser.caps.NumberInputValueCaps>192)
        return {};
    Size result{};
    for(unsigned i=0;i<parser.slots;++i) {
        Size pair{};
        for(unsigned j=0;j<parser.caps.NumberInputValueCaps;++j) {
            const auto& c=parser.values[j];
            if(c.UsagePage!=1 || c.LinkCollection!=parser.slot[i].link) continue;
            const bool x=tp_hid_detail::contains(c,0x30),y=tp_hid_detail::contains(c,0x31);
            if(!x && !y) continue;
            const unsigned v=span10(c);
            if(!v || (x && pair.x) || (y && pair.y)) return {};
            if(x) pair.x=v;
            if(y) pair.y=v;
        }
        if(!pair.x || !pair.y || (i && (pair.x!=result.x || pair.y!=result.y))) return {};
        result=pair;
    }
    return result;
}
} // namespace assessment
