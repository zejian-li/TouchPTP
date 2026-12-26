#pragma once
// Shared by the read-only Windows probe and the KMDF driver's read-completion path.
// Include after Windows HID parser declarations and driver/TouchFrame.h.
// Keep TP_PARSER and the preparsed collection data in nonpaged storage for the
// life of the parser. Never put TP_PARSER on the kernel stack. Serialize calls.
// No allocation, I/O, CRT, finalizers or runtime C++ library dependencies.
//
// Device protocol references:
// https://learn.microsoft.com/windows-hardware/design/component-guidelines/touchscreen-required-hid-top-level-collections
// https://learn.microsoft.com/windows-hardware/design/component-guidelines/selecting-packet-reporting-modes-in-multitouch-devices
// https://learn.microsoft.com/windows-hardware/drivers/ddi/hidpi/nf-hidpi-hidp_getusagevalue

enum TP_PARSE { TpUnrelated, TpInvalid, TpPartial, TpComplete };
enum TP_LAYOUT_ERROR {
    TpLayoutOK, TpBadCollection, TpCapsLimit, TpCapsFailure,
    TpBadCount, TpBadScan, TpBadId, TpBadAxis, TpBadButton,
    TpAmbiguous, TpNoSlots, TpInconsistent, TpAdditionalInput
};
struct TP_SLOT {
    USHORT link, order;
    ULONG idMax, xLo, xHi, yLo, yHi;
    UCHAR xCount, yCount;
    BOOLEAN tip, confidence;
};
struct TP_PARSER {
    PHIDP_PREPARSED_DATA ppd;                       // borrowed
    HIDP_CAPS caps;
    HIDP_VALUE_CAPS values[192];
    HIDP_BUTTON_CAPS buttons[80];
    TP_SLOT slot[16];
    USHORT slots, reportBytes;
    UCHAR reportId;
    UCHAR scanBits;
    BOOLEAN ready, hasScan, useSensorTime;
    ULONG countMax;
    TP_LAYOUT_ERROR layoutError;
    ULONG expected, scan;
    TP_FRAME pending;
};

inline void TpParserReset(TP_PARSER* s) {
    s->expected=0;
    s->scan=0;
    s->pending.count=0;
}

namespace tp_hid_detail {
inline NTSTATUS reject(TP_PARSER* s, TP_LAYOUT_ERROR e) {
    s->layoutError=e;
    s->ready=0;
    return static_cast<NTSTATUS>(-1073741637L); // STATUS_NOT_SUPPORTED
}
template<class T> inline bool contains(const T& c, USHORT usage) {
    return c.IsRange ? (usage>=c.Range.UsageMin && usage<=c.Range.UsageMax)
                     : c.NotRange.Usage==usage;
}
inline bool validScalar(const HIDP_VALUE_CAPS& c) {
    if(c.IsAlias || !c.IsAbsolute || c.LogicalMin<0 || c.LogicalMax<=c.LogicalMin ||
       c.BitSize==0 || c.BitSize>32 || c.ReportCount==0) return false;
    return c.BitSize==32 || static_cast<ULONG>(c.LogicalMax) < (1UL << c.BitSize);
}
inline TP_SLOT* slotFor(TP_PARSER* s, USHORT link) {
    for(USHORT i=0;i<s->slots;++i) if(s->slot[i].link==link) return s->slot+i;
    return nullptr;
}
inline bool value(TP_PARSER* s,PUCHAR report, USHORT link, USHORT page,
                  USHORT usage, ULONG* output) {
    return HidP_GetUsageValue(HidP_Input,page,link,usage,output,s->ppd,
        reinterpret_cast<PCHAR>(report),s->reportBytes)==HIDP_STATUS_SUCCESS;
}
inline ULONG normalize(ULONG value,ULONG low,ULONG high) {
    // Limit the supported axis to 16 bits, so the product and rounding fit in ULONG.
    const ULONG span=high-low;
    return static_cast<ULONG>(((value-low)*65535UL+span/2)/span);
}
inline bool finger(TP_PARSER* s,PUCHAR report,const TP_SLOT& c,TP_FINGER* f) {
    USAGE enabled[16]{};
    ULONG n=16, x=0, y=0;
    if(HidP_GetUsages(HidP_Input,0x0d,c.link,enabled,&n,s->ppd,
                      reinterpret_cast<PCHAR>(report),s->reportBytes)!=HIDP_STATUS_SUCCESS ||
       n>16) return false;
    f->down=0;
    f->confident=c.confidence ? 0 : 1;
    for(ULONG i=0;i<n;++i) {
        if(enabled[i]==0x42) f->down=1;
        if(enabled[i]==0x47) f->confident=1;
    }
    // GetUsageValue returns the first value even for a two-element T/C array.
    // The first value is the intended touch point, the second is the centroid.
    if(!value(s,report,c.link,0x0d,0x51,&f->id) || f->id>c.idMax ||
       !value(s,report,c.link,1,0x30,&x) || x<c.xLo || x>c.xHi ||
       !value(s,report,c.link,1,0x31,&y) || y<c.yLo || y>c.yHi) return false;
    f->x=normalize(x,c.xLo,c.xHi);
    f->y=normalize(y,c.yLo,c.yHi);
    return true;
}
inline TP_PARSE invalid(TP_PARSER* s) {
    TpParserReset(s);
    return TpInvalid;
}
} // namespace tp_hid_detail

// Validate the OS-supplied collection description before allowing any routing.
// The filter separately verifies the reviewed hardware and descriptor profile.
inline NTSTATUS TpParserInit(TP_PARSER* s,PHIDP_PREPARSED_DATA ppd) {
    using namespace tp_hid_detail;
    if(!s) return static_cast<NTSTATUS>(-1073741811L); // STATUS_INVALID_PARAMETER
    RtlZeroMemory(s,sizeof(*s));
    s->ppd=ppd;
    if(!ppd || HidP_GetCaps(ppd,&s->caps)!=HIDP_STATUS_SUCCESS ||
       s->caps.UsagePage!=0x0d || s->caps.Usage!=4) return reject(s,TpBadCollection);
    s->reportBytes=s->caps.InputReportByteLength;
    USHORT nv=s->caps.NumberInputValueCaps, nb=s->caps.NumberInputButtonCaps;
    if(s->reportBytes<2 || s->reportBytes>1024 || !nv || nv>192 || !nb || nb>80)
        return reject(s,TpCapsLimit);
    if(HidP_GetValueCaps(HidP_Input,s->values,&nv,ppd)!=HIDP_STATUS_SUCCESS ||
       nv!=s->caps.NumberInputValueCaps ||
       HidP_GetButtonCaps(HidP_Input,s->buttons,&nb,ppd)!=HIDP_STATUS_SUCCESS ||
       nb!=s->caps.NumberInputButtonCaps) return reject(s,TpCapsFailure);

    // Usage 0x54 is the report-level contact count. Require exactly one format.
    for(USHORT i=0;i<nv;++i) {
        const auto& c=s->values[i];
        if(c.UsagePage!=0x0d || !contains(c,0x54)) continue;
        if(s->reportId || !c.ReportID || c.LinkCollection || c.IsRange ||
           !validScalar(c) || c.ReportCount!=1 || c.LogicalMin!=0)
            return reject(s,TpBadCount);
        s->reportId=c.ReportID;
        s->countMax=static_cast<ULONG>(c.LogicalMax);
    }
    if(!s->reportId) return reject(s,TpBadCount);
    for(USHORT i=0;i<nv;++i) {
        const auto& c=s->values[i];
        if(c.ReportID!=s->reportId) return reject(s,TpAdditionalInput);
        if(c.UsagePage!=0x0d) continue;
        if(contains(c,0x56)) {
            if(s->hasScan || c.LinkCollection || c.IsAlias || c.IsRange ||
               (c.BitSize!=16 && c.BitSize!=32) || c.ReportCount!=1)
                return reject(s,TpBadScan);
            s->hasScan=1;
            s->scanBits=static_cast<UCHAR>(c.BitSize);
            // A vendor can expose a usable frame key without declaring the
            // hardware tick duration. Only reuse a standard 16-bit, 100 us
            // counter for PTP output. HID exponent -4 is encoded as 0xC.
            s->useSensorTime=static_cast<BOOLEAN>(c.BitSize==16 &&
                c.Units==0x1001 && (c.UnitsExp & 0x0f)==0x0c &&
                c.LogicalMin==0 && c.LogicalMax==65535);
        }
        if(!contains(c,0x51)) continue;
        if(!c.LinkCollection || c.LinkUsagePage!=0x0d || c.LinkUsage!=0x22 ||
           c.IsRange || !validScalar(c) || c.ReportCount!=1 || c.LogicalMin!=0 ||
           s->slots==16 || slotFor(s,c.LinkCollection)) return reject(s,TpBadId);
        TP_SLOT& slot=s->slot[s->slots++];
        slot.link=c.LinkCollection;
        slot.order=c.NotRange.DataIndex;
        slot.idMax=static_cast<ULONG>(c.LogicalMax);
    }
    if(!s->slots) return reject(s,TpNoSlots);
    // Use the sequence of contact-ID data indices, not link list traversal
    // order, which can run backwards. Require distinct, consistent slots.
    for(USHORT i=1;i<s->slots;++i) {
        TP_SLOT temp=s->slot[i];
        USHORT j=i;
        while(j && s->slot[j-1].order>temp.order) {
            s->slot[j]=s->slot[j-1];
            --j;
        }
        if(j && s->slot[j-1].order==temp.order) return reject(s,TpAmbiguous);
        s->slot[j]=temp;
    }
    for(USHORT i=0;i<nv;++i) {
        const auto& c=s->values[i];
        if(c.UsagePage==0x0d && (contains(c,0x42) || contains(c,0x47)))
            return reject(s,TpBadButton); // only one-bit HID buttons supported
        if(c.UsagePage!=1 || (!contains(c,0x30) && !contains(c,0x31))) continue;
        TP_SLOT* f=slotFor(s,c.LinkCollection);
        if(!f || !validScalar(c) || c.LogicalMax>65535 || c.ReportCount>2)
            return reject(s,TpBadAxis);
        if(c.IsRange && (c.Range.UsageMin!=0x30 || c.Range.UsageMax!=0x31 ||
                         c.Range.DataIndexMax!=c.Range.DataIndexMin+1))
            return reject(s,TpBadAxis);
        const UCHAR items=c.IsRange ? 1 : static_cast<UCHAR>(c.ReportCount);
        if(contains(c,0x30)) {
            if(f->xCount) return reject(s,TpAmbiguous);
            f->xLo=static_cast<ULONG>(c.LogicalMin);
            f->xHi=static_cast<ULONG>(c.LogicalMax);
            f->xCount=items;
        }
        if(contains(c,0x31)) {
            if(f->yCount) return reject(s,TpAmbiguous);
            f->yLo=static_cast<ULONG>(c.LogicalMin);
            f->yHi=static_cast<ULONG>(c.LogicalMax);
            f->yCount=items;
        }
    }
    for(USHORT i=0;i<nb;++i) {
        const auto& c=s->buttons[i];
        if(c.ReportID!=s->reportId) return reject(s,TpAdditionalInput);
        if(c.UsagePage!=0x0d || (!contains(c,0x42) && !contains(c,0x47))) continue;
        TP_SLOT* f=slotFor(s,c.LinkCollection);
        if(!f || c.IsAlias || !c.IsAbsolute) return reject(s,TpBadButton);
        if(contains(c,0x42)) {
            if(f->tip) return reject(s,TpAmbiguous);
            f->tip=1;
        }
        if(contains(c,0x47)) {
            if(f->confidence) return reject(s,TpAmbiguous);
            f->confidence=1;
        }
    }
    for(USHORT i=0;i<s->slots;++i) {
        const TP_SLOT& f=s->slot[i];
        const TP_SLOT& first=s->slot[0];
        if(!f.tip || !f.xCount || f.xCount!=f.yCount || f.idMax!=first.idMax ||
           f.confidence!=first.confidence || f.xCount!=first.xCount ||
           f.xHi!=first.xHi || f.xLo!=first.xLo || f.yHi!=first.yHi || f.yLo!=first.yLo)
            return reject(s,TpInconsistent);
    }
    s->ready=1;
    return 0;
}

// A hybrid frame spans multiple packets. Only its first packet has nonzero
// contact count. Require a common scan time for any such continuation. A new
// count before completion, or an invalid packet, cancels the entire frame.
inline TP_PARSE TpParseReport(TP_PARSER* s,PUCHAR report,ULONG bytes,TP_FRAME* out) {
    using namespace tp_hid_detail;
    if(out) out->count=0;
    if(!s || !s->ready || !out || !report || !bytes) return TpInvalid;
    if(report[0]!=s->reportId) return TpUnrelated;
    if(bytes!=s->reportBytes) return invalid(s);
    ULONG count=0, scan=0;
    if(!value(s,report,0,0x0d,0x54,&count) || count>16 || count>s->countMax ||
       (s->hasScan && !value(s,report,0,0x0d,0x56,&scan))) return invalid(s);
    out->hasScan=s->hasScan;
    out->useSensorTime=s->useSensorTime;
    out->scan=scan; // preserve the upper half for 32-bit ELAN hybrid packets
    if(s->expected) {
        if(count!=0 || !s->hasScan || scan!=s->scan || s->pending.count>=s->expected)
            return invalid(s);
    } else {
        if(!count) return TpComplete;
        if(count>s->slots && !s->hasScan) return invalid(s);
        s->expected=count;
        s->scan=scan;
        s->pending.count=0;
    }
    for(USHORT i=0;i<s->slots && s->pending.count<s->expected;++i) {
        TP_FINGER f{};
        if(!finger(s,report,s->slot[i],&f)) return invalid(s);
        for(ULONG j=0;j<s->pending.count;++j)
            if(s->pending.fingers[j].id==f.id) return invalid(s);
        s->pending.fingers[s->pending.count++]=f;
    }
    if(s->pending.count<s->expected) return TpPartial;
    out->count=s->pending.count;
    for(ULONG i=0;i<out->count;++i) out->fingers[i]=s->pending.fingers[i];
    TpParserReset(s);
    return TpComplete;
}

// Call only after all previous direct contacts have ended, for matching input
// packets that have been consumed. Keep report ID and exact length intact.
inline void TpNeutralize(TP_PARSER* s,PUCHAR report,ULONG bytes) {
    if(!s || !s->ready || !report || bytes!=s->reportBytes || report[0]!=s->reportId) return;
    RtlZeroMemory(report+1,bytes-1);
}
