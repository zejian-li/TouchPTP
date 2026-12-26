"""Cross-check two 0.6.0 reports and print one unreviewed, non-installable JSON draft."""
import argparse
import json
from pathlib import Path
import re
import sys
sys.dont_write_bytecode = True
if __package__:
    from . import profiles
else:
    import profiles


def one(text, pattern, what):
    matches = re.findall(pattern, text, re.MULTILINE)
    if len(matches) != 1:
        raise ValueError(f"expected exactly one {what}")
    return matches[0]


def fields(text):
    vid,pid = one(text, r'^[ ]*VID ([0-9A-F]{4}), PID ([0-9A-F]{4})\b', "VID and PID")
    tag = one(text, r'Layout tag v1 = ([0-9A-F]{16})\b', "layout tag")
    one(text, r'Routing assessment = candidate for profile review\.', "routing candidate")
    return vid,pid,tag


def candidate(meta, live):
    meta = meta.replace('\r','')
    live = live.replace('\r','')
    version = one(meta, r'^TouchPTP  \|  Portable HID preflight (0\.5\.[02]|0\.6\.0)  \|  Read-only$', 'supported preflight')
    one(meta, r'^Summary  \|  1 touchscreen interface\(s\), 1 described, \d+ pen or pad interface\(s\), 0 enumeration issue\(s\)\.$', 'unambiguous summary')
    one(meta, r'^Touchscreen \(0D/04\)$', 'screen')
    screen = re.split(r'^((?:Pen|Touchpad) \(0D/0|Summary  \|)',meta.split('Touchscreen (0D/04)\n',1)[1],maxsplit=1,flags=re.M)[0]
    for part in ('Actual HID usage 000D/0004.', 'Shared parser ACCEPTED.',
                 'Memory check passed. Synthetic contacts 5,',
                 'A new reviewed profile is required before driver testing.'):
        if part not in screen:
            raise ValueError("missing a passing check or profile already known, review preflight")
    if not live.startswith(f'TouchPTP Portable {version} | Foreground dry run | complete,'):
        raise ValueError('need a complete, matching live report')
    for part in ('Touchscreen interfaces 1, enumeration errors 0. Target unique.',
                 'Five-finger HID and lift check passed for profile review.'):
        if part not in live:
            raise ValueError('live check inconclusive, inspect the counts')
    vid,pid,tag=fields(screen)
    if (vid,pid,tag) != fields(live):
        raise ValueError('device attributes or layout differ between reports')
    dims = one(screen, r'Native dimensions \(tenths of mm\) = (\d+) x (\d+)\b', "physical size")
    ids = one(screen, r'^[ ]*Hardware IDs = (.+)$', 'hardware ID list').split(', ')
    # Windows lists more specific hardware IDs first. Skip compatible IDs.
    groups = {}
    for value in ids:
        try:
            key=profiles.collection_key(value,int(vid,16),int(pid,16))
        except ValueError:
            continue
        groups.setdefault(key,value)
    if len(groups) != 1:
        raise ValueError('no unique exact collection ID, inspect the device manually')
    hardware=next(iter(groups.values()))
    if hardware.casefold()==profiles.Z13.casefold():
        raise ValueError('the fixed ELAN9008 profile must not be redefined')
    draft=dict(hardwareId=hardware,vid=vid,pid=pid,width10=int(dims[0]),height10=int(dims[1]),
               transform=0,layoutTag=tag,reviewed=False)
    profiles.validated(dict(draft,reviewed=True))  # Schema check only. Never return an approved entry.
    return draft


def read(path):
    if path.stat().st_size>1048576:
        raise ValueError('expected a plain text report under 1 MiB')
    data=path.read_bytes()
    return data.decode('utf-16' if data.startswith((b'\xff\xfe',b'\xfe\xff')) else 'utf-8-sig')


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("preflight",type=Path)
    parser.add_argument("dryrun",type=Path)
    args=parser.parse_args()
    try:
        draft=candidate(read(args.preflight),read(args.dryrun))
    except (ValueError,OSError) as exc:
        sys.exit(f"Review needed. {exc}")
    print(json.dumps(draft,indent=2))
    print("Draft only. Review device isolation, active dimensions, mounting and timing before adding a profile.",file=sys.stderr)


if __name__ == '__main__':
    main()
