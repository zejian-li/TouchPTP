import unittest
import sys
sys.dont_write_bytecode = True
if __package__:
    from . import candidate, profiles, package
else:
    import candidate, profiles, package

# Fictitious fixtures only. These are deliberately absent from the driver table.
META=r"""TouchPTP  |  Portable HID preflight 0.6.0  |  Read-only
Touchscreen (0D/04)
  Hardware IDs = HID\VEN_WCOM&DEV_A123&Col02, HID\WCOMA123&Col02, HID_DEVICE
  VID 056A, PID B123, revision 0001.
  Actual HID usage 000D/0004. Input 50, feature 9, output 0 bytes, links 6.
  Shared parser ACCEPTED. ID 01
  Layout tag v1 = 0123456789ABCDEF
  Native dimensions (tenths of mm) = 2700 x 1650
  Routing assessment = candidate for profile review.
  A new reviewed profile is required before driver testing.
Memory check passed. Synthetic contacts 5, packets per frame 1. Down, lift and neutral verified.
Pen (0D/02) - identity only
  Hardware IDs = HID\WCOMA123&Col01
Summary  |  1 touchscreen interface(s), 1 described, 1 pen or pad interface(s), 0 enumeration issue(s).
"""
LIVE="""TouchPTP Portable 0.6.0 | Foreground dry run | complete, 15000 ms
Touchscreen interfaces 1, enumeration errors 0. Target unique.
VID 056A, PID B123. Layout tag v1 = 0123456789ABCDEF. Routing assessment = candidate for profile review.
Five-finger HID and lift check passed for profile review.
"""

class Candidate(unittest.TestCase):
    def test_isolated(self):
        obj=candidate.candidate(META,LIVE)
        self.assertEqual(obj['hardwareId'],r'HID\VEN_WCOM&DEV_A123&Col02')
        self.assertEqual(obj['width10'],2700)
        self.assertFalse(obj['reviewed'])
        with self.assertRaises(ValueError):
            profiles.validated(obj)
    def test_matched_versions_only(self):
        for v in ('0.5.0','0.5.2'):
            old=LIVE.replace('0.6.0',v)
            self.assertFalse(candidate.candidate(META.replace('0.6.0',v),old)['reviewed'])
            with self.assertRaises(ValueError):
                candidate.candidate(META,old)
    def test_refuse(self):
        for a,b in [('2700','0'),('ACCEPTED','REJECTED'),('contacts 5','contacts 2'),
                    ('1 touchscreen','2 touchscreen'),('Col02','Col00'),('000D/0004','000D/0002'),
                    ('HID_DEVICE',r'HID\WCOMA123&Col03')]:
            with self.assertRaises(ValueError):
                candidate.candidate(META.replace(a,b),LIVE)
        for a,b in [('unique','unknown'),('B123','B124'),('0123456','0123457'),
                    ('passed for','inconclusive'),('complete','interrupted')]:
            with self.assertRaises(ValueError):
                candidate.candidate(META,LIVE.replace(a,b))
    def test_packaging_scope(self):
        rows=[('abc',),('def',)]
        self.assertEqual(package.select(rows,'ABC'),rows[0])
        for arg in (None,'abc123','HID_DEVICE'):
            with self.assertRaises(ValueError): package.select(rows,arg)
        with self.assertRaises(ValueError): package.check_pe(b'not a driver',1)

if __name__ == '__main__':
    unittest.main()
