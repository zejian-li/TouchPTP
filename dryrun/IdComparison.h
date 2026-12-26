#pragma once
#include "../preflight/WacomTrial.h"

namespace live {
// Counters persist for Copy report. No finger positions, per-contact IDs or
// report buffers are included. The two decoders each have their own state.
struct TrialStats {
    bool enabled=false,heldAndReleased=false;
    unsigned packets=0,strictInvalid=0,strictComplete=0,strictPartial=0;
    unsigned recovered=0,sharedInvalid=0,wideFrames=0,wideSamples=0;
    unsigned ids2to15=0,ids16to255=0,idsAbove255=0;
    unsigned duplicate=0,idRead=0,idWidth=0,axis=0,sequence=0,other=0;
    unsigned fiveFrames=0,changes=0,holdMs=0,postFiveUp=0;
    ULONG firstIdError=0;

    bool confirmed() const {
        return enabled && heldAndReleased && wideFrames && recovered &&
               !sharedInvalid && !changes;
    }
    void describe(wchar_t* out,size_t cap) const {
        if(!out || !cap) return;
        out[0]=0;
        if(!enabled) return;
        const int n=swprintf(out,cap,
            L"Wacom Col01 ID trial, same %u packets. Strict 0..1 complete %u, partial %u, invalid %u. Strict invalid to trial complete %u, both invalid %u.\r\n"
            L"Trial 16-bit IDs above 1 in %u complete frames (%u contact records). ID bands 2..15 = %u, 16..255 = %u, 256..65535 = %u.\r\n"
            L"Main HID and PTP counts use the trial. "
            L"Trial rejection counts by type. ID read %u (first status 0x%08lX), ID width %u, duplicate %u, axes %u, count/scan %u, other %u.\r\n"
            L"Exactly five down %u frames, ID set changes while five down %u, longest stable hold %u ms, all-up after five %u, 1200 ms hold then all-up %ls.\r\n",
            packets,strictComplete,strictPartial,strictInvalid,recovered,sharedInvalid,
            wideFrames,wideSamples,ids2to15,ids16to255,idsAbove255,
            idRead,static_cast<unsigned long>(firstIdError),
            idWidth,duplicate,axis,sequence,other,fiveFrames,changes,holdMs,postFiveUp,
            heldAndReleased ? L"yes" : L"no");
        if(n<0 || static_cast<size_t>(n)>=cap) out[0]=0;
    }
};

// A sparse digitizer may stop reporting during a stationary hold. The
// first frame with fewer fingers bounds its duration. This is observational
// timing on the host. The actual kernel escape timer is never armed here.
struct FiveHold {
    ULONG ids[5]{};
    bool active=false,seen=false,qualified=false;
    LONGLONG start=0;
    void update(TrialStats& stats,const TP_FRAME& frame,unsigned count,
                LONGLONG now,LONGLONG hz) {
        bool wide=false;
        for(ULONG i=0;i<frame.count;++i) {
            const ULONG id=frame.fingers[i].id;
            if(id<=1) continue;
            wide=true;
            ++stats.wideSamples;
            if(id<16) ++stats.ids2to15;
            else if(id<256) ++stats.ids16to255;
            else ++stats.idsAbove255;
        }
        if(wide) ++stats.wideFrames;
        if(count==5) {
            ++stats.fiveFrames;
            seen=true;
            // Compare sets. Slots may change order while the fingers stay down.
            if(active) {
                unsigned matches=0;
                for(ULONG i=0;i<frame.count;++i) if(frame.fingers[i].down)
                    for(unsigned j=0;j<5;++j) if(ids[j]==frame.fingers[i].id) ++matches;
                if(matches!=5) { ++stats.changes; active=false; qualified=false; }
            }
            if(!active) {
                unsigned j=0;
                for(ULONG i=0;i<frame.count && j<5;++i)
                    if(frame.fingers[i].down) ids[j++]=frame.fingers[i].id;
                active=true;
                start=now;
            }
        }
        if(count>5) { *this=FiveHold{}; return; }
        if(active && now>=start && start>=0 && hz>0) {
            const auto dt=now-start;
            const double ms=1000.0*static_cast<double>(dt)/static_cast<double>(hz);
            if(ms<=60000.0 && ms>stats.holdMs) stats.holdMs=static_cast<unsigned>(ms);
            if(ms>=1200.0 && ms<=60000.0) qualified=true;
        }
        if(count<5) {
            active=false;
            for(auto& id:ids) id=0;
        }
        if(!count) {
            if(seen) ++stats.postFiveUp;
            if(qualified) stats.heldAndReleased=true;
            *this=FiveHold{};
        }
    }
};

// Re-read only the used fields of a rejected test packet. A parser reset
// clears the pending count, so save its pre-packet keys for hybrid checks.
// Observation cannot repair a rejected packet or supply values to the mapper.
struct PriorContacts {
    ULONG expected,used,scan,keys[16];
    void save(const TP_PARSER& p) {
        expected=p.expected; used=p.pending.count; scan=p.scan;
        for(ULONG i=0;i<used && i<16;++i) keys[i]=p.pending.fingers[i].id;
    }
    void failure(TrialStats& r,TP_PARSER& p,PUCHAR b,ULONG length) {
        using tp_hid_detail::value;
        if(!b || length!=p.reportBytes || !length || b[0]!=p.reportId) { ++r.other; return; }
        ULONG n=0,key=0;
        if(!value(&p,b,0,13,0x54,&n) || n>16 || n>p.countMax ||
           !value(&p,b,0,13,0x56,&key) || (expected && (n || scan!=key || used>=expected))) {
            ++r.sequence; return;
        }
        const ULONG total=expected ? expected : n;
        for(unsigned i=0;i<p.slots && used<total && used<16;++i) {
            const auto& c=p.slot[i];
            ULONG id=0,x=0,y=0;
            const auto status=HidP_GetUsageValue(HidP_Input,13,c.link,0x51,&id,p.ppd,
                                                  reinterpret_cast<PCHAR>(b),length);
            if(status!=HIDP_STATUS_SUCCESS) {
                if(!r.idRead) r.firstIdError=static_cast<ULONG>(status);
                ++r.idRead; return;
            }
            if(id>c.idMax) { ++r.idWidth; return; }
            if(!value(&p,b,c.link,1,0x30,&x) || x<c.xLo || x>c.xHi ||
               !value(&p,b,c.link,1,0x31,&y) || y<c.yLo || y>c.yHi) {
                ++r.axis; return;
            }
            for(ULONG j=0;j<used;++j) if(keys[j]==id) { ++r.duplicate; return; }
            keys[used++]=id;
        }
        ++r.other;
    }
};

inline TP_PARSE comparePacket(TrialStats& stats,TP_PARSER& strict,TP_PARSER& test,
                              PUCHAR bytes,ULONG length,TP_FRAME& output) {
    ++stats.packets;
    TP_FRAME baseline{};
    const auto old=TpParseReport(&strict,bytes,length,&baseline);
    SecureZeroMemory(&baseline,sizeof(baseline));
    if(old!=TpPartial) SecureZeroMemory(&strict.pending,sizeof(strict.pending));
    if(old==TpComplete) ++stats.strictComplete;
    if(old==TpPartial) ++stats.strictPartial;
    if(old==TpInvalid) ++stats.strictInvalid;
    PriorContacts prior{};
    if(test.expected) prior.save(test);
    const auto result=TpParseReport(&test,bytes,length,&output);
    if(result==TpInvalid) prior.failure(stats,test,bytes,length);
    SecureZeroMemory(&prior,sizeof(prior));
    if(old==TpInvalid && result==TpComplete) ++stats.recovered;
    if(old==TpInvalid && result==TpInvalid) ++stats.sharedInvalid;
    return result;
}
} // namespace live
