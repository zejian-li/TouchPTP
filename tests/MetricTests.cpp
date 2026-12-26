// Build from tests/ with c++ -std=c++17 -Wall -Wextra -Werror MetricTests.cpp -o metric
// Decode raw Z13 coordinates using the existing fake HidP backend. Exercise
// the real parser, controller selector, driver transform and PTP report writer.
// TestVhf.cpp separately verifies the 288 mm physical range of each axis.
#include <cmath>
#include <algorithm>
#define main ParserTestsEntryPoint
#include "../hid/TouchParserTests.cpp"
#undef main
using ULONGLONG=std::uint64_t;
using DWORD=std::uint32_t;
using UINT32=std::uint32_t;
#define CTL_CODE(a,b,c,d) (b)
#include "../driver/TouchPtpIo.h"
#include "../driver/Rotation.h"
#include "../driver/TouchReport.h"

constexpr DWORD ERROR_SUCCESS=0,QDC_ONLY_ACTIVE_PATHS=2,DISPLAYCONFIG_PATH_ACTIVE=1;
constexpr int DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL=-2147483647-1;
constexpr int DISPLAYCONFIG_OUTPUT_TECHNOLOGY_LVDS=6;
constexpr int DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED=11;
constexpr int DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED=13;
struct DISPLAYCONFIG_PATH_INFO {
    unsigned flags;
    struct {bool targetAvailable;int outputTechnology;unsigned rotation;} targetInfo;
};
struct DISPLAYCONFIG_MODE_INFO {};
static unsigned activePanel=0,cached=0;
static void cacheRotation(unsigned r) {cached=r;}
static DWORD QueryDisplayConfig(unsigned,UINT32* n,DISPLAYCONFIG_PATH_INFO* out,
                                UINT32*,DISPLAYCONFIG_MODE_INFO*,void*) {
    CHECK(*n>=2);
    out[0]={1,{true,5,3}}; // External monitor, always present.
    out[1]={1,{true,DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL,activePanel}};
    *n=activePanel ? 2 : 1;
    return ERROR_SUCCESS;
}
#include "../controller/PanelRotation.h"

static UCHAR decode(DWORD code) {
    // Match the request dispatch in TouchFilter.cpp.
    switch(code) {
        case IOCTL_TP_ROTATE_0: return 0;
        case IOCTL_TP_ROTATE_90: return 1;
        case IOCTL_TP_ROTATE_180: return 2;
        case IOCTL_TP_ROTATE_270: return 3;
        default: std::abort();
    }
}

struct Raw {int x,y;};
struct Mm {double x,y;};
static Mm expected(Raw r,unsigned panel) {
    // Independent physical coordinates. The short axis spans 54..234 mm.
    const double x=288.0*r.x/3408, y=180.0*r.y/2064;
    switch(panel) {
        case 1:return {x,54+y};
        case 2:return {234-y,x};
        case 3:return {288-x,234-y};
        case 4:return {54+y,288-x};
        default:std::abort();
    }
}
static void nearPoint(Mm actual,Mm want,double tolerance=0.005) {
    if(std::abs(actual.x-want.x)>tolerance || std::abs(actual.y-want.y)>tolerance) {
        std::fprintf(stderr,"Got (%.6f,%.6f) mm, expected (%.6f,%.6f) mm\n",
                     actual.x,actual.y,want.x,want.y);
        std::abort();
    }
}

struct Rig {
    FakeDevice d=elanLayout();
    TP_PARSER parser{};
    Mapper slots{};
    TP_ROTATION rot{};
    TP_REPORT wire{};
    Rig() {
        CHECK(TpParserInit(&parser,&d)==0 && TpElanScanLayout(parser));
    }
    void send(const Raw* raw,unsigned count,bool down=true,bool reversed=false) {
        d.elan.count=count;
        d.elan.scan+=70;
        for(unsigned i=0;i<count;++i) {
            unsigned k=reversed ? count-1-i : i;
            d.elan.slot[i]={down,63-k,{ULONG(raw[k].x),0},{ULONG(raw[k].y),0}};
        }
        UCHAR bytes[61]={1};
        TP_FRAME frame{};
        CHECK(TpParseReport(&parser,bytes,sizeof(bytes),&frame)==TpComplete);
        CHECK(frame.count==count);
        rot.begin(slots.active()==0);
        rot.apply(frame,2880,1800);
        const auto prev=wire.ticks;
        CHECK(TpBuildReport(slots,&frame,prev,(prev+70)*1000,wire));
        CHECK(wire.ticks==prev+70 && wire.bytes[0]==1 && wire.bytes[28]==count);
        CHECK(slots.active()==(down ? int(count) : 0));
        for(unsigned i=0;i<count;++i)
            CHECK(wire.bytes[1+i*5]==((i<<2)|(down ? 3u : 1u)));
    }
    Mm point(unsigned i=0) const {
        CHECK(i<wire.bytes[28]);
        const auto b=wire.bytes+2+5*i;
        constexpr double mm=288.0/65535;
        return {mm*(b[0]+256*b[1]),mm*(b[2]+256*b[3])};
    }
    Mm single(Raw r) {
        send(&r,1);
        return point();
    }
};

static void checkAxes(const PanelRotation& ui,unsigned panel) {
    CHECK(ui.requested()==panel);
    Rig rig;
    rig.rot.requested=decode(ui.requestCode());
    // Each physical 30 mm step is exactly 355 native X or 344 native Y counts.
    constexpr Raw right[]={{355,0},{0,-344},{-355,0},{0,344}};
    constexpr Raw down[]={{0,344},{355,0},{0,-344},{-355,0}};
    const auto a=right[panel-1], b=down[panel-1];
    const Mm center=rig.single({1704,1032});
    nearPoint(center,{144,144});
    for(int u=-1;u<=1;++u) for(int v=-1;v<=1;++v) {
        const auto end=rig.single({1704+u*a.x+v*b.x,1032+u*a.y+v*b.y});
        nearPoint({end.x-center.x,end.y-center.y},{30.0*u,30.0*v},0.010);
    }
}

static void checkGrid(const PanelRotation& ui,unsigned panel) {
    Rig rig;
    rig.rot.requested=decode(ui.requestCode());
    for(unsigned axis=0;axis<2;++axis) {
        Mm prev{};
        for(int i=0;i<=(axis ? 2064 : 3408);++i) {
            const Raw r=axis ? Raw{1704,i} : Raw{i,1032};
            const Mm p=rig.single(r);
            nearPoint(p,expected(r,panel));
            if(i) {
                // Even at the outermost sensor steps there must be no clipping.
                CHECK((p.x==prev.x)!=(p.y==prev.y));
                CHECK(std::hypot(p.x-prev.x,p.y-prev.y)>0.075);
            }
            prev=p;
        }
    }
}

static void checkContacts(const PanelRotation& ui,unsigned panel) {
    Rig rig;
    rig.rot.requested=decode(ui.requestCode());
    Raw points[5]={{0,0},{3408,0},{3408,2064},{0,2064},{1704,1032}};
    rig.send(points,5);
    for(unsigned i=0;i<5;++i) nearPoint(rig.point(i),expected(points[i],panel));

    // A turn arrives while a five-contact gesture is in progress. Shrink the
    // rectangle by 30 mm on each edge and reverse the packet's contact order.
    const unsigned next=panel%4+1;
    PanelRotation changed{};
    changed.restore(next,0);
    rig.rot.requested=decode(changed.requestCode());
    for(unsigned i=0;i<4;++i) {
        points[i].x+=points[i].x ? -355 : 355;
        points[i].y+=points[i].y ? -344 : 344;
    }
    rig.send(points,5,true,true);
    for(unsigned i=0;i<5;++i) nearPoint(rig.point(i),expected(points[i],panel));
    const auto last=rig.wire;
    Raw dummy[5]{};
    rig.send(dummy,5,false);
    for(unsigned i=0;i<5;++i)
        CHECK(std::memcmp(last.bytes+2+5*i,rig.wire.bytes+2+5*i,4)==0);
    rig.send(points,5);
    for(unsigned i=0;i<5;++i) nearPoint(rig.point(i),expected(points[i],next));
}

static void sweepStrokes() {
    unsigned total=0;
    for(unsigned panel=1;panel<=4;++panel) {
        PanelRotation ui;
        activePanel=panel; ui.observe();
        Rig rig;
        rig.rot.requested=decode(ui.requestCode());
        std::printf("%u degrees",(panel-1)*90);
        for(unsigned axis=0;axis<2;++axis) {
            double lo=31,hi=29;unsigned n=0;
            const int step=axis ? 344 : 355;
            const int max=axis ? 2064 : 3408;
            for(int i=0;i+step<=max;++i) {
                auto p=rig.single(axis ? Raw{1704,i} : Raw{i,1032});
                auto q=rig.single(axis ? Raw{1704,i+step} : Raw{i+step,1032});
                auto d=std::hypot(q.x-p.x,q.y-p.y);
                CHECK(std::abs(d-30.0) < 0.003);
                ++total;lo=std::min(lo,d); hi=std::max(hi,d); ++n;
            }
            std::printf(" | %s %u samples %.6f..%.6f mm",axis?"short":"long",n,lo,hi);
        }
        puts("");
    }
    CHECK(total==19100);
}

int main() {
    sweepStrokes();
    for(unsigned panel=1;panel<=4;++panel) {
        PanelRotation ui;
        cached=0;
        activePanel=panel;
        ui.observe();
        CHECK(ui.observing && cached==panel);
        checkGrid(ui,panel);
        checkContacts(ui,panel);
        checkAxes(ui,panel);                   // Auto
        activePanel=0;
        ui.observe();
        CHECK(!ui.observing && cached==panel);
        checkAxes(ui,panel);                   // External only
        ui.restore(0,cached);
        ui.observe();
        checkAxes(ui,panel);                   // Restart while external only
        activePanel=panel%4+1;
        ui.restore(panel,cached);
        ui.observe();
        CHECK(ui.observing && cached==activePanel);
        checkAxes(ui,panel);                   // Manual, panel angle differs
        activePanel=0;
        ui.observe();
        checkAxes(ui,panel);                   // Manual while external only
    }
    std::puts("PASS Z13 square PTP: all native axis steps, corners, 30 mm strokes, diagonals, "
              "five contacts, lifts and rotation in all four orientations.");
    return 0;
}
