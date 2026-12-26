# TouchPTP internals

## Wacom contact ID exception

All five WCOM511A contact identifiers declare a logical range of 0–1 in 16 bits. The 0.5.1 dry run compared both parsers on the same 490 packets. Strict validation rejected 322. The correction accepted all 490 and produced eight lifts with no contacts remaining. All 845 above-range records had IDs in 2–15. The same five IDs remained down for 1,636 ms and were released. Only aggregate results were used. The tests use invented packets and the measured HID capabilities.

During device preparation, the profile checks `056A:511A`, the full collection identity, report `0C`, 40 bytes, the original 16-bit fields, the axes and layout tag `E48EB45D78B2848D`. It uses all 16 bits of the ID as an opaque key. A maximum observed ID band is insufficient evidence of a firmware limit. The strict descriptor, parser limits on count and coordinates, frame-level uniqueness checks and virtual five-slot mapping remain intact. There is no second decoder in the running kernel. The sensor scan counter serves as a frame key only. Host arrival timing avoids assuming a 100 µs tick for the approximately 95 µs estimate.

The installer compares the physical device metadata with the compiled profile before new signing, probing and staging, and immediately before attachment. The post-attachment check still requires a real finger tap and release. A failure during attachment triggers a rollback attempt. An operating system crash can prevent that rollback. Have independent input and recovery details available.

## Full-panel input

- The geometry is device-independent. Let S be the larger of the active width and height after correcting fixed sensor mounting. Each axis with physical length L maps its normalized position t to (S − L)/2 + L × t in a fixed S × S virtual pad. The driver then rotates every contact together. This gives equal movement per millimetre on both axes with no clipping. On a 288 × 180 mm Z13 this yields the same virtual coordinates as 3.4.
- The controller uses the rotation convention validated on the Z13. Auto follows the internal panel and remembers its last angle in second-screen-only mode. There is a manual tray override. Orientation changes take effect after the last finger lifts.
- The physical screen remains active edge to edge. Inactive margins exist only on the virtual square. Windows edge gestures can behave differently. Pointer acceleration, cursor speed, and gesture recognition remain Windows settings.
- A mouse or finger can toggle the pad. The controller offers a tray icon, opt-in sign-in task and a preference for keeping pad mode across display changes. Hold five fingers for 1.2 seconds and lift to request direct touch. The safety lease, lock handling and return to direct touch on resume remain in place.

## Source map

| Component | Responsibility |
| --- | --- |
| `packaging/Setup.ps1.in` and `tools/package.py` | Select one reviewed panel and dispatch the matching single-target installer |
| `profiles.json` | Exact collection hardware IDs, VID/PID, panel dimensions, mounting and input layout check |
| `tools/profiles.py` | Generates one INF and a matching C++ table from the same reviewed data |
| `hid/TouchParser.h` | Interprets Windows HID parser capabilities, decodes fingers and assembles hybrid frames |
| `driver/TouchProfile.h` | Rejects mixed or unsupported inputs and verifies the selected profile |
| `driver/TouchClock.h` | Uses declared 100 us scan units, the verified Z13 quirk or the host arrival clock |
| `driver/Rotation.h` | Converts panel coordinates to the current desktop orientation between gestures |
| `Mapper.h` and `driver/TouchReport.h` | Map up to 16 source contacts into five virtual slots, including lifts |
| `driver/TouchVhf.cpp` | Creates a Windows virtual Precision Touchpad with a square descriptor sized to the longest physical axis |
| `driver/TouchFilter.cpp` | Gates routing on the device profile, controller ownership, session and lease |
| `controller/` | Native switch, tray, safety confirmation, display, power and sign-in controls |
| `preflight/` and `dryrun/` | Read-only metadata inspection and an optional foreground test |

The reusable boundary is a Windows HID Digitizers / Touch Screen collection (0D/04). Panel resolution, bus and brand alone cannot determine compatibility. The code targets one physical touchscreen and one controller at a time. It does not expose a general kernel input feed. The app has an exclusive, local console control channel and receives aggregate status. Coordinates stay in the kernel during ordinary use.

## Supported HID input

The parser handles one nonzero input report ID, a report-level contact count and one to sixteen finger slots. A finger has a stable ID, an absolute tip switch, optional confidence, and one or two absolute X/Y values per axis with nonnegative 16-bit logical bounds. For paired values the first is the intended point. Hybrid packets must share a scan key. The 16-bit standard 100 us clock is honored. An unlabelled counter on unfamiliar hardware stays a frame key. The measured Z13 delta clock is restricted to that model and layout.

The routing policy is narrower than the parser. Neutralizing a report clears all its payload bytes except the ID. Mixed controls, unrecognized input usages, inadequate contact ID capacity and ungroupable hybrid frames stay outside routing. A device can pass the parser and still fail the routing check. The declared maximum of a count field says how many numbers fit in that field. Verify five simultaneous fingers on hardware for the emergency escape.

A failed profile check leaves the filter in pass-through mode. Direct touch is the default. The controller renews a lease while the pad is active. The filter also handles the emergency hold and power transitions. The app asks for the internal display rotation. The kernel applies static mounting, physical scaling and the latched display transform in that order. The VHF physical descriptor stays fixed for the device lifetime. Test portrait sensitivity separately from direction.

## Adding a device

Run all commands from the source root. The [contribution guide](../CONTRIBUTING.md) explains what to include in a report.

1. Use `Run-Preflight.cmd` from the Diagnostics folder or a local diagnostics build on the target machine. Save the report. Record Windows build, exact full touchscreen hardware ID, VID and PID, device filters and the layout tag. Confirm that the pen and physical pad are separate collections. Never select a generic digitizer usage or an entire vendor as an INF target.
2. With normal direct touch and only one touchscreen present, run `TouchDryRun.exe`. Press **Start test** and follow the one-, two- and five-finger prompts including full lifts. Check the physical HID results independently of the Windows touch stream. Review malformed and interrupted frames, contact lifetimes, scan clock and remaining contacts. Repeat with the keyboard detached. Check pen proximity and palm rejection separately.
3. Review the capability list for unhandled fields and potential side effects of neutralization. Confirm physical dimensions and axis direction. The dry run is evidence for parsing and timing. It does not prove that the kernel driver can load, suppress or route this device safely.
4. For a compatible layout, add one object to `profiles.json`. Use the exact hardware ID with JSON backslash escaping, four hexadecimal characters each for `vid` and `pid` and sixteen for `layoutTag`. Set `width10` and `height10` to active output width and height in tenths of a millimetre. Use the native panel orientation after fixed mounting correction. If the swap flag is used, exchange the raw sensor dimensions too. `transform` uses bit 1 for swap, 2 for output X inversion and 4 for output Y inversion, applied in that order. Values run from 0 to 7. These describe mounting, independent of changing Windows rotation. `reviewed` is a Boolean manual review marker. Only the original fixed Z13 profile can use zero PID and layout tag, because it retains the earlier detailed hardware and layout check.
5. Regenerate and test. Add a synthetic fixture for the actual report structure and negative tests for adjacent collections and descriptor changes before trying hardware. A parser or routing rejection requires a reviewed code change. Do not resolve a rejection by changing only the profile.
6. Before distribution, verify the package on a recoverable Windows test machine with independent input. Exercise direct touch before and after attachment, stylus and physical pad isolation, tap, drag, scroll, multi-finger gestures, lift, rotation during a gesture, lock, suspend, unplug, second-screen-only operation, controller loss and rollback. Validate Windows 10 and 11 separately. The MIT-licensed v0.6.0 alpha uses local test signing. A production release still needs production signing and wider installation and recovery testing.

`TpLayoutTag` is a versioned FNV-1a checksum over the relevant parsed capability fields. It detects ordinary format drift. It does not authenticate hardware or prove that a new firmware revision behaves the same way. Unknown hardware is never enabled by a probe result or a local JSON edit at runtime. Profiles are compiled into the driver.

## Generate a draft from two reports

For an unreviewed device with two 0.6.0 reports, save the clipboard summary as `live.txt` and use the original metadata report. On the development machine, run the command below. No Python installation is needed on the tablet for the diagnostics.

```sh
python tools/candidate.py TouchPTP-report.txt live.txt
```

This checks for a unique touchscreen, candidate routing assessment, five-finger synthetic and live results, and matching IDs and layout tags. It prints a JSON draft to standard output. It does not update the source tree. The generator rejects `reviewed: false`. Treat the suggested dimensions as estimates and the initial mounting transform of zero as an assumption. Inspect the hardware and test results before adding a reviewed record. If the report has no credible physical dimensions or the ID cannot be isolated, inspect it manually. USB and I2C collection aliases are checked by `tools/profiles.py`. Include only one canonical exact hardware ID per collection.

## Source checks

Use Python 3.8 or newer and a C++17 compiler from the repository root.

```sh
python tools/profiles.py --check
python tools/test_all.py
```

After reviewing a new profile, run `python tools/profiles.py` to regenerate `driver/Bindings.h` and `driver/TouchPTPPortable.inf`, then repeat the checks. On Linux, use `python3 tools/test_all.py --cxx g++ --sanitize` for AddressSanitizer and UndefinedBehaviorSanitizer. Host tests use synthetic HID reports and doubles for Windows APIs. The driver tests include both exact X1 and synthetic profile cases. Fictitious profiles are excluded from all generated hardware bindings.

## References

- [Microsoft HID touchscreen collections](https://learn.microsoft.com/windows-hardware/design/component-guidelines/touchscreen-required-hid-top-level-collections)
- [Virtual HID Framework](https://learn.microsoft.com/windows-hardware/drivers/hid/virtual-hid-framework--vhf-)
- [KMDF version history](https://learn.microsoft.com/windows-hardware/drivers/wdf/kmdf-version-history)
- [Windows display rotation](https://learn.microsoft.com/windows/win32/api/wingdi/ne-wingdi-displayconfig_rotation)
- [Microsoft PnPUtil options by Windows version](https://learn.microsoft.com/windows-hardware/drivers/devtest/pnputil-command-syntax)
- [Microsoft Inf2Cat targets](https://learn.microsoft.com/windows-hardware/drivers/devtest/inf2cat)
