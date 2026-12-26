#!/usr/bin/env python3
"""Generate the paired C++ and Windows INF bindings from reviewed profiles."""

import argparse
import json
from pathlib import Path
import re
import sys


ROOT = Path(__file__).resolve().parents[1]
FIELDS = {"hardwareId", "vid", "pid", "width10", "height10",
          "transform", "layoutTag", "reviewed"}
Z13 = r"HID\VEN_ELAN&DEV_9008&Col01"
X1 = r"HID\VEN_WCOM&DEV_511A&Col01"

# Full collection hardware IDs only. Neither HID usages nor class IDs identify
# a specific collection. The runtime still has to verify digitizer usage 0D/04.
USB = re.compile(
    r"HID\\VID_([0-9A-F]{4})&PID_([0-9A-F]{4})"
    r"(?:&REV_[0-9A-F]{4})?(?:&MI_([0-9A-F]{2}))?&COL([0-9A-F]{2})"
)
I2C = re.compile(
    r"HID\\(?:VEN_([A-Z]{3,4})&DEV_([0-9A-F]{4})(?:&REV_[0-9A-F]{4})?"
    r"|([A-Z]{3,4})([0-9A-F]{4}))&COL([0-9A-F]{2})"
)
VENDORS = {"ELAN": 0x04F3, "WCOM": 0x056A, "WACF": 0x056A}


def unique_fields(pairs):
    obj = {}
    for key, value in pairs:
        if key in obj:
            raise ValueError(f"duplicate JSON key {key!r}")
        obj[key] = value
    return obj


def hex_number(profile, key, digits):
    value = profile[key]
    if not isinstance(value, str) or not re.fullmatch(r"[0-9A-Fa-f]{%d}" % digits, value):
        raise ValueError(f"{key} must contain exactly {digits} hexadecimal digits")
    return int(value, 16)


def collection_key(hardware_id, vid, pid):
    """Treat revision-specific and compact aliases as one collection."""
    if not isinstance(hardware_id, str) or not hardware_id.isascii():
        raise ValueError("hardwareId must be an ASCII string")
    name = hardware_id.upper()
    if name.endswith("&COL00"):
        raise ValueError("collection number must be nonzero")
    usb = USB.fullmatch(name)
    if usb:
        vendor, product, interface, collection = usb.groups()
        if (vid, pid) != (int(vendor, 16), int(product, 16)):
            raise ValueError("VID/PID must match the USB hardware ID")
        if (vid, pid, interface, collection) == (0x17EF, 0x60B5, "02", "03"):
            raise ValueError("the known ThinkPad touchpad is not a touchscreen")
        return ("USB", vendor, product, interface, collection)
    i2c = I2C.fullmatch(name)
    if not i2c:
        raise ValueError("expected an exact HID collection ID ending in &ColNN")
    vendor, device, short_vendor, short_device, collection = i2c.groups()
    vendor, device = vendor or short_vendor, device or short_device
    if vendor in {"HID", "KBD", "KEY", "PEN", "MOUS"} or device == "0000":
        raise ValueError("unsupported I2C device identifier")
    # ACPI DEV is not necessarily the numeric HID PID. Use the reviewed
    # device attributes for that check when the filter starts.
    if vendor in VENDORS and vid != VENDORS[vendor]:
        raise ValueError(f"VID does not match {vendor}")
    if (vendor, device) == ("ELAN", "9008") and hardware_id != Z13:
        raise ValueError("only the original Z13 finger collection is supported for ELAN9008")
    if (vendor, device) == ("WCOM", "511A") and hardware_id != X1:
        raise ValueError("only the verified WCOM511A Col01 finger collection can use this profile")
    return ("I2C", vendor, device, collection)


def validated(profile):
    if not isinstance(profile, dict) or set(profile) != FIELDS:
        raise ValueError("expected precisely these fields: " + ", ".join(sorted(FIELDS)))
    if profile["reviewed"] is not True:
        raise ValueError("each profile requires explicit review (reviewed must be true)")
    for name, lo, hi in (("width10", 1, 32767), ("height10", 1, 32767), ("transform", 0, 7)):
        n = profile[name]
        if type(n) is not int or not lo <= n <= hi:
            raise ValueError(f"{name} must be an integer from {lo} through {hi}")
    vid = hex_number(profile, "vid", 4)
    pid = hex_number(profile, "pid", 4)
    tag = hex_number(profile, "layoutTag", 16)
    hardware_id = profile["hardwareId"]
    key = collection_key(hardware_id, vid, pid)
    width, height, transform = profile["width10"], profile["height10"], profile["transform"]
    z13 = hardware_id == Z13
    if z13:
        if (vid, pid, width, height, transform, tag) != (0x04F3, 0, 2880, 1800, 0, 0):
            raise ValueError("the original Z13 binding is fixed")
    elif hardware_id == X1:
        if (vid, pid, width, height, transform, tag) != (0x056A, 0x511A, 2744, 1829, 0, 0xE48EB45D78B2848D):
            raise ValueError("the WCOM511A ID exception requires the exact X1 profile")
    elif not vid or not pid or not tag:
        raise ValueError("new profiles require nonzero vid, pid and layoutTag")
    return key, (hardware_id, vid, pid, width, height, transform, tag, z13)


def read_profiles(path):
    doc = json.loads(path.read_text(encoding="utf-8-sig"), object_pairs_hook=unique_fields)
    if not isinstance(doc, dict) or set(doc) != {"profiles"}:
        raise ValueError("expected a single profiles array")
    if not isinstance(doc["profiles"], list) or not doc["profiles"]:
        raise ValueError("profiles must be a nonempty array")
    records, seen = [], set()
    for i, profile in enumerate(doc["profiles"]):
        try:
            key, record = validated(profile)
            if key in seen:
                raise ValueError("duplicate or overlapping collection hardware ID")
        except ValueError as exc:
            raise ValueError(f"profiles[{i}] {exc}") from exc
        seen.add(key)
        records.append(record)
    return sorted(records, key=lambda r: r[0].casefold())


def header(records):
    lines = ["#pragma once", "// Generated by tools/profiles.py from profiles.json.",
             "inline constexpr TP_PROFILE TpBindings[] = {"]
    for name, vid, pid, width, height, transform, tag, z13 in records:
        literal = name.replace("\\", "\\\\")
        pid_text = f"0x{pid:04x}" if pid else "0"
        tag_text = f"0x{tag:016x}ULL" if tag else "0ULL"
        lines.append(f'    {{ L"{literal}", 0x{vid:04x}, {pid_text}, {width}, {height}, '
                     f'{transform}, {tag_text}, {str(z13).lower()} }},')
    return "\n".join(lines + ["};", ""]).encode("ascii")


def inf(records):
    models = "\n".join(f"%Description% = TouchPTPPortable,{r[0]}" for r in records)
    template = r"""; Generated by tools/profiles.py from profiles.json.
; Apply the filter only to the reviewed HID collections below.
[Version]
Signature   = "$WINDOWS NT$"
Class       = Extension
ClassGuid   = {e2f84ce7-8efa-411c-aa69-97454ca4cb57}
ExtensionId = {4188f598-030f-4e16-bcd2-536abc414a48}
Provider    = %Provider%
DriverVer   = 12/26/2026,0.6.0.0
CatalogFile = TouchPTPPortable.cat
PnpLockdown = 1

[Manufacturer]
%Provider% = TouchPTP,NTamd64.10.0...19041

[TouchPTP.NTamd64.10.0...19041]
@MODELS@

[SourceDisksNames]
1 = %Media%

[SourceDisksFiles]
TouchPTPPortable.sys = 1

[DestinationDirs]
DriverFiles = 13

[TouchPTPPortable.NT]
CopyFiles = DriverFiles

[DriverFiles]
TouchPTPPortable.sys

[TouchPTPPortable.NT.Services]
AddService = TouchPTPPortable,0x00000000,FilterService

[FilterService]
DisplayName   = %Description%
ServiceType   = 1
StartType     = 3
ErrorControl  = 1
ServiceBinary = %13%\TouchPTPPortable.sys

[TouchPTPPortable.NT.Filters]
AddFilter = TouchPTPPortable,,Upper
AddFilter = vhf,,Lower

[Upper]
FilterPosition = Upper

[Lower]
FilterPosition = Lower

[TouchPTPPortable.NT.Wdf]
KmdfService = TouchPTPPortable,TouchFramework

[TouchFramework]
KmdfLibraryVersion = 1.31

[Strings]
Provider    = "TouchPTP Project"
Description = "TouchPTP Portable touchscreen collection filter"
Media       = "TouchPTP Portable driver package"
"""
    return template.replace("@MODELS@", models).replace("\n", "\r\n").encode("ascii")


def generate(root, check=False):
    records = read_profiles(root / "profiles.json")
    outputs = {"Bindings.h": header(records), "TouchPTPPortable.inf": inf(records)}
    stale = []
    for filename, data in outputs.items():
        dest = root / "driver" / filename
        if dest.is_file() and dest.read_bytes() == data:
            continue
        if check:
            stale.append(filename)
        else:
            dest.write_bytes(data)
    if stale:
        raise ValueError("missing or stale files in driver/: " + ", ".join(stale)
                         + ". Run tools/profiles.py to regenerate them.")
    return len(records)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="compare generated bytes without writing")
    args = parser.parse_args()
    try:
        count = generate(ROOT, args.check)
    except (OSError, ValueError) as exc:
        print(f"profiles.json: {exc}", file=sys.stderr)
        return 1
    print(f"Bindings.h and TouchPTPPortable.inf match {count} reviewed profile(s).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
