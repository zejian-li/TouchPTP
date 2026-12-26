#pragma once
// Shared by the kernel VHF adapter and the foreground diagnostic. Caller
// supplies the platform ULONG, USHORT, UCHAR, BOOLEAN and ULONGLONG types.
#include "TouchFrame.h"
#include "TouchClock.h"
#include "../Mapper.h"

constexpr UCHAR TpPadReportId=1;
constexpr unsigned TpMaxContacts=5;
constexpr unsigned TpReportBytes=1+TpMaxContacts*5+2+1+1;
static_assert(TpReportBytes==30,"Unexpected report size");
struct TP_REPORT {
    UCHAR bytes[TpReportBytes];
    ULONGLONG ticks;
};

inline void TpPut16(UCHAR* p, ULONG value) {
    p[0]=static_cast<UCHAR>(value);
    p[1]=static_cast<UCHAR>(value>>8);
}

// Build one report from one complete frame. Use a copy of the slot state so
// the kernel can commit the new state only after a successful submission.
// A null frame means a forced release. A zero count at byte 28 means no
// report to submit. Never emit a mouse click or a physical button press.
inline bool TpBuildReport(Mapper& next,const TP_FRAME* frame,ULONGLONG previous,
                          ULONGLONG arrival100ns,TP_REPORT& out) {
    out={};
    out.ticks=previous;
    out.bytes[0]=TpPadReportId;
    Finger source[16];
    const ULONG count=frame ? frame->count : 0;
    if(count>16) return false;
    for(ULONG i=0;i<count;++i) {
        const auto& f=frame->fingers[i];
        if(f.x>65535 || f.y>65535) return false;
        for(ULONG j=0;j<i;++j) if(f.id==frame->fingers[j].id) return false;
        source[i]={static_cast<unsigned>(f.id),static_cast<int>(f.x),static_cast<int>(f.y),
                   f.down!=0,f.confident!=0};
    }
    Sample points[TpMaxContacts]{};
    const int used=next.map(count ? source : nullptr,static_cast<int>(count),points);
    if(!used) return true;
    for(int i=0;i<used;++i) {
        auto* p=out.bytes+1+i*5;
        const auto& c=points[i];
        p[0]=static_cast<UCHAR>((c.slot<<2) | (c.down ? 2u : 0u) |
                                  (c.confident && frame ? 1u : 0u));
        TpPut16(p+1,static_cast<ULONG>(c.x));
        TpPut16(p+3,static_cast<ULONG>(c.y));
    }
    out.ticks=TpNextTime(previous,frame,arrival100ns);
    TpPut16(out.bytes+26,TpTimeWord(out.ticks));
    out.bytes[28]=static_cast<UCHAR>(used);
    return true;
}
