# TouchPTP Portable

> [!WARNING]
> **v0.6.0 works only on the two specific machines we tested** — an **ASUS ROG Flow Z13 (2025)** with ELAN9008 and a **Lenovo ThinkPad X1 Tablet Gen 3** with WCOM511A.
>
> Even another unit of the same model can have a different digitizer or firmware. No other hardware is supported. If your panel fails detection, **stop at the read-only diagnostics**. Leave Windows boot settings unchanged.

**v0.6.0 alpha** · Windows 10 build 19041 or newer and Windows 11 · x64 · [MIT](LICENSE)

Turn the whole touchscreen into a Windows Precision Touchpad while keeping the desktop visible and interactive. Switch between direct touch and touchpad mode from the tray with a finger or mouse. Windows handles tapping, dragging, scrolling, zooming and multi-finger gestures.

The driver accounts for rotation and physical panel dimensions so equal finger travel on either axis produces comparable pointer movement. With an external monitor, the dark tablet screen can still act as a touchpad if the digitizer remains powered. The controller offers sign-in startup, minimize to tray and a choice of whether to keep touchpad mode when displays change.

**To restore direct touch, hold five fingers on the screen for 1.2 seconds, then lift them all.** This requires a working input stack. Keep an independent keyboard and mouse connected during setup and testing.

[Get the release](https://github.com/zejian-li/TouchPTP/releases/tag/v0.6.0) · [Check your screen](#check-your-screen) · [Enable test signing](#enable-test-signing) · [Install](#install-or-upgrade) · [Recover and remove](#recover-and-remove) · [Build](#build-from-source)

## Tested hardware

The **same v0.6.0 installer passed on both test machines**. It requires one internal touchscreen and checks the exact finger collection, device identity and HID report layout. The same driver runs on both panels. Setup selects a separate installation file for each and leaves the pen and physical touchpad alone.

| Tested machine | Required touchscreen hardware ID | Active area |
|---|---|---|
| ASUS ROG Flow Z13 (2025) | `HID\VEN_ELAN&DEV_9008&Col01` | 288.0 × 180.0 mm |
| Lenovo ThinkPad X1 Tablet Gen 3 | `HID\VEN_WCOM&DEV_511A&Col01` | 274.4 × 182.9 mm |

## Check your screen

1. Download **TouchPTP-Portable-0.6.0-x64.zip** from [the v0.6.0 release assets](https://github.com/zejian-li/TouchPTP/releases/tag/v0.6.0). The automatic source archives are for developers.
2. In Windows PowerShell, open the download folder and compare the SHA-256 digest with the value below. Stop if it differs.

   ```powershell
   Get-FileHash .\TouchPTP-Portable-0.6.0-x64.zip -Algorithm SHA256
   ```

   `b4f7cbe8ee0f957643da7fa31b2346219c208365df15aae659c2d2c0a202e1a9`

3. If Windows has blocked the verified ZIP, open **Properties → Unblock → Apply**. Extract the entire archive into a new writable local folder. Turn on the tablet display, use direct touch and disconnect other touchscreens.
4. Double-click **Setup.cmd** for the menu, or open a normal Windows PowerShell window in the folder containing it. These steps require no administrator rights, test signing or firmware changes.

   ```powershell
   .\Setup.cmd Detect
   .\Setup.cmd Preflight
   .\Setup.cmd DryRun
   ```

**Detect** must show the expected tablet and `HID profile verified`. **Preflight** saves a local text report in `Diagnostics`. **DryRun** processes touch in the foreground for 15 seconds. Follow the prompts with one, two and five fingers, then copy the summary. It never injects or suppresses touches.

If detection is ambiguous or fails, stop here. To [request support for another screen](CONTRIBUTING.md), review and redact both reports before sharing. Never force a different profile or install an INF by hand.

## Enable test signing

> [!CAUTION]
> This experimental kernel driver is test-signed locally. **Test mode weakens driver trust checks across the running Windows installation**, including for drivers unrelated to TouchPTP. Turning off Secure Boot also reduces boot protection. Use a recoverable test PC. A driver failure can disable touch or crash Windows. Setup does not change boot settings.

Save your work, prepare recovery media and keep independent input connected. If BitLocker or Device Encryption is active, [locate the recovery key](https://support.microsoft.com/en-us/windows/find-your-bitlocker-recovery-key-6b71ad27-0b89-ea08-f143-056f5ab347d6) and keep it available offline before changing boot or firmware settings. Follow the [BitLocker suspension and resumption guidance](https://learn.microsoft.com/en-us/troubleshoot/windows-client/windows-security/suspend-bitlocker-protection-non-microsoft-updates) for your PC. Stop if a managed device policy prevents changes.

1. Boot the Windows installation you intend to test. Open **Windows PowerShell as administrator** in the extracted folder and run `.\Setup.cmd Status`. If **Test signing** already reads **True**, skip to [installation](#install-or-upgrade).
2. In the elevated window, turn on test signing for the current Windows boot entry.

   ```powershell
   bcdedit.exe /set TESTSIGNING ON
   ```

3. If Windows says **Secure Boot policy** protects the setting, use **Settings → System → Recovery** on Windows 11 or **Settings → Update & Security → Recovery** on Windows 10. Under **Advanced startup**, click **Restart now**, then choose **Troubleshoot → Advanced options → UEFI Firmware Settings → Restart**. On your own test machine, disable **Secure Boot** using the manufacturer's instructions, save and return to Windows. Leave the TPM, firmware keys and boot mode alone. Repeat step 2. Stop on any unresolved error.
4. After the command succeeds, **restart Windows**. Open the extracted folder again and verify the active state.

   ```powershell
   .\Setup.cmd Status
   ```

   Look for **Test signing  True**. If it is false, stop. A Test Mode watermark can also appear on the desktop. Resume any suspended BitLocker protection and confirm it is active.

Keep signature enforcement and integrity checks enabled. Leave Memory Integrity enabled if it is already on. TouchPTP checks for ordinary signature enforcement and signs the driver before loading it. Keep test signing on while this driver is installed.

Microsoft references include [loading test-signed drivers](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/the-testsigning-boot-configuration-option), [BCDEdit options](https://learn.microsoft.com/en-us/windows-hardware/drivers/devtest/bcdedit--set) and [UEFI settings](https://support.microsoft.com/en-us/windows/security/devicesecurity/windows-11-and-secure-boot).

## Install or upgrade

Read **START-HERE.txt** inside the ZIP first. The [full procedure](packaging/START-HERE.txt.in) covers individual steps, upgrade commands and partial installs. Keep the original working package and recovery instructions. Signing and timestamping require internet access.

1. **Sign.** If upgrading, disable sign-in startup and exit the old controller. Leave its driver installed. Run `.\Setup.cmd Sign`, review the prompts and type `SIGN100`. Wait for `SIGN READY`. Setup creates a local 100-year test certificate, timestamps the SYS and CAT files, verifies both, then removes temporary trust and the private key. Keep all signed lab material private.
2. **Upgrades only.** Use the **old version's own removal tool** as directed after `SIGN READY`. Remove the old Portable 0.5.x app if installed. Complete any required restarts and confirm direct touch works.
3. **Finish.** Run `.\Setup.cmd Finish`. Confirm `TEST100` for Probe, which trusts the public test certificate machine-wide until removal. Wait for `PROBE PASSED` and check ordinary touch. Confirm `STAGE`, save the recovery details displayed on screen, then confirm `ATTACH`. Tap the target on the tablet and lift within 30 seconds. Expect `ATTACH PASSED`, then let app installation finish. If a step fails, follow the individual recovery or resume steps in **START-HERE.txt**.
4. **Open.** Run `.\Setup.cmd Open` as the normal desktop user, then `.\Setup.cmd Geometry`. Confirm direct touch, pen input, pointer movement and the five-finger escape before enabling startup or disconnecting independent controls. Use the [hardware checklist](HARDWARE-TEST.md) to record results.

## Recover and remove

If the driver responds, hold five fingers down for 1.2 seconds and lift. Turn off **Start at sign-in** and exit the controller. Use the separate keyboard and mouse if necessary.

- **Signed but never probed.** Run `.\Setup.cmd Discard` under the account that signed the package.
- **Probed or installed.** Run `.\Setup.cmd Remove` from the v0.6.0 folder. Complete any requested restart **without changing boot settings** and repeat Remove as directed. After driver cleanup, run `.\Setup.cmd AppRemove` if you installed the controller. Confirm direct touch works.
- **Extracted folder missing.** Use the installed recovery command in elevated Windows PowerShell.

  ```powershell
  & "$env:ProgramFiles\TouchPTPPortable06Lab\TouchPTP.cmd" Remove
  ```

Removal uses the saved installation details even if the touchscreen is missing. Do not remove the Windows HID, pen, keyboard or VHF drivers.

### Turn off test signing

Only after driver removal and all requested restarts, if you enabled test mode for TouchPTP and no other driver requires it, open Windows PowerShell as administrator and run

```powershell
bcdedit.exe /set TESTSIGNING OFF
```

Restart Windows. Verify that `.\Setup.cmd Status` reports **Test signing  False**. If you disabled Secure Boot for this test, restore it in UEFI after taking the same BitLocker precautions. Confirm that Windows starts normally and BitLocker protection has resumed.

## Build from source

Use a fresh Git clone, Python 3.8 or later and Visual Studio 2022 with the x64 C++ desktop tools. Git applies the line endings defined in `.gitattributes`. If you downloaded a source archive, run `python -B tools\profiles.py` first to restore the generated INF's Windows line endings. For an x64 diagnostics-only build, install the Windows SDK and run `tools\build.cmd diagnostics` in a Visual Studio x64 developer prompt. A full build also needs the matching 26100 Windows SDK and WDK with Visual Studio integration.

```bat
python -B tools\profiles.py --check
python -B tools\test_all.py --cxx cl
tools\build.cmd all
python -B tools\package.py
```

Run each step separately and stop on error. The package generator creates `out\TouchPTP-Portable-0.6.0-x64.zip`. It refuses to overwrite an existing ZIP. Always rebuild after a profile or source change. Use `python -B tools\profiles.py` to regenerate the C++ binding table and developer INF after reviewing a profile change. Never stage the broad developer INF directly. The packager produces one exact INF per target.

After extracting the generated ZIP, check package selection in PowerShell with `.\tools\test_setup.ps1 -Package "path to extracted folder containing Setup.cmd"`. This uses synthetic device records and mocked system operations. It verifies the bundle pins and exercises selection, failure handling and recovery. Run only on a trusted build.

The portable C++ and Python suites also run on Linux with `python3 -B tools/test_all.py --cxx g++ --sanitize`. See the [architecture and device guide](docs/architecture.md) for descriptor checks, coordinate transforms and how to add a profile.

## Release status and license

The x64 package was cross-compiled. The unified installer passed on the two machines listed above. Host tests use synthetic input and substitutes for Windows APIs. They cannot establish compatibility with another panel or Windows configuration.

TouchPTP is distributed under the [MIT License](LICENSE). Microsoft development tools and Windows components remain under their respective licenses and are not bundled in the source.
