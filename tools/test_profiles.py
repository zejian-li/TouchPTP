#!/usr/bin/env python3
"""Exercise the generator with isolated fixtures, never the active driver files."""

import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
if __package__:
    from . import profiles
else:
    import profiles


Z13 = dict(hardwareId=r"HID\VEN_ELAN&DEV_9008&Col01", vid="04F3", pid="0000",
           width10=2880, height10=1800, transform=0, layoutTag="0000000000000000",
           reviewed=True)
# Invented collection IDs, attributes and layout tags for validation tests only.
I2C = dict(hardwareId=r"HID\VEN_WCOM&DEV_A123&Col02", vid="056A", pid="B123",
           width10=2700, height10=1650, transform=7, layoutTag="0123456789ABCDEF",
           reviewed=True)
USB = dict(I2C, hardwareId=r"HID\VID_1234&PID_B123&REV_0001&MI_02&Col0A", vid="1234")


class ProfilesTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.source = self.root / "profiles.json"
        driver = self.root / "driver"
        driver.mkdir()
        self.cpp = driver / "Bindings.h"
        self.inf = driver / "TouchPTPPortable.inf"

    def write(self, records):
        self.source.write_text(json.dumps({"profiles": records}), encoding="utf-8")

    def reject(self, *records):
        self.write(records)
        with self.assertRaises(ValueError):
            profiles.generate(self.root)

    def test_exact_z13_and_inf(self):
        self.write([Z13])
        self.assertEqual(profiles.generate(self.root), 1)
        self.assertIn(r'{ L"HID\\VEN_ELAN&DEV_9008&Col01", 0x04f3, 0, 2880, 1800, 0, 0ULL, true }',
                      self.cpp.read_text(encoding="ascii"))
        data = self.inf.read_bytes()
        self.assertNotIn(b"\n", data.replace(b"\r\n", b""))
        self.assertNotIn(b"TouchPTPElan", data)
        lines = data.decode("ascii").splitlines()
        self.assertEqual([x for x in lines if x.startswith("%Description% =")],
                         ["%Description% = TouchPTPPortable," + Z13["hardwareId"]])
        for line in ("ExtensionId = {4188f598-030f-4e16-bcd2-536abc414a48}",
                     "DriverVer   = 12/26/2026,0.6.0.0", "CatalogFile = TouchPTPPortable.cat",
                     "[TouchPTP.NTamd64.10.0...19041]", "KmdfLibraryVersion = 1.31",
                     "AddFilter = TouchPTPPortable,,Upper", "AddFilter = vhf,,Lower"):
            self.assertIn(line, lines)

    def test_reproducible_paired_outputs(self):
        self.write([I2C, Z13, USB])
        self.assertEqual(profiles.generate(self.root), 3)
        before = self.cpp.read_bytes(), self.inf.read_bytes()
        self.write([USB, I2C, Z13])
        profiles.generate(self.root, check=True)
        profiles.generate(self.root)
        self.assertEqual(before, (self.cpp.read_bytes(), self.inf.read_bytes()))
        for record in (Z13, USB, I2C):
            name = record["hardwareId"]
            self.assertEqual(before[0].decode("ascii").count(name.replace("\\", "\\\\")), 1)
            self.assertEqual(before[1].decode("ascii").count("," + name + "\r\n"), 1)
        self.assertIn(b"0x056a, 0xb123, 2700, 1650, 7, 0x0123456789abcdefULL, false", before[0])

    def test_valid_id_variants_and_ranges(self):
        for transform in range(8):
            self.write([dict(I2C, hardwareId=r"HID\WCOMA123&Col02", transform=transform,
                             width10=1, height10=32767, layoutTag="FFFFFFFFFFFFFFFF"),
                        dict(USB, hardwareId=r"HID\VID_1234&PID_B123&Col01"),
                        dict(I2C, hardwareId=r"HID\VEN_ELAN&DEV_ABCD&REV_0001&Col01", vid="04F3")])
            self.assertEqual(profiles.generate(self.root), 3)

    def test_strict_json(self):
        for doc in ('{}', 'null', '[]', '{"profiles":null}', '{"profiles":[]}',
                    '{"profiles":[1]}', '{"profiles":{},"bad":true}', '{"profiles":[',
                    '{"profiles":[], "profiles":' + json.dumps([Z13]) + '}',
                    '{"profiles":[' + json.dumps(Z13)[:-1] + ', "reviewed": true}]}'):
            with self.subTest(doc=doc):
                self.source.write_text(doc, encoding="utf-8")
                with self.assertRaises(ValueError):
                    profiles.generate(self.root)
        self.assertFalse(self.cpp.exists() or self.inf.exists())

    def test_required_fields_and_ranges(self):
        for key in I2C:
            self.reject({k: v for k, v in I2C.items() if k != key})
        self.reject(dict(I2C, z13=True))
        self.reject(dict(I2C, name="keyboard"))
        for key, values in {
            "hardwareId": (None, 42, False, [], {}),
            "vid": ("0000", "056B", "56a", 0x056A, "0x056A"),
            "pid": ("0000", "ABCD ", "abcg", " B12", 1, None),
            "layoutTag": ("", "0000000000000000", "1" * 15, "1" * 17, "G" * 16, 5),
            "reviewed": (False, None, "true", 1),
            "transform": (-1, 8, 1.0, False),
            "width10": (0, 32768, 0.1, True),
            "height10": (-1, 32768, 1.0, "1800"),
        }.items():
            for value in values:
                with self.subTest(key=key, value=value):
                    self.reject(dict(I2C, **{key: value}))
        self.reject(dict(USB, vid="2234"))
        self.reject(dict(USB, pid="B124"))

    def test_z13_exception_is_fixed(self):
        for key, changed in I2C.items():
            if Z13[key] != changed:
                with self.subTest(key=key):
                    self.reject(dict(Z13, **{key: changed}))
        for name in (r"HID\ELAN9008&Col01", r"HID\VEN_ELAN&DEV_9008&Col06",
                     r"HID\VEN_ELAN&DEV_9008&REV_0001&Col01"):
            self.reject(dict(I2C, hardwareId=name, vid="04F3"))

    def test_x1_exact_dual_build(self):
        x1 = {'hardwareId': 'HID\\VEN_WCOM&DEV_511A&Col01', 'vid': '056A', 'pid': '511A', 'width10': 2744, 'height10': 1829, 'transform': 0, 'layoutTag': 'E48EB45D78B2848D', 'reviewed': True}
        self.write([x1, Z13])
        self.assertEqual(profiles.generate(self.root), 2)
        self.assertIn("0xe48eb45d78b2848dULL", self.cpp.read_text())
        self.assertIn(x1["hardwareId"], self.inf.read_text())
        for key, value in [("vid", "04F3"), ("pid", "511B"), ("width10", 1829),
                           ("height10", 2744), ("transform", 2), ("layoutTag", "E48EB45D78B2848C")]:
            self.reject(dict(x1, **{key: value}))
        for name in (r"HID\VEN_WCOM&DEV_511A&Col04", r"HID\WCOM511A&Col01",
                     r"HID\VEN_WCOM&DEV_511A&REV_0002&Col01"):
            self.reject(dict(x1, hardwareId=name))

    def test_unsafe_and_unscoped_targets(self):
        for name in (r"HID_DEVICE", r"HID_DEVICE_UP:000D_U:0004", r"HID\VID_056A",
                     r"HID\VID_056A&UP:000D_U:0004", r"HID\VEN_WCOM&DEV_A123",
                     r"HID\VEN_WCOM&DEV_A123&Col*", r"HID\*WCOMA123&Col02",
                     r"HID\VEN_WCOM&DEV_A123&Col00", r"HID\VEN_WCOM&DEV_A123&Col1",
                     r"HID\VEN_WCOM&DEV_A123&Col223", r"HID\PEN0001&Col01",
                     r"HID\KBD0001&Col01", "keyboard", "pen", r"ACPI\WCOMA123",
                     r"HID\VEN_WCОM&DEV_A123&Col02",  # Cyrillic letter O.
                     I2C["hardwareId"] + "\n", I2C["hardwareId"] + "\0",
                     I2C["hardwareId"] + '";', I2C["hardwareId"] + ",HID_DEVICE",
                     I2C["hardwareId"] + "\r\n[Version]", I2C["hardwareId"] + "%Provider%"):
            with self.subTest(name=name):
                self.reject(dict(I2C, hardwareId=name))
        self.reject(dict(USB, hardwareId=r"HID\VID_17EF&PID_60B5&MI_02&Col03",
                         vid="17EF", pid="60B5"))

    def test_overlapping_ids(self):
        for profile in (Z13, USB, I2C):
            self.reject(profile, profile)
            self.reject(profile, dict(profile, hardwareId=profile["hardwareId"].lower()))
        self.reject(I2C, dict(I2C, hardwareId=r"HID\WCOMA123&Col02"))
        self.reject(USB, dict(USB, hardwareId=r"HID\VID_1234&PID_B123&MI_02&Col0A"))

    def test_invalid_last_record_does_not_change_outputs(self):
        self.write([Z13])
        profiles.generate(self.root)
        before = self.cpp.read_bytes(), self.inf.read_bytes()
        self.reject(Z13, USB, dict(I2C, reviewed=False))
        self.assertEqual(before, (self.cpp.read_bytes(), self.inf.read_bytes()))

    def test_cli_check_does_not_repair(self):
        tools = self.root / "tools"
        tools.mkdir()
        script = tools / "profiles.py"
        shutil.copyfile(profiles.__file__, script)
        self.write([Z13])

        def run(*options):
            return subprocess.run([sys.executable, str(script), *options], cwd=self.root,
                                  stdout=subprocess.PIPE, stderr=subprocess.PIPE).returncode

        self.assertEqual(run("--check"), 1)
        self.assertFalse(self.cpp.exists() or self.inf.exists())
        self.assertEqual(run(), 0)
        self.assertEqual(run("--check"), 0)
        for file in (self.cpp, self.inf):
            file.write_bytes(b"stale")
            self.assertEqual(run("--check"), 1)
            self.assertEqual(file.read_bytes(), b"stale")
            self.assertEqual(run(), 0)
            self.assertEqual(run("--check"), 0)


if __name__ == "__main__":
    unittest.main()
