// Sweep both native axes through the actual ID policy, normalization,
// mounting, metric transform and encoder. Contact positions are synthetic.
#include <cmath>
#define main existing_wacom_test_main
#include "WacomTests.cpp"
#undef main
#include "../driver/Rotation.h"

int main() {
    Device d=layout();
    d.count=1;
    d.slot[0].id=12;
    TP_PARSER p{};
    CHECK(TpParserInit(&p,&d)==0);
    const TP_PROFILE* profile=nullptr;
    for(const auto& item:TpBindings)
        if(TpIsExactId(item.hardwareId,TpWacomHardwareId)) profile=&item;
    CHECK(profile && TpPrepareProfile(*profile,vid,pid,p));
    CHECK(!profile->transform && !p.useSensorTime);
    unsigned samples=0;
    double lo=31,hi=29;
    for(unsigned rot=0;rot<4;++rot) for(unsigned axis=0;axis<2;++axis) {
        const unsigned limit=axis ? 7316u : 10976u;
        TP_ROTATION rotation{static_cast<UCHAR>(rot),0};
        Mapper mapping{};
        TP_REPORT report{};
        double previous[1200]{};
        for(unsigned pos=0;pos<=limit;++pos) {
            auto& c=d.slot[0];
            c.x=axis ? 5488u : pos;
            c.y=axis ? pos : 3658u;
            d.scan=(d.scan+67u)&65535u;
            TP_FRAME f{};
            UCHAR data[40]={0x0c};
            CHECK(TpParseReport(&p,data,sizeof(data),&f)==TpComplete);
            CHECK(f.count==1 && f.fingers[0].id==12);
            TpOrient(f,profile->transform);
            rotation.begin(mapping.active()==0);
            rotation.apply(f,profile->width10,profile->height10);
            const auto priorTicks=report.ticks;
            CHECK(TpBuildReport(mapping,&f,priorTicks,(priorTicks+100)*1000,report));
            CHECK(report.bytes[28]==1 && report.bytes[1]==3);
            // 40 native units per mm. Centering in a 274.4 mm square
            // leaves 45.75 mm at each end of the short axis.
            const double x=c.x/40.,y=45.75+c.y/40.;
            const double expected[4][2]={{x,y},{y,274.4-x},{274.4-x,274.4-y},{274.4-y,x}};
            const auto* b=report.bytes+2;
            const double actual[2]={274.4*live::CheckReport::word(b)/65535.,
                                    274.4*live::CheckReport::word(b+2)/65535.};
            for(unsigned k=0;k<2;++k) CHECK(std::abs(actual[k]-expected[rot][k])<0.005);
            const double v=actual[axis^(rot&1u)];
            if(pos>=1200) {
                const double mm=std::abs(v-previous[pos%1200]);
                CHECK(std::abs(mm-30)<0.01);
                if(mm<lo) lo=mm;
                if(mm>hi) hi=mm;
                ++samples;
            }
            previous[pos%1200]=v;
        }
    }
    CHECK(samples==63576);
    std::printf("PASS X1 %u simulated strokes, 30 mm per axis, four rotations, %.6f..%.6f mm encoded.\n",samples,lo,hi);
    return 0;
}
