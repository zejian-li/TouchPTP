#pragma once
// Shared, allocation-free policy for the diagnostic and the KMDF filter.
// Include after TouchParser.h and TouchClock.h. Only run full profile lookup
// during device preparation. The hot path needs just the transform flags.
struct TP_PROFILE {
    const wchar_t* hardwareId;
    USHORT vid,pid;
    USHORT width10,height10; // output coordinates in tenths of a millimetre
    UCHAR transform;         // first swap X/Y, then invert output X and/or Y
    ULONGLONG layoutTag;     // diagnostic compatibility check, never a trust boundary
    bool z13;
};

enum class TP_FIT { Candidate, Unsupported, TooFew, NeedsScan, MixedInput };

// Report neutralization clears the entire matching payload. Even a parseable
// frame cannot be routed if unrelated usages share the same report. Admit
// plain finger reports only. New usages require review, even on a known VID.
inline TP_FIT TpProtocolFit(const TP_PARSER& p) {
    if(!p.ready || !p.slots || p.slots>16 || p.caps.NumberInputValueCaps>192 ||
       p.caps.NumberInputButtonCaps>80) return TP_FIT::Unsupported;
    if(p.countMax<5 || p.slot[0].idMax<4) return TP_FIT::TooFew;
    if(p.slots<5 && !p.hasScan) return TP_FIT::NeedsScan;
    for(unsigned i=0;i<p.caps.NumberInputValueCaps;++i) {
        const auto& c=p.values[i];
        if(c.IsAlias || !c.IsAbsolute || c.ReportID!=p.reportId) return TP_FIT::MixedInput;
        if(!c.LinkCollection) {
            if(c.UsagePage!=13 || c.IsRange ||
               (c.NotRange.Usage!=0x54 && c.NotRange.Usage!=0x56)) return TP_FIT::MixedInput;
            continue;
        }
        bool known=false;
        for(unsigned j=0;j<p.slots;++j) known|=p.slot[j].link==c.LinkCollection;
        if(!known || c.LinkUsagePage!=13 || c.LinkUsage!=0x22) return TP_FIT::MixedInput;
        if(c.UsagePage==1) {
            if(c.IsRange ? (c.Range.UsageMin!=0x30 || c.Range.UsageMax!=0x31)
                         : (c.NotRange.Usage!=0x30 && c.NotRange.Usage!=0x31)) return TP_FIT::MixedInput;
        } else {
            if(c.UsagePage!=13 || c.IsRange || c.ReportCount!=1) return TP_FIT::MixedInput;
            const auto u=c.NotRange.Usage;
            if(u!=0x51 && u!=0x48 && u!=0x49 && u!=0x30) return TP_FIT::MixedInput; // ID, width, height, pressure
        }
    }
    for(unsigned i=0;i<p.caps.NumberInputButtonCaps;++i) {
        const auto& c=p.buttons[i];
        bool known=false;
        for(unsigned j=0;j<p.slots;++j) known|=p.slot[j].link==c.LinkCollection;
        if(!known || c.ReportID!=p.reportId || c.IsAlias || !c.IsAbsolute ||
           c.LinkUsagePage!=13 || c.LinkUsage!=0x22 || c.UsagePage!=13 || c.IsRange ||
           (c.NotRange.Usage!=0x42 && c.NotRange.Usage!=0x47 && c.NotRange.Usage!=0x32))
            return TP_FIT::MixedInput;
    }
    return TP_FIT::Candidate;
}

// FNV-1a, version 1. Hash little-endian 32-bit integers in HidP cap order.
// Ignore all reserved bytes, padding and kernel/process-specific pointers.
// This detects accidental descriptor changes. It cannot authenticate hardware.
inline ULONGLONG TpLayoutTag(const TP_PARSER& p) {
    if(!p.ready || p.caps.NumberInputValueCaps>192 || p.caps.NumberInputButtonCaps>80) return 0;
    ULONGLONG h=14695981039346656037ULL;
    auto put=[&](ULONG value) {
        for(unsigned k=0;k<4;++k) {
            h^=value&255u;
            h*=1099511628211ULL;
            value>>=8;
        }
    };
    put(1);
    put(p.caps.UsagePage); put(p.caps.Usage); put(p.reportId); put(p.reportBytes);
    put(p.caps.FeatureReportByteLength); put(p.caps.NumberLinkCollectionNodes);
    put(p.caps.NumberInputDataIndices); put(p.caps.NumberInputValueCaps);
    put(p.caps.NumberInputButtonCaps);
    auto common=[&](const auto& c) {
        put(c.UsagePage); put(c.ReportID); put(c.LinkCollection); put(c.LinkUsagePage);
        put(c.LinkUsage); put(c.IsAbsolute); put(c.IsRange); put(c.IsAlias);
        if(c.IsRange) {
            put(c.Range.UsageMin); put(c.Range.UsageMax);
            put(c.Range.DataIndexMin); put(c.Range.DataIndexMax);
        } else { put(c.NotRange.Usage); put(c.NotRange.DataIndex); }
    };
    for(unsigned i=0;i<p.caps.NumberInputValueCaps;++i) {
        const auto& c=p.values[i];
        common(c); put(c.BitSize); put(c.ReportCount);
        put(static_cast<ULONG>(c.LogicalMin)); put(static_cast<ULONG>(c.LogicalMax));
        put(static_cast<ULONG>(c.PhysicalMin)); put(static_cast<ULONG>(c.PhysicalMax));
        put(c.Units); put(c.UnitsExp);
    }
    for(unsigned i=0;i<p.caps.NumberInputButtonCaps;++i) common(p.buttons[i]);
    return h;
}

inline bool TpIsExactId(const wchar_t* a,const wchar_t* b) {
    if(!a || !b || !*a) return false;
    auto lower=[](wchar_t c) { return c>=L'A' && c<=L'Z' ? static_cast<wchar_t>(c+32) : c; };
    while(*a && *b && lower(*a)==lower(*b)) {++a;++b;}
    return !*a && !*b;
}

// The device supplies a bounded MULTI_SZ. Reject malformed or ambiguous
// matches. Never match a CompatibleID, prefix, vendor family, or usage.
template<unsigned N>
inline const TP_PROFILE* TpFindBinding(const wchar_t* ids,ULONG n,const TP_PROFILE (&table)[N]) {
    if(!ids || n<3 || ids[n-1] || ids[n-2]) return nullptr;
    const TP_PROFILE* found=nullptr;
    ULONG start=0;
    while(start<n && ids[start]) {
        ULONG end=start;
        while(end<n && ids[end]) ++end;
        if(end>=n) return nullptr;
        for(unsigned i=0;i<N;++i) {
            if(TpIsExactId(ids+start,table[i].hardwareId)) {
                if(found && found!=&table[i]) return nullptr;
                found=&table[i];
            }
        }
        start=end+1;
    }
    while(start<n) if(ids[start++]) return nullptr;
    return found;
}

inline bool TpAllow(const TP_PROFILE& rule,USHORT vendor,USHORT product,const TP_PARSER& p) {
    if(!vendor || rule.vid!=vendor || !rule.width10 || !rule.height10 ||
       rule.width10>32767 || rule.height10>32767 || rule.transform>7 ||
       TpProtocolFit(p)!=TP_FIT::Candidate) return false;
    if(rule.z13) {
        // Only this previously measured controller may use unlabelled 32-bit
        // scan deltas. Keep the original detailed Z13 descriptor check.
        return TpIsExactId(rule.hardwareId,L"HID\\VEN_ELAN&DEV_9008&Col01") &&
               vendor==0x04f3 && !rule.pid && !rule.layoutTag && !rule.transform &&
               rule.width10==2880 && rule.height10==1800 && TpElanScanLayout(p);
    }
    return product && product==rule.pid && rule.layoutTag && rule.layoutTag==TpLayoutTag(p);
}


// WCOM511A Col01 reports five 16-bit contact IDs but declares 0..1 for
// each. The 0.5.1 same-packet comparison on the X1 showed actual IDs above
// 1 in 322/490 complete frames. This correction runs once per preparation.
// Preserve the full HID caps and the layout tag. Only the parser's decoded
// ID bounds change. The caller must have selected the exact hardware ID.
inline bool TpWacom511aIds(TP_PARSER& p, USHORT vid, USHORT pid) {
    if (vid!=0x056a || pid!=0x511a || !p.ready || p.expected || p.pending.count ||
        p.caps.UsagePage!=13 || p.caps.Usage!=4 ||
        p.reportId!=0x0c || p.reportBytes!=40 || p.slots!=5 || p.countMax!=255 ||
        !p.hasScan || p.scanBits!=16 || p.useSensorTime ||
        p.caps.NumberInputValueCaps!=17 || p.caps.NumberInputButtonCaps!=10 ||
        TpLayoutTag(p)!=0xE48EB45D78B2848DULL) return false;
    for (unsigned i=0;i<5;++i) {
        const auto& slot=p.slot[i];
        if (slot.idMax!=1 || !slot.tip || !slot.confidence ||
            slot.xCount!=1 || slot.yCount!=1 || slot.xLo || slot.yLo ||
            slot.xHi!=10976 || slot.yHi!=7316) return false;
        unsigned matches=0;
        for (unsigned j=0;j<p.caps.NumberInputValueCaps;++j) {
            const auto& v=p.values[j];
            if (v.LinkCollection==slot.link && v.UsagePage==13 && !v.IsRange &&
                v.NotRange.Usage==0x51 && v.NotRange.DataIndex==slot.order &&
                v.BitSize==16 && v.ReportCount==1 && v.LogicalMin==0 && v.LogicalMax==1)
                ++matches;
        }
        if (matches!=1) return false;
    }
    // A contact ID is a key. Never index a buffer or shift a bit by its value.
    for (unsigned i=0;i<5;++i) p.slot[i].idMax=0xffffu;
    if (TpProtocolFit(p)==TP_FIT::Candidate) return true;
    for (unsigned i=0;i<5;++i) p.slot[i].idMax=1;
    return false;
}

// Run once on a newly initialized parser. Rejection leaves the original
// bounds intact. No PID-only, usage-only, or manufacturer-wide exception.
inline bool TpPrepareProfile(const TP_PROFILE& rule,USHORT vendor,USHORT product,TP_PARSER& p) {
    if(!TpIsExactId(rule.hardwareId,L"HID\\VEN_WCOM&DEV_511A&Col01"))
        return TpAllow(rule,vendor,product,p);
    if(rule.z13 || rule.vid!=0x056a || rule.pid!=0x511a ||
       rule.layoutTag!=0xE48EB45D78B2848DULL ||
       rule.width10!=2744 || rule.height10!=1829 || rule.transform ||
       !TpWacom511aIds(p,vendor,product)) return false;
    if(TpAllow(rule,vendor,product,p)) return true;
    for(unsigned i=0;i<5;++i) p.slot[i].idMax=1;
    return false;
}

inline void TpOrient(TP_FRAME& frame,UCHAR flags) {
    if(!flags || frame.count>16) return;
    for(ULONG i=0;i<frame.count;++i) {
        auto& f=frame.fingers[i];
        if(flags&1) { const ULONG old=f.x; f.x=f.y; f.y=old; }
        if(flags&2) f.x=65535u-f.x;
        if(flags&4) f.y=65535u-f.y;
    }
}
