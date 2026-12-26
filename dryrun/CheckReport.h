#pragma once
#include "../driver/TouchReport.h"

namespace live {
// Decode each just-encoded packet independently. Source frames are never
// written to disk or sent to VHF. The only history is the current finger state.
struct CheckReport {
    Mapper mapping{};
    ULONGLONG ticks=0;
    unsigned encoded=0, down=0, lifts=0, peak=0, invalid=0, active=0, interrupted=0;
    unsigned mask=0;
    USHORT lastX[5]{},lastY[5]{};

    static unsigned word(const UCHAR* p) {
        return static_cast<unsigned>(p[0])+(static_cast<unsigned>(p[1])<<8);
    }
    void resetState() {
        mapping=Mapper{};
        mask=0; ticks=0;
        for(int i=0;i<5;++i) lastX[i]=lastY[i]=0;
    }
    void interrupt() {
        if(mask) ++interrupted;
        resetState();
        active=0;
    }
    bool check(const TP_REPORT& r) {
        const auto* b=r.bytes;
        const unsigned n=b[28];
        if(b[0]!=1 || !n || n>5 || b[29]!=0 || word(b+26)!=(r.ticks&0xffffu)) return false;
        unsigned present=0, next=0, held=0, released=0;
        for(unsigned j=0;j<n;++j) {
            const auto* p=b+1+5*j;
            const unsigned id=p[0]>>2;
            if(id>=5 || (present&(1u<<id))) return false;
            const unsigned bit=1u<<id;
            present|=bit;
            const unsigned x=word(p+1),y=word(p+3);
            if(p[0]&2u) {
                next|=bit;
                lastX[id]=static_cast<USHORT>(x);
                lastY[id]=static_cast<USHORT>(y);
                ++held;
            } else {
                if(!(mask&bit) || x!=lastX[id] || y!=lastY[id]) return false;
                ++released;
            }
        }
        if((mask&present)!=mask || static_cast<unsigned>(mapping.active())!=held) return false;
        mask=next;
        ticks=r.ticks;
        ++encoded;
        if(held) ++down;
        if(peak<held) peak=held;
        lifts+=released;
        active=held;
        return true;
    }
    void frame(const TP_FRAME* in,ULONGLONG arrival) {
        TP_REPORT r{};
        if(!TpBuildReport(mapping,in,ticks,arrival,r) ||
           (r.bytes[28] ? !check(r) : (mask!=0 || mapping.active()!=0))) {
            ++invalid;
            interrupt();
        }
    }
};
}
