# TouchPTP 0.6.0 hardware test

Run this checklist on each machine separately. Keep the working installer for each one. The first beta decision depends on both completed columns, including recovery. Mark a skipped step as untested.

| Record | Z13 | X1 Tablet Gen 3 |
|---|---|---|
| Windows version and build | | |
| Previous working package | 3.4 | 0.5.2 |
| Expected collection | ELAN9008 Col01 | WCOM511A Col01 |
| Expected virtual square | 288.0 mm | 274.4 mm |
| Candidate ZIP SHA-256 | | |
| Test date and result | | |

Read START-HERE.txt before attempting installation. Use an independent keyboard and mouse, a recovery plan, and a working test-signing environment. Keep the internal screen on for driver checks. Run only one tablet at a time.

| Test | Z13 | X1T3 |
|---|:---:|:---:|
| Detect selects only the expected panel. Status identifies the existing release. | ☐ | ☐ |
| In direct mode, Preflight identifies the layout. DryRun sees five fingers, all released, no invalid frames. | ☐ | ☐ |
| Sign reaches SIGN READY. Old installation and normal direct touch are still usable. | ☐ | ☐ |
| Old driver removed with its own tool. Old startup off. Old Portable app removed if present. Direct touch works after any requested restart. | ☐ | ☐ |
| Probe passes. Direct touch still works before attachment. | ☐ | ☐ |
| Install reaches ATTACH PASSED after a finger tap and lift. AppInstall succeeds. | ☐ | ☐ |
| Open and Geometry show the expected controller and virtual square. Normal direct touch and pen work. | ☐ | ☐ |
| Toggle by mouse, then hold five fingers for 1.2 s and lift. Direct touch returns. Repeat after toggling by finger. | ☐ | ☐ |
| Move, tap, drag, scroll, pinch and three- and four-finger gestures work. Physical keyboard touchpad and pen still work. | ☐ | ☐ |
| Test 0°, 90°, 180° and 270°. Direction follows the panel. Similar-speed 30 mm swipes give comparable pointer travel on both axes. | ☐ | ☐ |
| Lock and resume restore direct touch for sign-in. Test tray exit, startup and the controller closing during pad mode. | ☐ | ☐ |
| Attach and detach a monitor. Check both choices for keeping pad mode on display changes. Verify second-screen-only use if the digitizer remains powered. | ☐ | ☐ |
| Turn off startup. Exit, Remove and AppRemove. Complete requested restarts and verify direct touch, pen and keyboard pad again. | ☐ | ☐ |
| Optional reinstall from the same ZIP after successful removal. | ☐ | ☐ |

If anything fails, stop and capture the first error, step, panel label and Windows build. Use the recovery instructions in START-HERE.txt. Do not deliberately disconnect essential input, force a crash or provoke a boot failure. Redact personal paths, instance IDs, certificate data and recovery keys before sharing results.
