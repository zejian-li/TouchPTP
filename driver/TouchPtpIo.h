#pragma once
// Shared ABI. User mode includes windows.h and winioctl.h first.
// No coordinate or report access. One exclusive owner. Each operation takes
// zero input bytes and a writable TP_STATUS output buffer.
#define TP_DEVICE_PATH L"\\\\.\\TouchPTPPortable"
#define TP_ABI_VERSION 3u
#define TP_LEASE_MS 1600u

#define TP_CTL(code) CTL_CODE(FILE_DEVICE_UNKNOWN, (code), METHOD_BUFFERED, FILE_READ_DATA | FILE_WRITE_DATA)
#define IOCTL_TP_STATUS  TP_CTL(0x800)
#define IOCTL_TP_ENABLE  TP_CTL(0x801)
#define IOCTL_TP_DISABLE TP_CTL(0x802)
#define IOCTL_TP_PING    TP_CTL(0x803)
// Capability-gated protocol 3 extension for an explicit off-screen toggle.
// The request carries no pointer input. Its origin is the same trusted
// controller that handles direct-touch activation.
#define IOCTL_TP_ENABLE_MOUSE TP_CTL(0x804)

// Commands preserve the 3.3.1 wire convention. The controller converts
// panel orientation to command once and the kernel latches changes
// on the next gesture. TP_SQUARE_OK changes geometry only.
#define IOCTL_TP_ROTATE_0   TP_CTL(0x805)
#define IOCTL_TP_ROTATE_90  TP_CTL(0x806)
#define IOCTL_TP_ROTATE_180 TP_CTL(0x807)
#define IOCTL_TP_ROTATE_270 TP_CTL(0x808)
#define TP_ROTATION_OK 0x100u
#define TP_SQUARE_OK   0x200u  // Equal mm per logical unit, profile-specific square

#define TP_READY     0x01u // Hardware ready. Legacy IOCTL_TP_ENABLE also requires TP_SEEN.
#define TP_ENABLED   0x02u
#define TP_LAYOUT_OK 0x04u
#define TP_OUTPUT_OK 0x08u
#define TP_POWERED   0x10u
#define TP_CONTACTS  0x20u
#define TP_SEEN      0x40u // At least one valid complete frame with a finger down.
#define TP_MOUSE_OK  0x80u // IOCTL_TP_ENABLE_MOUSE supported. Check TP_READY and TP_CONTACTS too.

typedef struct _TP_STATUS {
    ULONG version;  // TP_ABI_VERSION
    ULONG flags;    // TP_* bits above
    ULONG error;    // Last diagnostic NTSTATUS, zero if none
    ULONG reads;    // Read completions while this controller was attached
    ULONGLONG frames; // Successfully submitted frames since enable
} TP_STATUS;
