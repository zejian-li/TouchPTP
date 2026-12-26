#pragma once
#include <wchar.h>

// Run only on a fresh TpParserInit result. All HidP calls below operate on
// preparsed metadata and a local buffer. No device handle or report I/O.
inline void X1MemoryCheck(TP_PARSER* s) {
    if(!s || !s->ready || !s->ppd || !s->reportId || !s->slots || s->slots>16 ||
       s->reportBytes<2 || s->reportBytes>1024 || s->caps.NumberInputValueCaps>192) {
        wprintf(L"Memory check skipped. No supported parser layout.\n");
        return;
    }
    TP_PARSER probe=*s;
    s=&probe;
    TpParserReset(s);
    // Contact Count is an encoding limit, not a sensor capability. Try up
    // to five synthetic fingers. Without scan time, use one packet only.
    unsigned total=5;
    while(total && (total>s->countMax || total-1>s->slot[0].idMax ||
                    (!s->hasScan && total>s->slots))) --total;
    if(!total) { wprintf(L"Memory check skipped. No encodable contact.\n"); return; }
    UCHAR bytes[1024]{};
    auto buf=reinterpret_cast<PCHAR>(bytes);
    const auto len=s->reportBytes;
    auto encode=[&](const wchar_t* name,NTSTATUS status) {
        if(status==HIDP_STATUS_SUCCESS) return true;
        wprintf(L"Memory check incomplete. HidP encode %ls, status 0x%08lX.\n",
                name,static_cast<unsigned long>(static_cast<ULONG>(status)));
        return false;
    };
    auto scalar=[&](USHORT link,USHORT usage,ULONG val) {
        return HidP_SetUsageValue(HidP_Input,13,link,usage,val,s->ppd,buf,len);
    };
    auto axis=[&](const TP_SLOT& c,USHORT usage,ULONG v,ULONG other) {
        if(c.xCount==1)
            return encode(L"axis",HidP_SetUsageValue(HidP_Input,1,c.link,usage,v,s->ppd,buf,len));
        for(unsigned j=0;j<s->caps.NumberInputValueCaps;++j) {
            const auto& a=s->values[j];
            if(a.LinkCollection!=c.link || a.UsagePage!=1 || a.IsRange ||
               a.NotRange.Usage!=usage || a.ReportCount!=2 || !a.BitSize || a.BitSize>32) continue;
            // Put a distinct second point after the first in little-endian bit order.
            UCHAR pair[8]{};
            const auto n=static_cast<USHORT>((2u*a.BitSize+7u)/8u);
            const auto both=(static_cast<unsigned long long>(other)<<a.BitSize)|v;
            for(unsigned k=0;k<n;++k) pair[k]=static_cast<UCHAR>(both>>(8u*k));
            return encode(L"axis pair",HidP_SetUsageValueArray(HidP_Input,1,c.link,usage,
                reinterpret_cast<PCHAR>(pair),n,s->ppd,buf,len));
        }
        wprintf(L"Memory check skipped. Unsupported axis pair.\n");
        return false;
    };
    for(unsigned pass=0;pass<2;++pass) {
        const ULONG stamp=pass+1;
        TP_FRAME frame{};
        for(unsigned start=0;start<total;start+=s->slots) {
            if(!encode(L"initialize",HidP_InitializeReportForID(HidP_Input,s->reportId,s->ppd,buf,len)) ||
               !encode(L"count",scalar(0,0x54,start ? 0u : total)) ||
               (s->hasScan && !encode(L"scan",scalar(0,0x56,stamp)))) return;
            for(unsigned j=0;j<s->slots && start+j<total;++j) {
                const auto& c=s->slot[j];
                const unsigned id=start+j;
                const bool odd=(id%2)!=0;
                if(!encode(L"ID",scalar(c.link,0x51,id)) ||
                   !axis(c,0x30,odd ? c.xHi : c.xLo,odd ? c.xLo : c.xHi) ||
                   !axis(c,0x31,odd ? c.yLo : c.yHi,odd ? c.yHi : c.yLo)) return;
                USAGE bits[2]{};
                ULONG n=0;
                if(!pass) bits[n++]=0x42;
                if(c.confidence && !odd) bits[n++]=0x47;
                if(n && !encode(L"buttons",HidP_SetUsages(HidP_Input,13,c.link,bits,&n,s->ppd,buf,len))) return;
            }
            const auto expected=start+s->slots<total ? TpPartial : TpComplete;
            if(TpParseReport(s,bytes,len,&frame)!=expected) {
                wprintf(L"Memory check failed. Frame assembly, pass %u at contact %u.\n",pass+1,start+1);
                return;
            }
        }
        if(frame.count!=total || frame.hasScan!=s->hasScan || (s->hasScan && frame.scan!=stamp)) {
            wprintf(L"Memory check failed. Count or scan mismatch.\n");
            return;
        }
        for(unsigned i=0;i<total;++i) {
            const auto& f=frame.fingers[i];
            const bool odd=(i%2)!=0;
            if(f.id!=i || !!f.down!=(pass==0) || !!f.confident!=(!s->slot[0].confidence || !odd) ||
               f.x!=(odd ? 65535u : 0u) || f.y!=(odd ? 0u : 65535u)) {
                wprintf(L"Memory check failed. Contact %u mismatch on pass %u.\n",i+1,pass+1);
                return;
            }
        }
    }
    // A hybrid continuation already carries a zero count. Seed a nonzero
    // count so the neutral test would detect a no-op on that packet too.
    if(!encode(L"neutral seed",scalar(0,0x54,1))) return;
    TpNeutralize(s,bytes,len);
    TP_FRAME empty{};
    if(TpParseReport(s,bytes,len,&empty)!=TpComplete || empty.count!=0) {
        wprintf(L"Memory check failed. Neutral frame mismatch.\n");
        return;
    }
    wprintf(L"Memory check passed. Synthetic contacts %u, packets per frame %u. Down, lift and neutral verified.\n",
            total,(total+s->slots-1u)/s->slots);
}
