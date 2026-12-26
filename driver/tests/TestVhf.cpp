// One translation unit. Build in this directory with e.g.
// g++ -std=c++17 -Wall -Wextra -Werror TestVhf.cpp -o test-vhf
// or cl /EHsc /std:c++17 /W4 TestVhf.cpp
// Real TouchVhf.cpp, simulated kernel interfaces. No WDK or device needed.
// Tests interleaved calls on one thread, not actual kernel concurrency.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#define TP_VHF_TEST 1
#define _IRQL_requires_(level)
#define _IRQL_requires_max_(level)
#define _Use_decl_annotations_
#define RtlZeroMemory(dst,n) std::memset(static_cast<void*>(dst),0,n)
#define RtlCopyMemory(dst,src,n) std::memcpy(dst,src,n)
using UCHAR=uint8_t;
using PUCHAR=UCHAR*;
using BOOLEAN=UCHAR;
using USHORT=uint16_t;
using ULONG=uint32_t;
using LONG=int32_t;
using ULONG64=uint64_t;
using ULONGLONG=ULONG64;
using PVOID=void*;
using NTSTATUS=LONG;
using WDFDEVICE=PVOID;
using VHFHANDLE=PVOID;
using VHFOPERATIONHANDLE=PVOID;
constexpr BOOLEAN TRUE=1, FALSE=0;
constexpr LONG STATUS_SUCCESS=0, STATUS_NOT_SUPPORTED=-1, STATUS_BUFFER_TOO_SMALL=-2,
    STATUS_INVALID_PARAMETER=-3, STATUS_DEVICE_NOT_READY=-4, ioFailure=-5;
bool NT_SUCCESS(LONG value) {return value>=0;}
LONG InterlockedCompareExchange(volatile LONG* p,LONG value,LONG test) {
    LONG old=*p;
    if(old==test) *p=value;
    return old;
}
struct HID_XFER_PACKET {PUCHAR reportBuffer; ULONG reportBufferLen; UCHAR reportId;};
using PHID_XFER_PACKET=HID_XFER_PACKET*;
using EVT_VHF_ASYNC_OPERATION=void(PVOID,VHFOPERATIONHANDLE,PVOID,PHID_XFER_PACKET);
struct VHF_CONFIG {
    PVOID VhfClientContext;
    EVT_VHF_ASYNC_OPERATION *EvtVhfAsyncOperationGetFeature,*EvtVhfAsyncOperationSetFeature;
    USHORT ProductID,VersionNumber,length;
    PUCHAR bytes;
};
WDFDEVICE WdfDeviceWdmGetDeviceObject(WDFDEVICE device) {return device;}
void VHF_CONFIG_INIT(VHF_CONFIG* c,PVOID,USHORT length,PUCHAR bytes) {
    *c={}; c->length=length; c->bytes=bytes;
}

VHF_CONFIG fake{};
int created=0, deleted=0, accepted=0;
LONG createResult=0, startResult=0, submitResult=0;
UCHAR last[30]{};
void (*interleave)()=nullptr;
ULONGLONG KeQueryInterruptTimePrecise(ULONG64* qpc) {
    *qpc=0;
    if(interleave) {auto run=interleave; interleave=nullptr; run();}
    return 10000000;
}
LONG VhfCreate(VHF_CONFIG* c,VHFHANDLE* out) {
    ++created;
    fake=*c;
    if(NT_SUCCESS(createResult)) *out=c->VhfClientContext;
    return createResult;
}
void VhfDelete(VHFHANDLE h,BOOLEAN wait) {assert(h==fake.VhfClientContext && wait); ++deleted;}
LONG VhfReadReportSubmit(VHFHANDLE h,PHID_XFER_PACKET packet) {
    assert(h==fake.VhfClientContext && packet->reportId==1 && packet->reportBufferLen==sizeof(last));
    assert(packet->reportBuffer[0]==1);
    if(NT_SUCCESS(submitResult)) {
        std::memcpy(last,packet->reportBuffer,sizeof(last)); ++accepted;
    }
    return submitResult;
}
constexpr LONG pending=127;
LONG VhfAsyncOperationComplete(VHFOPERATIONHANDLE op,NTSTATUS status) {
    auto result=static_cast<LONG*>(op);
    assert(*result==pending);
    *result=status;
    return STATUS_SUCCESS;
}
LONG feature(bool write,UCHAR id,PUCHAR data,ULONG length) {
    LONG result=pending;
    HID_XFER_PACKET packet{data,length,id};
    auto cb=write ? fake.EvtVhfAsyncOperationSetFeature : fake.EvtVhfAsyncOperationGetFeature;
    assert(cb && fake.VhfClientContext);
    cb(fake.VhfClientContext,&result,nullptr,&packet);
    assert(result!=pending);
    return result;
}
void change(UCHAR id,UCHAR value) {
    UCHAR bytes[2]={id,value};
    assert(feature(true,id,bytes,2)==STATUS_SUCCESS);
}
void expect(UCHAR id,UCHAR value,ULONG size=2) {
    UCHAR bytes[258];
    std::memset(bytes,0xCC,sizeof(bytes));
    assert(feature(false,id,bytes,size)==STATUS_SUCCESS);
    assert(bytes[0]==id && bytes[1]==value && bytes[size]==0xCC);
    for(ULONG i=2;i<size;++i) assert(!bytes[i]);
}
LONG VhfStart(VHFHANDLE h) {
    assert(h==fake.VhfClientContext);
    // VHF may invoke callbacks before VhfStart returns.
    expect(4,0); expect(5,3);
    return startResult;
}
#include "../TouchVhf.cpp"

// Walk the actual short items passed to VhfCreate. Interpret global PUSH/POP
// and collection nesting independently of the report writer.
void checkDescriptor(unsigned width, unsigned height) {
    struct Globals {unsigned page,id,size,count,logical,physical,unit,exp;} g{},saved{};
    unsigned bits[6]{},usage=0,previous=0,depth=0,tlc=0,fingers=0,x=0,y=0;
    bool pushed=false;
    for(unsigned i=0;i<fake.length;) {
        unsigned header=fake.bytes[i++], n=header&3, v=0;
        if(n==3) n=4;
        assert(i+n<=fake.length);
        for(unsigned j=0;j<n;++j) v|=unsigned(fake.bytes[i++])<<(8*j);
        switch(header&0xfc) {
        case 0x04:g.page=v;break;
        case 0x08:previous=usage;usage=v;break;
        case 0x24:g.logical=v;break;
        case 0x44:g.physical=v;break;
        case 0x54:g.exp=v;break;
        case 0x64:g.unit=v;break;
        case 0x74:g.size=v;break;
        case 0x84:g.id=v;break;
        case 0x94:g.count=v;break;
        case 0xa4:assert(!pushed);saved=g;pushed=true;break;
        case 0xb4:assert(pushed);g=saved;pushed=false;break;
        case 0xa0:
            if(!depth) {assert(g.page==13 && usage==(tlc ? 14u : 5u) && v==1); ++tlc;}
            else if(tlc==1) {assert(v==2 && g.page==13 && usage==0x22); ++fingers;}
            ++depth; break;
        case 0xc0:assert(depth);--depth;break;
        case 0x80:
            assert(g.id==1 && tlc==1 && depth);
            if(g.page==1) {
                assert(g.size==16 && g.count==1 && g.unit==0x11 && g.exp==14 && g.logical==65535);
                if(usage==0x30) {assert(g.physical==width && bits[1]==40*x+8);++x;}
                else {assert(usage==0x31 && g.physical==height && bits[1]==40*y+24);++y;}
            } else if(depth==2) {
                assert(g.page==13 && ((previous==0x47 && usage==0x42 && g.size==1 && g.count==2) ||
                    (usage==0x51 && g.logical==4 && g.size==6 && g.count==1)));
            } else if(usage==0x56) {
                assert(bits[1]==200 && g.unit==0x1001 && g.exp==12 && g.size==16);
            } else if(usage==0x54) {assert(bits[1]==216 && g.logical==5 && g.size==8);}
            else assert(g.page==9 && bits[1]>=224);
            bits[1]+=g.size*g.count;
            break;
        case 0xb0:
            assert(g.id>=2 && g.id<=5 && tlc==(g.id<4 ? 1u : 2u));
            if(g.id==2) assert(previous==0x55 && usage==0x59 && g.size==4);
            if(g.id==3) assert(g.page==0xff00 && usage==0xc5 && g.size==8);
            if(g.id==4) assert(g.page==13 && usage==0x52 && g.size==8);
            if(g.id==5 && !bits[5]) assert(previous==0x57 && usage==0x58 && g.size==1);
            bits[g.id]+=g.size*g.count;
            break;
        default:assert((header&12)!=0); // No other main items.
        }
        if(!(header&12)) usage=previous=0;
    }
    assert(!pushed && !depth && tlc==2 && fingers==5 && x==5 && y==5);
    assert(bits[1]==232 && bits[2]==8 && bits[3]==2048 && bits[4]==8 && bits[5]==8);
}

int main() {
    TP_VHF state{};
    assert(TpVhfInit(nullptr,nullptr,2880,1800)==STATUS_INVALID_PARAMETER);
    assert(TpVhfInit(&state,nullptr,0,1800)==STATUS_INVALID_PARAMETER);
    assert(TpVhfInit(&state,nullptr,2880,0)==STATUS_INVALID_PARAMETER);
    assert(TpVhfInit(&state,nullptr,32768,1800)==STATUS_INVALID_PARAMETER);
    assert(TpVhfInit(&state,nullptr,2880,65535)==STATUS_INVALID_PARAMETER);
    assert(!created && !state.handle);
    createResult=ioFailure;
    assert(TpVhfInit(&state,nullptr,2880,1800)==ioFailure && !state.handle && !deleted);
    createResult=0; startResult=ioFailure;
    assert(TpVhfInit(&state,nullptr,2880,1800)==ioFailure && !state.handle && deleted==1);
    startResult=0;
    assert(TpVhfInit(&state,nullptr,2880,1800)==0 && !TpVhfReady(&state));
    checkDescriptor(2880,2880);
    assert(fake.ProductID==0x7056 && fake.VersionNumber==3);
    assert(state.width10==2880 && state.height10==1800);
    // FNV-1a regression checksum of the 446 bytes in the verified 3.4 Z13
    // descriptor, independent of the current template and the item walker.
    uint32_t hash=2166136261u;
    assert(fake.bytes==state.descriptor && fake.length==446);
    for(unsigned i=0;i<fake.length;++i) hash=(hash^fake.bytes[i])*16777619u;
    assert(hash==0xbdc53fc9u);
    assert(std::memcmp(fake.bytes,descriptorTemplate,fake.length)==0);
    const VHF_CONFIG original=fake;
    UCHAR saved[446];
    std::memcpy(saved,fake.bytes,sizeof(saved));

    // The mock dispatches operations through the last selected config.
    // Keep the reference pad alive while starting a second 3:2 pad.
    TP_VHF second{};
    assert(TpVhfInit(&second,nullptr,2745,1830)==0);
    assert(fake.bytes==second.descriptor && fake.bytes!=original.bytes);
    assert(fake.length==original.length && state.handle!=second.handle);
    checkDescriptor(2745,2745);
    assert(std::memcmp(saved,original.bytes,sizeof(saved))==0);
    assert(std::memcmp(saved,descriptorTemplate,sizeof(saved))==0);
    TpVhfCleanup(&second);
    assert(TpVhfInit(&second,nullptr,1,32767)==0);
    checkDescriptor(32767,32767);
    assert(second.width10==1 && second.height10==32767);
    assert(state.width10==2880 && state.height10==1800);
    TpVhfCleanup(&second);
    fake=original;
    assert(std::memcmp(saved,fake.bytes,sizeof(saved))==0);
    checkDescriptor(2880,2880);
    expect(2,0x25,257); expect(3,0,257);
    UCHAR bytes[256]={5,3};
    assert(feature(false,3,bytes,sizeof(bytes))==STATUS_BUFFER_TOO_SMALL);
    assert(feature(false,5,nullptr,2)==STATUS_BUFFER_TOO_SMALL);
    assert(feature(true,4,bytes,2)==STATUS_INVALID_PARAMETER);
    assert(feature(true,5,bytes,1)==STATUS_BUFFER_TOO_SMALL);
    assert(feature(true,2,bytes,2)==STATUS_NOT_SUPPORTED);
    assert(feature(false,99,bytes,2)==STATUS_NOT_SUPPORTED);
    change(4,2); expect(4,0);
    TP_FRAME sample{};
    sample.count=1;
    sample.fingers[0]={63,123,246,1,1};
    BOOLEAN sent=TRUE;
    auto submit=[&](){return TpVhfSubmit(&state,&sample,&sent);};
    assert(submit()==STATUS_DEVICE_NOT_READY && !sent);
    change(4,3); expect(4,3);
    assert(TpVhfReady(&state));
    interleave=[](){change(4,0);change(4,3);};
    assert(submit()==STATUS_DEVICE_NOT_READY && !sent && !accepted && !state.active);
    assert(submit()==0 && sent && accepted==1 && last[1]==3 && last[28]==1 && !last[29]);
    change(5,1); expect(5,1);
    assert(TpVhfReady(&state)); // Buttons off only.
    sample.fingers[0].x=255;
    submitResult=ioFailure;
    assert(submit()==ioFailure && !sent && accepted==1 && state.active);
    submitResult=0;
    interleave=[](){change(5,2);change(5,3);};
    assert(submit()==STATUS_DEVICE_NOT_READY && !sent && !TpVhfReady(&state));
    TpVhfRelease(&state);
    assert(accepted==2 && last[1]==0 && last[2]==123 && last[4]==246 && last[28]==1);
    assert(TpVhfReady(&state) && submit()==0 && sent && accepted==3);
    change(4,0);
    TpVhfRelease(&state);
    assert(accepted==4 && last[1]==0 && !TpVhfReady(&state));
    change(4,3);
    assert(submit()==0 && sent && accepted==5);
    submitResult=ioFailure;
    TpVhfRelease(&state);
    assert(state.failed && !TpVhfReady(&state));
    TpVhfCleanup(&state); TpVhfCleanup(&state);
    assert(created==5 && deleted==4 && !state.handle);
    std::puts("VHF mock checks passed for square geometry, isolation, descriptor, features, lifecycle, mode changes, submission and lifts.");
}
