// WCOM511A Col01, VID 056A PID 511A. Capabilities are transcribed from
// the X1 preflight. All contact data below is synthetic. The test doubles
// supply HidP usage values, without guessing wire offsets or Windows behavior
// when a field's unsigned value exceeds the advertised logical maximum.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

using ULONG=std::uint32_t;
using ULONGLONG=std::uint64_t;
using NTSTATUS=std::int32_t;
using USHORT=std::uint16_t;
using UCHAR=std::uint8_t;
using USAGE=USHORT;
using BOOLEAN=UCHAR;
using PUCHAR=UCHAR*;
using PCHAR=char*;
constexpr NTSTATUS HIDP_STATUS_SUCCESS=0x110000;
constexpr int HidP_Input=0;
#define RtlZeroMemory(p,n) std::memset((p),0,(n))
#define CHECK(x) do { if(!(x)) {std::fprintf(stderr,"Check failed at %d: %s\n",__LINE__,#x); std::abort();} } while(0)

struct HIDP_CAPS {
    USHORT UsagePage,Usage,InputReportByteLength,FeatureReportByteLength,OutputReportByteLength;
    USHORT NumberLinkCollectionNodes,NumberInputValueCaps,NumberInputButtonCaps,NumberInputDataIndices;
};
struct Cap {
    USHORT UsagePage,LinkCollection,LinkUsagePage,LinkUsage;
    UCHAR ReportID,IsAlias,IsRange,IsAbsolute;
    std::int32_t LogicalMin,LogicalMax,PhysicalMin,PhysicalMax;
    ULONG Units,UnitsExp;
    USHORT ReportCount,BitSize;
    struct { USHORT UsageMin,UsageMax,DataIndexMin,DataIndexMax; } Range;
    struct { USHORT Usage,DataIndex; } NotRange;
};
using HIDP_VALUE_CAPS=Cap;
using HIDP_BUTTON_CAPS=Cap;
struct Contact { ULONG id,x,y; bool tip,confident; };
struct Device {
    HIDP_CAPS caps{13,4,40,257,0,6,17,10,27};
    Cap values[17]{},buttons[10]{};
    ULONG count=5,scan=65535;
    Contact slot[5]{
        {0,0,0,true,true}, {1,10976,7316,true,true}, {2,5488,3658,true,true},
        {257,2744,1829,true,true}, {65535,8232,5487,true,true}
    };
    bool failId=false;
};
using PHIDP_PREPARSED_DATA=Device*;
static NTSTATUS HidP_GetCaps(Device* d,HIDP_CAPS* out) {
    *out=d->caps;
    return HIDP_STATUS_SUCCESS;
}
static NTSTATUS HidP_GetValueCaps(int,Cap* out,USHORT* n,Device* d) {
    if(*n!=17) return -1;
    std::memcpy(out,d->values,sizeof(d->values));
    return HIDP_STATUS_SUCCESS;
}
static NTSTATUS HidP_GetButtonCaps(int,Cap* out,USHORT* n,Device* d) {
    if(*n!=10) return -1;
    std::memcpy(out,d->buttons,sizeof(d->buttons));
    return HIDP_STATUS_SUCCESS;
}
static NTSTATUS HidP_GetUsages(int,USHORT page,USHORT link,USAGE* bits,ULONG* n,
                              Device* d,PCHAR bytes,ULONG length) {
    if(length!=40 || bytes[0]!=12 || page!=13 || !link || link>5 || *n<2) return -1;
    const auto& c=d->slot[link-1];
    *n=0;
    if(c.tip) bits[(*n)++]=0x42;
    if(c.confident) bits[(*n)++]=0x47;
    return HIDP_STATUS_SUCCESS;
}
static NTSTATUS HidP_GetUsageValue(int,USHORT page,USHORT link,USHORT usage,ULONG* v,
                                  Device* d,PCHAR bytes,ULONG length) {
    if(length!=40 || bytes[0]!=12 || link>5) return -1;
    if(!link && page==13 && usage==0x54) *v=d->count;
    else if(!link && page==13 && usage==0x56) *v=d->scan;
    else if(link && page==13 && usage==0x51 && !d->failId) *v=d->slot[link-1].id;
    else if(link && page==1 && usage==0x30) *v=d->slot[link-1].x;
    else if(link && page==1 && usage==0x31) *v=d->slot[link-1].y;
    else return -1;
    return HIDP_STATUS_SUCCESS;
}

#include "../driver/TouchFrame.h"
#include "../hid/TouchParser.h"
#include "../preflight/Assessment.h"
#include "../preflight/WacomTrial.h"
#include "../dryrun/CheckReport.h"

constexpr USHORT vid=0x056a,pid=0x511a;
constexpr ULONGLONG tag=0xe48eb45d78b2848dULL;
static Cap cap(USHORT link,USHORT page,USHORT usage,USHORT index,USHORT bits,
               int logical,int physical=0) {
    Cap c{};
    c.ReportID=0x0c;
    c.LinkCollection=link;
    c.LinkUsagePage=13;
    c.LinkUsage=link ? 0x22 : 4;
    c.UsagePage=page;
    c.NotRange={usage,index};
    c.IsAbsolute=1;
    c.BitSize=bits;
    c.ReportCount=1;
    c.LogicalMax=logical;
    c.PhysicalMax=physical;
    if(physical) {c.Units=0x11; c.UnitsExp=0xe;}
    return c;
}
static Device layout() {
    Device d;
    d.values[0]=cap(0,13,0x54,0,8,255);
    for(USHORT i=0;i<5;++i) {
        const USHORT link=i+1,index=5*i+1;
        d.buttons[2*i]=cap(link,13,0x42,index,1,1);
        d.buttons[2*i+1]=cap(link,13,0x47,index+1,1,1);
        // Preserve the odd inherited units on the later IDs and the scan field.
        d.values[3*i+1]=cap(link,13,0x51,index+2,16,1,i ? 1829 : 0);
        d.values[3*i+2]=cap(link,1,0x30,index+3,16,10976,2744);
        d.values[3*i+3]=cap(link,1,0x31,index+4,16,7316,1829);
    }
    d.values[16]=cap(0,13,0x56,26,16,65535,1829);
    return d;
}

static void testScope() {
    auto d=layout();
    TP_PARSER p{};
    CHECK(!TpWacomTrial(p,vid,pid));
    CHECK(TpParserInit(&p,&d)==0 && TpLayoutTag(p)==tag && TpProtocolFit(p)==TP_FIT::TooFew);
    const auto size=assessment::dimensions(p);
    CHECK(size.x==2744 && size.y==1829);
    CHECK(!TpWacomTrial(p,vid+1,pid) && !TpWacomTrial(p,vid,pid+1));
    p.expected=6; p.pending.count=5;
    CHECK(!TpWacomTrial(p,vid,pid));
    TpParserReset(&p);
    for(unsigned i=0;i<5;++i) CHECK(p.slot[i].idMax==1);
    d.values[13].BitSize=8;
    CHECK(TpParserInit(&p,&d)==0 && TpLayoutTag(p)!=tag && !TpWacomTrial(p,vid,pid));
    for(unsigned i=0;i<5;++i) CHECK(p.slot[i].idMax==1);
    d=layout();
    d.values[16].Units=0;
    CHECK(TpParserInit(&p,&d)==0 && TpLayoutTag(p)!=tag && !TpWacomTrial(p,vid,pid));
    d=layout();
    d.caps.Usage=2; // The pen collection is never a touchscreen target.
    CHECK(TpParserInit(&p,&d)<0 && !TpWacomTrial(p,vid,pid));
}

int main() {
    testScope();
    auto d=layout();
    TP_PARSER strict{},trial{};
    CHECK(TpParserInit(&strict,&d)==0 && TpParserInit(&trial,&d)==0);
    CHECK(TpWacomTrial(trial,vid,pid));
    CHECK(TpLayoutTag(trial)==tag && TpProtocolFit(trial)==TP_FIT::Candidate);
    CHECK(trial.slots==5 && trial.countMax==255 && trial.scanBits==16 && !trial.useSensorTime);
    for(unsigned i=0;i<5;++i) {
        CHECK(strict.slot[i].idMax==1 && trial.slot[i].idMax==65535);
        CHECK(trial.values[3*i+1].LogicalMax==1);
    }
    UCHAR bytes[40]{0x0c};
    TP_FRAME f{};
    auto parse=[&](TP_PARSER& p) {return TpParseReport(&p,bytes,sizeof(bytes),&f);};
    // Both decoders accept two contacts with IDs 0 and 1. One contact with
    // ID 2 already violates the original logical bound, regardless of count.
    d.count=2;
    CHECK(parse(strict)==TpComplete && parse(trial)==TpComplete && f.count==2);
    d.count=1;
    d.slot[0].id=2;
    CHECK(parse(strict)==TpInvalid && parse(trial)==TpComplete && f.fingers[0].id==2);

    d=layout();
    CHECK(parse(strict)==TpInvalid && parse(trial)==TpComplete && f.count==5);
    CHECK(f.hasScan && f.scan==65535 && !f.useSensorTime);
    for(unsigned i=0;i<5;++i)
        CHECK(f.fingers[i].id==d.slot[i].id && f.fingers[i].down && f.fingers[i].confident);
    CHECK(f.fingers[1].x==65535 && f.fingers[1].y==65535);
    CHECK(f.fingers[2].x==32768 && f.fingers[2].y==32768);
    live::CheckReport run;
    run.frame(&f,100000);
    CHECK(run.active==5 && run.peak==5 && run.ticks==100);
    // IDs 1 and 257 have the same low byte. Reordering cannot swap them.
    std::swap(d.slot[1],d.slot[3]);
    d.scan=0;
    d.slot[1].confident=false;
    CHECK(parse(trial)==TpComplete && f.scan==0 && !f.fingers[1].confident);
    run.frame(&f,200000);
    CHECK(run.active==5 && run.lastX[1]==65535 && run.lastX[3]==16384 && run.ticks==200);
    d.slot[1].tip=false;
    CHECK(parse(trial)==TpComplete && !f.fingers[1].down && f.fingers[1].id==257);
    run.frame(&f,300000);
    CHECK(run.active==4 && run.lifts==1 && run.mask==0x17);
    for(auto& c:d.slot) c.tip=false;
    CHECK(parse(trial)==TpComplete);
    run.frame(&f,400000);
    CHECK(!run.active && run.lifts==5 && !run.invalid && !run.interrupted);
    d.count=0;
    CHECK(parse(trial)==TpComplete && !f.count);
    run.frame(&f,500000);
    CHECK(run.encoded==4 && !run.invalid && !run.active);

    // All non-ID validation still applies, as does the unsigned 16-bit limit.
    d=layout(); d.slot[4].id=65536;
    CHECK(parse(trial)==TpInvalid);
    d=layout(); d.slot[4].id=d.slot[3].id;
    CHECK(parse(trial)==TpInvalid);
    d=layout(); d.slot[4].x=10977;
    CHECK(parse(trial)==TpInvalid);
    d=layout(); d.slot[4].y=7317;
    CHECK(parse(trial)==TpInvalid);
    d=layout(); d.failId=true;
    CHECK(parse(trial)==TpInvalid);
    d=layout(); d.count=17;
    CHECK(parse(trial)==TpInvalid);
    CHECK(TpParseReport(&trial,bytes,39,&f)==TpInvalid);
    bytes[0]=13;
    CHECK(parse(trial)==TpUnrelated);
    bytes[0]=12;

    // A six-finger frame requires a same-scan continuation with one new ID.
    d=layout(); d.count=6;
    CHECK(parse(trial)==TpPartial && !f.count);
    d.count=0; d.slot[0].id=61440;
    CHECK(parse(trial)==TpComplete && f.count==6 && f.fingers[5].id==61440);
    d=layout(); d.count=6;
    CHECK(parse(trial)==TpPartial);
    d.count=0; d.slot[0].id=65535;
    CHECK(parse(trial)==TpInvalid && !trial.expected && !f.count);
    d=layout(); d.count=6;
    CHECK(parse(trial)==TpPartial);
    d.count=0; d.slot[0].id=7; d.scan=0;
    CHECK(parse(trial)==TpInvalid && !trial.expected && !f.count);
    d=layout();
    CHECK(parse(trial)==TpComplete && f.count==5);
    // Two full packets still yield only five PTP slots, with exactly five
    // releases when all ten contacts disappear.
    d.count=10;
    CHECK(parse(trial)==TpPartial);
    d.count=0;
    for(unsigned i=0;i<5;++i) d.slot[i].id=0x8000+i;
    CHECK(parse(trial)==TpComplete && f.count==10 && f.fingers[9].id==0x8004);
    live::CheckReport overflow;
    overflow.frame(&f,600000);
    CHECK(overflow.active==5 && overflow.peak==5 && !overflow.invalid);
    CHECK(parse(trial)==TpComplete && !f.count);
    overflow.frame(&f,700000);
    CHECK(!overflow.active && overflow.lifts==5 && !overflow.invalid);
    std::puts("WacomTests passed for X1 layout E48EB45D78B2848D, synthetic HidP values and lifts.");
    return 0;
}
