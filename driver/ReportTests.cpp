#include <cassert>
#include <cstdint>
#include <cstdio>
using ULONG=std::uint32_t;
using ULONGLONG=std::uint64_t;
using USHORT=std::uint16_t;
using UCHAR=std::uint8_t;
using BOOLEAN=std::uint8_t;
#include "../dryrun/CheckReport.h"

int main() {
    Mapper m{};
    TP_REPORT r{};
    TP_FRAME f{};
    assert(TpBuildReport(m,&f,0,11000,r) && r.bytes[28]==0 && r.ticks==0);
    f.count=2; f.hasScan=1; f.scan=0x50001;
    f.fingers[0]={63,0x1234,0xabcd,1,1};
    f.fingers[1]={0,65535,0,1,0};
    assert(TpBuildReport(m,&f,0,65535000,r));
    const auto* b=r.bytes;
    assert(b[0]==1 && b[1]==3 && b[2]==0x34 && b[3]==0x12 && b[4]==0xcd && b[5]==0xab);
    assert(b[6]==6 && b[7]==255 && b[8]==255 && b[9]==0 && b[10]==0);
    for(int i=11;i<26;++i) assert(!b[i]);
    assert(b[26]==255 && b[27]==255 && b[28]==2 && b[29]==0 && m.active()==2);
    f.fingers[0]={0,100,200,1,1};
    f.fingers[1]={63,777,888,0,1};
    assert(TpBuildReport(m,&f,r.ticks,65536000,r));
    assert(b[1]==1 && b[2]==0x34 && b[3]==0x12 && b[4]==0xcd && b[5]==0xab);
    assert(b[6]==7 && b[7]==100 && b[9]==200 && !b[26] && !b[27] && m.active()==1);
    // Data errors must leave the previous slots available to release.
    f.fingers[1].id=0;
    assert(!TpBuildReport(m,&f,r.ticks,0,r) && m.active()==1);
    f.fingers[1].id=1;
    f.fingers[1].x=65536;
    assert(!TpBuildReport(m,&f,r.ticks,0,r) && m.active()==1);
    f.count=17;
    assert(!TpBuildReport(m,&f,r.ticks,0,r) && m.active()==1);
    assert(TpBuildReport(m,nullptr,r.ticks,0,r));
    assert(b[28]==1 && b[1]==4 && b[2]==100 && b[4]==200 && m.active()==0);
    assert(TpBuildReport(m,nullptr,r.ticks,0,r) && !b[28]);
    live::CheckReport run;
    for(unsigned j=0;j<1000;++j) {
        f.count=6;
        for(ULONG i=0;i<f.count;++i) f.fingers[i]={i+10,j,i,1,1};
        run.frame(&f,j*30000);
        f.fingers[0].down=0;
        run.frame(&f,j*30000+10000);
        assert(run.active==4);
        f.count=0;
        run.frame(&f,j*30000+20000);
        assert(run.active==0);
    }
    assert(run.peak==5 && run.encoded==3000 && run.lifts==5000 && run.invalid==0);
    f.count=1; f.fingers[0]={2,42,99,1,1};
    run.frame(&f,40000000);
    assert(run.active==1);
    run.interrupt();
    assert(run.interrupted==1 && run.active==0);
    r.bytes[28]=1; r.bytes[1]=0;
    assert(!run.check(r)); // Orphan lift
    std::puts("ReportTests passed");
}
