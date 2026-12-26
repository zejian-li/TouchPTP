#pragma once
#if !defined(TP_VHF_TEST) || defined(_KERNEL_MODE)
#include <ntddk.h>
#include <wdf.h>
#endif
#include "TouchFrame.h"
#include "TouchClock.h"
#include "../Mapper.h"

// Embed this POD in the filter's nonpaged WDF context. The filter serializes
// Ready/Submit/Release and excludes them before synchronous teardown. VHF
// feature callbacks only access the interlocked host word, never filter locks.
struct TP_VHF {
    PVOID handle;
    volatile LONG host;
    ULONG streamEpoch;
    USHORT width10,height10; // active rectangle after fixed sensor mounting
    TP_SCAN_CLOCK clock;
    BOOLEAN active, failed, elan32;
    // WDF zeroes context storage without running C++ constructors. Store the
    // trivially copyable mapping as bytes between frame submissions.
    UCHAR mapping[sizeof(Mapper)];
    // Keep the HID descriptor valid for the full lifetime of this VHF device.
    UCHAR descriptor[446];
};

// Both physical dimensions use tenths of a millimetre, in the same
// orientation as the mounted panel. VHF always uses the longer side twice.
_IRQL_requires_(PASSIVE_LEVEL)
NTSTATUS TpVhfInit(TP_VHF* state, WDFDEVICE device, USHORT width10, USHORT height10);
_IRQL_requires_(PASSIVE_LEVEL)
void TpVhfCleanup(TP_VHF* state);
_IRQL_requires_max_(DISPATCH_LEVEL)
BOOLEAN TpVhfReady(TP_VHF* state);
_IRQL_requires_max_(DISPATCH_LEVEL)
NTSTATUS TpVhfSubmit(TP_VHF* state, const TP_FRAME* frame, BOOLEAN* submitted);
_IRQL_requires_max_(DISPATCH_LEVEL)
void TpVhfRelease(TP_VHF* state);
