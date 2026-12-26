# Contributing to TouchPTP

A report from an unfamiliar touchscreen can be as useful as a code change. You can collect the two reports below without installing a driver, changing boot settings or using administrator privileges.

## Request support for a touchscreen

Use the same TouchPTP release for both reports. Extract the Windows package to a writable folder and open PowerShell in the folder containing `Setup.cmd`. Use direct touch on the built-in panel and disconnect other touch displays. The pen, keyboard and physical touchpad can stay connected.

1. Run `.\Setup.cmd Detect` and note the result. If the device is unknown or ambiguous, stay with diagnostics. Do not select another model or edit an INF.
2. Run `.\Setup.cmd Preflight`. Find the new text report in `Diagnostics`. If enumeration fails, multiple touchscreens remain or the parser rejects the layout, share that result alone.
3. If preflight identifies one supported input layout, run `.\Setup.cmd DryRun` on the tablet display. Keep the window in front. Slide one finger, then two, lifting fully between prompts. Hold five fingers until the lift prompt and release all five before time runs out. Select **Copy report**.
4. Open a **Touchscreen compatibility** issue. Include the tablet model, Windows build, detection result and the two reports when available. A failed or inconclusive check is useful too.

Review text before posting. Keep the generic hardware IDs, collection suffixes, descriptor fields, layout tag and aggregate counts. Remove device instance paths, serial numbers, account names, machine names and personal paths. Never attach raw input recordings, full memory dumps, signing files, certificates, private keys or recovery keys.

### What reviewers look for

A Windows touch count alone cannot show whether the kernel parser can decode the physical sensor. Compare the Windows and raw HID sections. Check for a peak of five, complete releases, zero remaining contacts and any invalid packets, read errors or interruptions. Explain discrepancies before proposing support. An in-memory test cannot establish that Windows will load a driver or that the gestures work on hardware.

## Report a problem on a recognized panel

Use the **Bug report** form. Include the exact version, the last working version if known, and whether the problem affects direct touch, pad mode or the pen. For direction and sensitivity, include the rotation, display mode and the physical direction of the stroke. For setup failures, include the action you ran and the first error message.

If the pad is active, hold five fingers down for 1.2 seconds and lift to request direct touch. If input is lost, use independent input and follow the recovery instructions in the original package. Do not repeat a crash or reinstall a failed driver just to collect logs. Avoid public issue reports containing sensitive security details.

## Propose a device profile

1. Check that the selected hardware ID belongs to the exact touchscreen collection with usage `000D/0004`. Identify pen and physical pad collections separately. Review the input fields that would be cleared during pad mode.
2. For a new, compatible layout, save the preflight report and clipboard summary as separate text files outside your checkout. From the source root, run `python tools/candidate.py path/to/preflight.txt path/to/live.txt`. A successful result prints an unreviewed draft. If the script refuses the reports, include the reason in the issue.
3. Confirm the active sensor dimensions in tenths of a millimetre, fixed mounting, axis direction, frame grouping and timing. Treat an unlabelled scan counter as a frame key unless its timing has been independently verified. Explain any device-specific logic and limit it to the relevant identity and layout.
4. Add a synthetic fixture for the measured descriptor. Cover contact reordering, lifts, malformed input, negative matches for adjacent collections and a changed layout. Preserve direct input if any check fails. Keep raw user reports out of tests.
5. After review, update `profiles.json` and regenerate both bindings with `python tools/profiles.py`. Include the generated changes to `driver/Bindings.h` and `driver/TouchPTPPortable.inf` together. The generated developer INF is for the build. Use the packaged installer for hardware testing.

## Run the regression suite

On Linux, use Python 3 and a C++17 compiler. From the source root, run

```sh
python3 -B tools/test_all.py --cxx g++ --sanitize
```

On Windows, run `python -B tools/test_all.py --cxx cl` in an x64 Visual Studio developer prompt. See the [README](README.md) for Windows build instructions. Host tests use synthetic input and substitutes for Windows APIs. They do not load a kernel driver.

When submitting changes, describe the observed problem, how you tested the fix and which hardware checks remain open. For a device test, include the exact release and Windows build. Keep each change focused and leave binaries, diagnostic output and local signing material out of the pull request.
