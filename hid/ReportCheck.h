#pragma once
// Exercise the shared parser with Windows' own encoding of the ELAN layout.
// Every HidP call operates on preparsed metadata and a local memory buffer.
// No driver IOCTL, output report, hardware write, or input injection is involved.
namespace tp_report_check {
struct Result {
    const wchar_t* step;
    NTSTATUS status;
    unsigned pass, slot;
    bool applicable, ok;
};

inline Result test(TP_PARSER* s) {
    Result r{L"ELAN 61-byte layout not present",0,0,0,false,false};
    if(!s || !s->ready || s->reportId!=1 || s->reportBytes!=61 || s->slots!=5 ||
       s->scanBits!=32 || s->countMax<5) return r;
    for(unsigned i=0;i<5;++i) {
        const auto& c=s->slot[i];
        if(c.idMax!=63 || c.xLo || c.yLo || c.xHi!=3408 || c.yHi!=2064 ||
           c.xCount!=2 || c.yCount!=2 || c.confidence) return r;
    }
    r.applicable=true;
    const ULONG ids[]={63,0,19,6,47};
    const USHORT xs[]={0,3408,1704,852,2556},ys[]={2064,0,1032,1548,516};
    const ULONG expectedX[]={0,65535,32768,16384,49151};
    const ULONG expectedY[]={65535,0,32768,49151,16384};
    // Equal low words in the first two frames detect accidental truncation.
    const ULONG stamps[]={0x00010001,0x00020001,0x7fffffff};
    UCHAR bytes[61]{};
    char* buf=reinterpret_cast<char*>(bytes);
    auto check=[&](const wchar_t* operation, NTSTATUS status) {
        r.step=operation;
        r.status=status;
        return status==HIDP_STATUS_SUCCESS;
    };
    auto scalar=[&](USHORT link,USHORT usage,ULONG v) {
        return HidP_SetUsageValue(HidP_Input,0x0d,link,usage,v,s->ppd,buf,61);
    };
    auto axis=[&](USHORT link,USHORT usage,USHORT t,USHORT opposite) {
        // X and Y each have two 16-bit values. The contact point and the
        // centroid are deliberately distinct. Select the intended point.
        UCHAR pair[]={static_cast<UCHAR>(t),static_cast<UCHAR>(t>>8),
                      static_cast<UCHAR>(opposite),static_cast<UCHAR>(opposite>>8)};
        return HidP_SetUsageValueArray(HidP_Input,1,link,usage,
            reinterpret_cast<PCHAR>(pair),4,s->ppd,buf,61);
    };
    TpParserReset(s);
    for(unsigned pass=0;pass<3;++pass) {
        r.pass=pass+1; r.slot=0;
        if(!check(L"initialize",HidP_InitializeReportForID(HidP_Input,1,s->ppd,buf,61)) ||
           !check(L"count",scalar(0,0x54,5)) ||
           !check(L"scan time",scalar(0,0x56,stamps[pass]))) return r;
        for(unsigned i=0;i<5;++i) {
            r.slot=i+1;
            const USHORT link=s->slot[i].link;
            if(!check(L"contact ID",scalar(link,0x51,ids[i])) ||
               !check(L"X array",axis(link,0x30,xs[i],xs[i] ? 0 : 3408)) ||
               !check(L"Y array",axis(link,0x31,ys[i],ys[i] ? 0 : 2064))) return r;
            if(pass==0 || (pass==1 && i%2==0)) {
                ULONG n=1;
                USAGE tip=0x42;
                if(!check(L"tip switch",HidP_SetUsages(HidP_Input,0x0d,link,
                    &tip,&n,s->ppd,buf,61))) return r;
            }
        }
        r.slot=0; r.status=0; r.step=L"decode complete frame";
        TP_FRAME f{};
        if(TpParseReport(s,bytes,61,&f)!=TpComplete || f.count!=5) return r;
        r.step=L"full scan time";
        if(!f.hasScan || f.scan!=stamps[pass]) return r;
        for(unsigned i=0;i<5;++i) {
            const auto& t=f.fingers[i];
            r.slot=i+1;
            r.step=L"contact ID or tip";
            if(t.id!=ids[i] || !!t.down!=(pass==0 || (pass==1 && i%2==0))) return r;
            r.step=L"first X/Y values";
            if(t.x!=expectedX[i] || t.y!=expectedY[i]) return r;
        }
    }
    r.step=L"neutral frame"; r.slot=0;
    TpNeutralize(s,bytes,61);
    TP_FRAME empty{};
    if(TpParseReport(s,bytes,61,&empty)!=TpComplete || empty.count!=0) return r;
    r.ok=true;
    r.step=L"complete";
    return r;
}
} // namespace tp_report_check
