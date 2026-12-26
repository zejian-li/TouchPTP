// Build through FilterTests.py. Use the actual generated profile table,
// simulated HID metadata and VHF calls, and the production callbacks.
// The packet body is a sentinel for checking pass-through and clearing.
// HidP reads from the synthetic contact fixture, not guessed wire offsets.
#define TP_X1_FILTER_TEST
#include "FilterTests.cpp"

static void packet(bool hidden,UCHAR id=0x0c) {
    UCHAR data[40];
    std::memset(data,0x55,sizeof(data));
    data[0]=id;
    Request r; r.data=data; r.bytes=sizeof(data);
    TpRead(&node,&r,sizeof(data));
    CHECK(r.result==pending && r.context==&node);
    Completion c{{0,sizeof(data)}};
    r.done(&r,&node,&c,r.context);
    CHECK(r.result==0 && r.returned==sizeof(data) && data[0]==id);
    for(unsigned i=1;i<sizeof(data);++i) CHECK(data[i]==(hidden ? 0 : 0x55));
}

static void rejected(NTSTATUS status) {
    prepare();
    CHECK(node.error==status && !node.layoutOk && !node.vhfCreated && !(flags()&TP_READY));
    packet(false);
    CHECK(command(IOCTL_TP_ENABLE_MOUSE)==STATUS_DEVICE_NOT_READY);
    CHECK(command(IOCTL_TP_ENABLE)==STATUS_DEVICE_NOT_READY);
    release();
}

static void verifyFive(bool down) {
    // Precomputed corners and center after centering the native 274.4 x
    // 182.9 mm active area in the 274.4 mm virtual Precision Touchpad square.
    constexpr int px[5]={0,65535,0,65535,32768}, py[5]={10926,10926,54609,54609,32768};
    CHECK(last[0]==1 && last[28]==5 && !last[29]);
    for(unsigned j=0;j<5;++j) {
        const auto* c=last+1+5*j;
        CHECK(c[0]>>2==j && bool(c[0]&2)==down);
        CHECK(c[1]+256*c[2]==px[j] && c[3]+256*c[4]==py[j]);
    }
}

int main() {
    node.control=&endpoint; node.watch=&timer; current=&node;
    CHECK(openFile()==0);
    pen=true; rejected(STATUS_NO_SUCH_DEVICE); pen=false;
    ++info.ProductID; rejected(STATUS_NOT_SUPPORTED); info.ProductID=pid;
    ++info.VendorID; rejected(STATUS_NOT_SUPPORTED); info.VendorID=vid;
    descriptorMock.values[13].BitSize=8;
    rejected(STATUS_NOT_SUPPORTED);
    descriptorMock=layout();
    ++descriptorMock.values[16].PhysicalMax; // metadata change invisible to basic finger checks
    rejected(STATUS_NOT_SUPPORTED);
    descriptorMock=layout();
    CHECK(!created && !accepted);

    prepare();
    CHECK(node.layoutOk && node.vhfCreated && created==1 && !node.transform);
    CHECK(TpLayoutTag(node.parser)==tag && !node.parser.useSensorTime && !node.pad.elan32);
    CHECK(node.pad.width10==2744 && node.pad.height10==1829);
    for(unsigned i=0;i<5;++i) {
        CHECK(node.parser.values[3*i+1].LogicalMax==1 && node.parser.slot[i].idMax==65535);
    }
    change(4,3);
    CHECK(flags()&TP_READY);
    auto& d=*node.ppd;
    // Observed ID band 2..15. First verify direct mode and its lift gate.
    d.count=1; d.slot[0].id=2;
    packet(false);
    CHECK(node.fingers==1 && (flags()&TP_SEEN) && command(IOCTL_TP_ENABLE)==STATUS_DEVICE_BUSY);
    d.slot[0].tip=false; packet(false);
    CHECK(!node.fingers && !accepted && command(IOCTL_TP_ENABLE)==0);
    packet(false,0x09);
    CHECK(!node.frames && node.enabled);
    d.slot[0]={2,0,0,true,true}; d.slot[1]={3,10976,0,true,true};
    d.slot[2]={7,0,7316,true,true}; d.slot[3]={9,10976,7316,true,true};
    d.slot[4]={15,5488,3658,true,true};
    d.count=5; d.scan=65535;
    packet(true); verifyFive(true);
    CHECK(node.fingers==5 && node.pad.active && node.frames==1);
    // The host clock mock returns 10000000 x 100 ns. The X1 scan field
    // only identifies frames, including through its 16-bit wrap.
    CHECK(last[26]+256*last[27]==10000 && !node.pad.clock.usedSensor);
    std::swap(d.slot[0],d.slot[3]); d.scan=0;
    packet(true); verifyFive(true);
    CHECK(last[26]+256*last[27]==10001 && !node.pad.clock.usedSensor);
    for(auto& c:d.slot) { c.tip=false; c.x=11; c.y=11; }
    packet(true); verifyFive(false);
    CHECK(!node.fingers && !node.pad.active && !node.escape && node.frames==3);

    // Check an uninterrupted stationary hold. Test larger synthetic IDs
    // with colliding low bytes to catch unsigned-key truncation.
    std::swap(d.slot[0],d.slot[3]);
    d.slot[0]={1,0,0,true,true}; d.slot[1]={257,10976,0,true,true};
    d.slot[2]={7,0,7316,true,true}; d.slot[3]={9,10976,7316,true,true};
    d.slot[4]={65535,5488,3658,true,true};
    packet(true); verifyFive(true);
    static_assert(escapeMs==1200);
    advance(1199); CHECK(node.enabled && node.pad.active);
    advance(1);
    CHECK(!node.enabled && !node.pad.active && node.error==STATUS_CANCELLED && node.drain);
    verifyFive(false);
    CHECK(command(IOCTL_TP_ENABLE_MOUSE)==STATUS_DEVICE_BUSY);
    for(auto& c:d.slot) c.tip=false;
    packet(true);
    CHECK(!node.drain && !node.fingers);
    d.count=1; d.slot[0].tip=true; packet(false);
    CHECK(node.fingers==1 && node.seen);
    d.slot[0].tip=false; packet(false);

    // The local ID exception may not relax duplicate-ID validation.
    CHECK(command(IOCTL_TP_ENABLE_MOUSE)==0);
    d.count=2; d.slot[0].tip=d.slot[1].tip=true; d.slot[0].id=d.slot[1].id=3;
    packet(false);
    CHECK(!node.enabled && !node.pad.active && node.error==STATUS_DATA_ERROR);
    release(); TpClose(&owner); TpCleanup(&node);
    CHECK(!locked && !allocations && !current && deleted==created);
    std::puts("Wacom X1 filter passed. Exact profile, pass-through, host timing, geometry, IDs, lifts and hold-to-exit.");
}
