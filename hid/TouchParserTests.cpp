// Portable tests of TouchParser.h using fake HID capabilities and fake HidP calls.
// No raw file format is assumed for the actual ELAN. Only this fake backend uses
// the packet byte offsets below. This test is not a WDK or hardware test.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using ULONG=std::uint32_t;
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
struct HIDP_CAPS {
    USHORT UsagePage,Usage,InputReportByteLength,NumberInputValueCaps,NumberInputButtonCaps;
    USHORT FeatureReportByteLength,NumberLinkCollectionNodes,NumberInputDataIndices;
};
struct FakeCap {
    USHORT UsagePage,LinkCollection,LinkUsagePage,LinkUsage;
    UCHAR ReportID,IsAlias,IsRange,IsAbsolute;
    std::int32_t LogicalMin,LogicalMax,PhysicalMin,PhysicalMax;
    ULONG Units,UnitsExp;
    USHORT ReportCount,BitSize;
    struct { USHORT UsageMin,UsageMax,DataIndexMin,DataIndexMax; } Range;
    struct { USHORT Usage,DataIndex; } NotRange;
};
using HIDP_VALUE_CAPS=FakeCap;
using HIDP_BUTTON_CAPS=FakeCap;
// The capability table tells us which usages exist, not their wire offsets.
// Drive the ELAN mock through the same usage/link queries as the Windows parser.
struct ElanSlot {
    bool tip;
    ULONG id,x[2],y[2];
};
struct ElanPacket {
    ULONG scan,count;
    ElanSlot slot[5];
};
struct FakeDevice {
    HIDP_CAPS cap;
    FakeCap values[32],buttons[8];
    ElanPacket elan;
    bool failReading,localRoundTrip,failAxis;
};
using PHIDP_PREPARSED_DATA=FakeDevice*;
static NTSTATUS HidP_GetCaps(FakeDevice* d,HIDP_CAPS* c) {
    *c=d->cap;
    return HIDP_STATUS_SUCCESS;
}
static NTSTATUS HidP_GetValueCaps(int,FakeCap* out,USHORT* count,FakeDevice* d) {
    if(*count>32) return -1;
    std::memcpy(out,d->values,*count*sizeof(*out));
    return HIDP_STATUS_SUCCESS;
}
static NTSTATUS HidP_GetButtonCaps(int,FakeCap* out,USHORT* count,FakeDevice* d) {
    if(*count>8) return -1;
    std::memcpy(out,d->buttons,*count*sizeof(*out));
    return HIDP_STATUS_SUCCESS;
}
static NTSTATUS HidP_GetUsages(int,USHORT page,USHORT link,USAGE* bits,ULONG* n,
                              FakeDevice* d,PCHAR bytes,ULONG length) {
    if(page!=0x0d) return -1;
    if(d->cap.InputReportByteLength==61) {
        if(d->failReading || !link || link>5 || length!=61 || bytes[0]!=1 || !*n) return -1;
        *n=0;
        if(d->elan.slot[link-1].tip) bits[(*n)++]=0x42;
        return HIDP_STATUS_SUCCESS;
    }
    if(!link || link>2 || length!=12 || *n<2 || d->failReading) return -1;
    const auto flags=static_cast<UCHAR>(bytes[4+4*(link-1)]);
    *n=0;
    if(flags&1) bits[(*n)++]=0x42;
    if(flags&2) bits[(*n)++]=0x47;
    return HIDP_STATUS_SUCCESS;
}
static NTSTATUS HidP_GetUsageValue(int,USHORT page,USHORT link,USHORT usage,ULONG* v,
                                  FakeDevice* d,PCHAR bytes,ULONG length) {
    if(d->cap.InputReportByteLength==61) {
        if(d->failReading || link>5 || length!=61 || bytes[0]!=1) return -1;
        const auto& packet=d->elan;
        if(!link && page==13 && usage==0x54) *v=d->localRoundTrip && bytes[1]==0 ? 0 : packet.count;
        else if(!link && page==13 && usage==0x56) *v=packet.scan;
        else if(link && page==13 && usage==0x51) *v=packet.slot[link-1].id;
        else if(link && page==1 && usage==0x30) *v=packet.slot[link-1].x[0];
        else if(link && page==1 && usage==0x31) *v=packet.slot[link-1].y[0];
        else return -1;
        return HIDP_STATUS_SUCCESS;
    }
    if(link>2 || length!=12 || d->failReading) return -1;
    auto u=reinterpret_cast<PUCHAR>(bytes);
    if(!link && usage==0x54) *v=u[1];
    else if(!link && usage==0x56) *v=u[2]+256u*u[3];
    else if(link && usage==0x51) *v=u[5+4*(link-1)];
    else if(link && usage==0x30) *v=u[6+4*(link-1)];
    else if(link && usage==0x31) *v=u[7+4*(link-1)];
    else return -1;
    return HIDP_STATUS_SUCCESS;
}

// Mock the in-memory encoder as well, so the interactive probe's success
// and failure paths can run on a host without Windows. Byte 1 is a flag
// local to this mock to distinguish a neutralized frame.
static NTSTATUS HidP_InitializeReportForID(int,UCHAR id,FakeDevice* d,PCHAR b,ULONG n) {
    if(n!=61 || id!=1) return -1;
    d->localRoundTrip=true;
    d->elan={};
    std::memset(b,0,n);
    b[0]=1; b[1]=1;
    return HIDP_STATUS_SUCCESS;
}
static NTSTATUS HidP_SetUsageValue(int,USHORT page,USHORT link,USHORT usage,
                                  ULONG value,FakeDevice* d,PCHAR b,ULONG n) {
    if(n!=61 || b[0]!=1 || page!=13 || link>5) return -1;
    if(!link && usage==0x54) d->elan.count=value;
    else if(!link && usage==0x56) d->elan.scan=value;
    else if(link && usage==0x51) d->elan.slot[link-1].id=value;
    else return -1;
    return HIDP_STATUS_SUCCESS;
}
static NTSTATUS HidP_SetUsageValueArray(int,USHORT page,USHORT link,USHORT usage,
                                       PCHAR pair,USHORT bytes,FakeDevice* d,PCHAR b,ULONG n) {
    if(n!=61 || b[0]!=1 || bytes!=4 || page!=1 || !link || link>5 ||
       (usage!=0x30 && usage!=0x31)) return -1;
    if(d->failAxis && link==3 && usage==0x31) return -2;
    auto& slot=d->elan.slot[link-1];
    auto* out=usage==0x30 ? slot.x : slot.y;
    const auto* in=reinterpret_cast<PUCHAR>(pair);
    for(unsigned i=0;i<2;++i) out[i]=in[i*2]+256u*in[i*2+1];
    return HIDP_STATUS_SUCCESS;
}
static NTSTATUS HidP_SetUsages(int,USHORT page,USHORT link,USAGE* bits,ULONG* count,
                              FakeDevice* d,PCHAR b,ULONG n) {
    if(n!=61 || b[0]!=1 || page!=13 || !link || link>5 || *count!=1 || *bits!=0x42) return -1;
    d->elan.slot[link-1].tip=true;
    return HIDP_STATUS_SUCCESS;
}

#include "../driver/TouchFrame.h"
#include "TouchParser.h"
#include "ReportCheck.h"
#define CHECK(x) do { if(!(x)) {std::fprintf(stderr,"Check failed at %d: %s\n",__LINE__,#x); std::abort();} } while(0)

static FakeCap cap(USHORT link,USHORT page,USHORT usage,USHORT index,int maximum=255) {
    FakeCap result{};
    result.UsagePage=page;
    result.NotRange.Usage=usage;
    result.NotRange.DataIndex=index;
    result.ReportID=77;
    result.IsAbsolute=1;
    result.LinkCollection=link;
    result.LinkUsagePage=0x0d;
    result.LinkUsage=link ? 0x22 : 0x04;
    result.ReportCount=1;
    result.LogicalMax=maximum;
    result.BitSize=maximum>255 ? 16 : 8;
    return result;
}
static FakeDevice layout() {
    FakeDevice d{};
    d.cap={13,4,12,8,4,0,3,12};
    d.values[0]=cap(0,13,0x54,10);
    d.values[1]=cap(0,13,0x56,11,65535);
    d.values[1].Units=0x1001; d.values[1].UnitsExp=0xC;
    // Enumerate the second contact first. The sorted packet slot order matters.
    d.values[2]=cap(2,13,0x51,7);
    d.values[3]=cap(2,1,0x30,8);
    d.values[4]=cap(2,1,0x31,9,200);
    d.values[5]=cap(1,13,0x51,2);
    d.values[6]=cap(1,1,0x30,3);
    d.values[7]=cap(1,1,0x31,4,200);
    d.buttons[0]=cap(1,13,0x42,0,1);
    d.buttons[1]=cap(2,13,0x42,5,1);
    d.buttons[2]=cap(1,13,0x47,1,1);
    d.buttons[3]=cap(2,13,0x47,6,1);
    return d;
}
// Match the five-slot ELAN9008 Col01 preflight from the Z13. Coordinates
// contain two different points per axis so the mock returns the first value.
static FakeDevice elanLayout() {
    FakeDevice d{};
    d.cap={13,4,61,27,5,257,6,32};
    for(USHORT i=0;i<5;++i) {
        const auto link=static_cast<USHORT>(i+1);
        const auto index=static_cast<USHORT>(i*6);
        d.buttons[i]=cap(link,13,0x42,index,1);
        d.buttons[i].ReportID=1; d.buttons[i].BitSize=1;
        auto* v=d.values+5*i;
        v[0]=cap(link,13,0x51,index+1,63); v[0].BitSize=6;
        v[1]=cap(link,13,0x48,index+2);
        v[2]=cap(link,13,0x49,index+3);
        v[3]=cap(link,1,0x30,index+4,3408);
        v[4]=cap(link,1,0x31,index+5,2064);
        for(int j=3;j<=4;++j) {
            v[j].ReportCount=2;
            v[j].PhysicalMax=j==3 ? 288 : 180;
            v[j].Units=0x11; v[j].UnitsExp=0xf;
        }
    }
    d.values[25]=cap(0,13,0x56,30,2147483647);
    d.values[25].BitSize=32;
    d.values[26]=cap(0,13,0x54,31,127);
    for(int i=0;i<27;++i) d.values[i].ReportID=1;
    d.elan={0x12345678,5,{
        {true,63,{3408,0},{2064,0}},
        {true,0,{0,42},{0,81}},
        {true,2,{1704,33},{1032,77}},
        {true,42,{852,1},{1548,2}},
        {true,1,{2556,11},{516,12}}
    }};
    return d;
}
static void testElan() {
    static TP_PARSER p{};
    FakeDevice d=elanLayout();
    TP_FRAME f{};
    UCHAR b[61];
    std::memset(b,0x55,sizeof(b));
    b[0]=1;
    CHECK(TpParserInit(&p,&d)==0 && p.ready && p.reportBytes==61 && p.reportId==1);
    CHECK(p.slots==5 && p.hasScan && p.scanBits==32 && !p.useSensorTime);
    for(int i=0;i<5;++i) {
        const auto& c=p.slot[i];
        CHECK(c.link==i+1 && c.idMax==63 && c.tip && !c.confidence);
        CHECK(c.xCount==2 && c.yCount==2 && c.xHi==3408 && c.yHi==2064);
    }
    CHECK(TpParseReport(&p,b,61,&f)==TpComplete && f.count==5);
    CHECK(f.hasScan && !f.useSensorTime && f.scan==0x12345678);
    const ULONG expectedX[]={65535,0,32768,16384,49151};
    const ULONG expectedY[]={65535,0,32768,49151,16384};
    for(int i=0;i<5;++i) {
        const auto& point=f.fingers[i];
        CHECK(point.down && point.confident && point.id==d.elan.slot[i].id);
        CHECK(point.x==expectedX[i] && point.y==expectedY[i]);
    }
    d.elan.scan=0x7fffffff;
    d.elan.slot[3].tip=false;
    CHECK(TpParseReport(&p,b,61,&f)==TpComplete && f.count==5 && f.scan==0x7fffffff);
    CHECK(!f.fingers[3].down && f.fingers[3].id==42 && f.fingers[4].down);
    d.elan.scan=0; d.elan.count=0;
    CHECK(TpParseReport(&p,b,61,&f)==TpComplete && f.count==0 && !f.scan);

    // A continuation that differs only in the high word must never be merged.
    d=elanLayout();
    d.elan.count=6;
    CHECK(TpParseReport(&p,b,61,&f)==TpPartial && p.scan==0x12345678);
    d.elan.count=0; d.elan.slot[0].id=16; d.elan.scan=0x12355678;
    CHECK(TpParseReport(&p,b,61,&f)==TpInvalid && p.expected==0);
    d=elanLayout();
    d.elan.count=6;
    CHECK(TpParseReport(&p,b,61,&f)==TpPartial);
    d.elan.count=0; d.elan.slot[0].id=16;
    CHECK(TpParseReport(&p,b,61,&f)==TpComplete && f.count==6);
    CHECK(f.fingers[5].id==16 && f.scan==0x12345678 && !f.useSensorTime);

    d=elanLayout();
    CHECK(TpParseReport(&p,b,60,&f)==TpInvalid);
    d.elan.slot[4].id=63;
    CHECK(TpParseReport(&p,b,61,&f)==TpInvalid); // duplicate
    d.elan.slot[4].id=64;
    CHECK(TpParseReport(&p,b,61,&f)==TpInvalid); // outside six-bit field
    d.elan.slot[4].id=1;
    d.elan.slot[4].x[0]=3409;
    CHECK(TpParseReport(&p,b,61,&f)==TpInvalid);
    d.elan.slot[4].x[0]=3408; d.elan.slot[0].y[0]=2065;
    CHECK(TpParseReport(&p,b,61,&f)==TpInvalid);
    TpNeutralize(&p,b,61);
    CHECK(b[0]==1);
    for(int i=1;i<61;++i) CHECK(b[i]==0);
    d=elanLayout(); d.values[25].BitSize=24;
    CHECK(TpParserInit(&p,&d)<0 && p.layoutError==TpBadScan);
    d=elanLayout(); d.values[25].ReportCount=2;
    CHECK(TpParserInit(&p,&d)<0 && p.layoutError==TpBadScan);
    d=elanLayout(); d.values[25].LinkCollection=1;
    CHECK(TpParserInit(&p,&d)<0 && p.layoutError==TpBadScan);
    d=elanLayout(); d.values[23].ReportCount=1;
    CHECK(TpParserInit(&p,&d)<0 && p.layoutError==TpInconsistent);
}

int main() {
    testElan();
    static TP_PARSER p{};
    FakeDevice h=elanLayout();
    CHECK(TpParserInit(&p,&h)==0);
    auto check=tp_report_check::test(&p);
    CHECK(check.applicable && check.ok && check.pass==3);
    h.failAxis=true;
    check=tp_report_check::test(&p);
    CHECK(check.applicable && !check.ok && check.slot==3 && check.pass==1 && check.status==-2);
    FakeDevice d=layout();
    TP_FRAME f{};
    CHECK(TpParserInit(&p,&d)==0 && p.slots==2 && p.reportId==77 && p.hasScan);
    CHECK(!tp_report_check::test(&p).applicable);
    UCHAR b[]={77,2,1,0,3,7,255,100,1,8,0,200};
    CHECK(TpParseReport(&p,b,12,&f)==TpComplete && f.count==2);
    CHECK(f.hasScan && f.scan==1 && p.scanBits==16 && p.useSensorTime && f.useSensorTime);
    CHECK(f.fingers[0].id==7 && f.fingers[0].x==65535 && f.fingers[0].y==32768);
    CHECK(f.fingers[1].id==8 && f.fingers[1].x==0 && f.fingers[1].y==65535);
    CHECK(f.fingers[0].confident && !f.fingers[1].confident && f.fingers[1].down);
    b[1]=1; b[4]=2;
    CHECK(TpParseReport(&p,b,12,&f)==TpComplete && f.count==1 && !f.fingers[0].down);
    b[1]=3; b[4]=3;
    CHECK(TpParseReport(&p,b,12,&f)==TpPartial && f.count==0);
    b[1]=0; b[5]=9;
    CHECK(TpParseReport(&p,b,12,&f)==TpComplete && f.count==3 && f.fingers[2].id==9);
    b[1]=4;
    CHECK(TpParseReport(&p,b,12,&f)==TpPartial);
    b[1]=0; ++b[2];
    CHECK(TpParseReport(&p,b,12,&f)==TpInvalid && p.expected==0);
    b[1]=3;
    CHECK(TpParseReport(&p,b,12,&f)==TpPartial);
    CHECK(TpParseReport(&p,b,12,&f)==TpInvalid && p.expected==0);
    b[1]=2; b[9]=9;
    CHECK(TpParseReport(&p,b,12,&f)==TpInvalid);
    b[9]=10; b[7]=201;
    CHECK(TpParseReport(&p,b,12,&f)==TpInvalid);
    b[7]=200;
    CHECK(TpParseReport(&p,b,11,&f)==TpInvalid);
    b[1]=17;
    CHECK(TpParseReport(&p,b,12,&f)==TpInvalid);
    b[0]=78;
    CHECK(TpParseReport(&p,b,12,&f)==TpUnrelated);
    TpNeutralize(&p,b,12);
    CHECK(b[1]==17);
    b[0]=77;
    TpNeutralize(&p,b,12);
    CHECK(b[0]==77);
    for(int i=1;i<12;++i) CHECK(b[i]==0);
    CHECK(TpParseReport(&p,b,12,&f)==TpComplete && f.count==0);
    CHECK(f.hasScan && !f.scan);
    d.failReading=true;
    CHECK(TpParseReport(&p,b,12,&f)==TpInvalid);
    d=layout(); d.cap.NumberInputButtonCaps=2;
    CHECK(TpParserInit(&p,&d)==0);
    b[1]=1; b[4]=1;
    CHECK(TpParseReport(&p,b,12,&f)==TpComplete && f.fingers[0].confident);
    d=layout(); d.values[1].NotRange.Usage=0x57;
    CHECK(TpParserInit(&p,&d)==0 && !p.hasScan);
    b[1]=3;
    CHECK(TpParseReport(&p,b,12,&f)==TpInvalid);
    d=layout(); d.cap.Usage=2;
    CHECK(TpParserInit(&p,&d)<0 && !p.ready);
    d=layout(); d.values[0].ReportID=0;
    CHECK(TpParserInit(&p,&d)<0 && p.layoutError==TpBadCount);
    d=layout(); d.values[2].ReportID=9;
    CHECK(TpParserInit(&p,&d)<0 && p.layoutError==TpAdditionalInput);
    d=layout(); d.values[6].LogicalMax=0;
    CHECK(TpParserInit(&p,&d)<0 && p.layoutError==TpBadAxis);
    d=layout(); d.buttons[1].NotRange.Usage=0x40;
    CHECK(TpParserInit(&p,&d)<0 && p.layoutError==TpInconsistent);
    d=layout(); d.values[2].NotRange.DataIndex=2;
    CHECK(TpParserInit(&p,&d)<0 && p.layoutError==TpAmbiguous);
    d=layout(); d.cap.NumberInputValueCaps=193;
    CHECK(TpParserInit(&p,&d)<0 && p.layoutError==TpCapsLimit);
    CHECK(tp_hid_detail::normalize(65535,0,65535)==65535);
    std::puts("TouchParserTests passed");
    return 0;
}
