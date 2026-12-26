"""Bundle exact, reviewed collections for local signing. Never signs, stages or installs."""
import argparse
import hashlib
from pathlib import Path
import re
import struct
import sys
import zipfile

sys.dont_write_bytecode = True
if __package__:
    from . import profiles
else:
    import profiles

ROOT = Path(__file__).resolve().parents[1]
NAME = "TouchPTP-Portable-0.6.0-x64"


def digest(data):
    return hashlib.sha256(data).hexdigest().upper()


def select(records, name):
    choices = [item for item in records if not name or item[0].casefold() == name.casefold()]
    if len(choices) != 1:
        raise ValueError("specify one reviewed --hardware-id from profiles.json")
    return choices[0]


def check_pe(b, subsystem):
    if len(b) < 256 or b[:2] != b'MZ':
        raise ValueError("expected Windows executable")
    pe = struct.unpack_from('<I', b, 60)[0]
    if pe + 192 > len(b) or b[pe:pe+6] != b'PE\x00\x00\x64\x86':
        raise ValueError("expected amd64 image")
    if struct.unpack_from('<H', b, pe+24)[0] != 0x20b or struct.unpack_from('<H', b, pe+92)[0] != subsystem:
        raise ValueError("wrong subsystem or PE format")
    if subsystem == 1:
        if any(b[pe+168:pe+176]) or struct.unpack_from('<H', b, pe+94)[0] & 0x8000:
            raise ValueError("expected unsigned native driver")
        if "touchptpportableloadtest".encode('utf-16le') not in b:
            raise ValueError("wrong driver service")


def manifest(data):
    return ''.join(f"{digest(blob).lower()}  {path}\r\n" for path, blob in sorted(data.items())).encode('ascii')


def assemble(root, name):
    profiles.generate(root, check=True)
    rule = select(profiles.read_profiles(root / 'profiles.json'), name)
    hardware, _, _, width, height, _, _, _ = rule
    out = root / "out"
    data = {}
    def template(filename):
        s = (root / 'packaging' / filename).read_text(encoding="ascii")
        s = s.replace('@HW@', hardware).replace('@SIDE@', str(max(width, height)))
        return s.replace('\n', '\r\n').encode('ascii')

    for exe in ('TouchPTPPortable.exe', 'DirectCheck.exe', 'GeometryCheck.exe'):
        buf = (out / exe).read_bytes()
        check_pe(buf, 3 if exe == 'GeometryCheck.exe' else 2)
        data[('Driver/' if exe == 'DirectCheck.exe' else '') + exe] = buf
    image = (root / 'driver/out/x64/Release/TouchPTPPortable.sys').read_bytes()
    check_pe(image, 1)
    token = hardware.encode('utf-16le')
    if not all(token in b for b in (image, data['Driver/DirectCheck.exe'])):
        raise ValueError("selected hardware ID absent from compiled binaries, rebuild all")
    data['Driver/LabInput/TouchPTPPortable.sys'] = image
    # Deliberately limit the deployable INF to one reviewed collection.
    # A release for a second model can carry exactly the same driver binary.
    data['Driver/LabInput/TouchPTPPortable.inf'] = profiles.inf([rule])
    data['Driver/TouchPTPPortable.exe'] = data['TouchPTPPortable.exe']
    data['App.cmd'] = template('App.cmd')
    data['AppSetup.ps1'] = template('AppSetup.ps1.in').replace(
        b'@APP@', digest(data['TouchPTPPortable.exe']).encode('ascii'))
    data['Driver/driver/BuildPackage.ps1'] = template('BuildPackage.ps1.in')
    for file in ('LoadCheck.ps1','KitCache.ps1','Prepare-Tools.ps1','TouchPTP.cmd'):
        data['Driver/' + file] = template(file)
    ps = template('TestDriver.ps1.in').decode('ascii')
    pinned = set()
    def pin(match):
        path = 'Driver/' + match[1].replace('\\', '/')
        pinned.add(path)
        return match[0].replace('@SHA@',digest(data[path]))
    ps = re.sub(r"^    '([^']+)'='@SHA@'", pin, ps, flags=re.MULTILINE)
    if pinned != {s for s in data if s.startswith('Driver/')}:
        raise ValueError("installer manifest is incomplete")
    data['Driver/TestDriver.ps1'] = ps.encode('ascii')
    for path,b in data.items():
        if path.endswith(('.txt','.ps1','.cmd')) and re.search(rb'@[A-Z]+@',b):
            raise ValueError(f"unresolved placeholder in {path}")
    return data


def target_name(rule):
    if rule[0] == profiles.Z13:
        return 'Z13', 'ASUS ROG Flow Z13 / ELAN9008'
    if rule[0] == profiles.X1:
        return 'X1', 'ThinkPad X1 Tablet Gen 3 / WCOM511A'
    # Stable folder for any additional reviewed collection. Paths and
    # PowerShell literals never come from the connected machine.
    return 'HID-' + digest(rule[0].encode('ascii'))[:16], 'Reviewed HID touchscreen'


def windows_text(s):
    return s.replace('\r\n','\n').replace('\n','\r\n').encode('ascii')


def make_setup(root, data, table):
    pkg = root / 'packaging'
    backend = (pkg/'TestDriver.ps1.in').read_text(encoding='ascii')
    a = backend.index('function Get-CurrentTouchNodes {')
    b = backend.index('function Get-TouchNode {', a)
    reader = backend[a:b].strip()
    if 'Native301' not in reader or 'Get-CurrentTouchNodes' not in reader:
        raise ValueError('SetupAPI reader unavailable')
    entries = []
    for key,label,hw,w,h,pin in table:
        if not re.fullmatch(r'[A-Za-z0-9-]+',key) or "'" in hw+label:
            raise ValueError("unsafe target literal")
        entries.append("    [pscustomobject]@{Key='%s';Label='%s';Hardware='%s';"
                       "Size='%.1f x %.1f mm';Side=%d;InfHash='%s'}" %
                       (key,label,hw,w/10,h/10,max(w,h),pin))
    hashes = []
    for name, blob in sorted(data.items()):
        if not re.fullmatch(r'[a-zA-Z0-9_./-]+',name):
            raise ValueError("unsafe file name")
        hashes.append("    '%s'='%s'" % (name,digest(blob)))
    setup=(pkg/'Setup.ps1.in').read_text(encoding='ascii')
    for tag,value in [('PROFILES','\n'.join(entries)),('FILES','\n'.join(hashes)),('READER',reader)]:
        token='@'+tag+'@'
        if setup.count(token)!=1:
            raise ValueError('invalid setup template')
        setup=setup.replace(token,value)
    return windows_text(setup)


def unified(root):
    profiles.generate(root, check=True)
    records = profiles.read_profiles(root/'profiles.json')
    data, table = {}, []
    image = None
    used = set()
    for rec in records:
        hw,_,_,w,h,_,_,_=rec
        key,label = target_name(rec)
        if key.casefold() in used:
            raise ValueError('duplicate profile folder')
        used.add(key.casefold())
        target = assemble(root,hw)
        inf = target['Driver/LabInput/TouchPTPPortable.inf']
        if inf.count(b'%Description% =')!=1 or hw.encode('ascii') not in inf:
            raise ValueError('installer INF must select one exact collection')
        kernel = target['Driver/LabInput/TouchPTPPortable.sys']
        if image is not None and image!=kernel:
            raise ValueError('driver changed during packaging')
        image = kernel
        table.append((key,label,hw,w,h,digest(inf)))
        for name, blob in target.items():
            dest = ('Targets/'+key+'/'+name) if name.startswith('Driver/') else name
            if dest in data and data[dest]!=blob:
                raise ValueError('shared file mismatch for '+dest)
            data[dest]=blob
    for name, kind in [('Preflight.exe',3),('TouchDryRun.exe',2)]:
        blob=(root/'out'/name).read_bytes()
        check_pe(blob,kind)
        data['Diagnostics/'+name]=blob
    for name in ('TouchPTPPortable.exe','GeometryCheck.exe','Diagnostics/Preflight.exe','Diagnostics/TouchDryRun.exe'):
        if '0.6.0'.encode('ascii' if name == 'GeometryCheck.exe' else 'utf-16le') not in data[name]:
            raise ValueError('stale application, rebuild '+name)
    for name in ('Run-Preflight.cmd','START-HERE.txt'):
        data['Diagnostics/'+name]=windows_text((root/'preflight'/name).read_text(encoding='ascii'))
    data['HARDWARE-TEST.md']=(root/'HARDWARE-TEST.md').read_bytes()
    data['LICENSE']=windows_text((root/'LICENSE').read_text(encoding='ascii'))
    data['START-HERE.txt']=windows_text((root/'packaging/START-HERE.txt.in').read_text(encoding='ascii'))
    data['Setup.cmd']=windows_text((root/'packaging/Setup.cmd').read_text(encoding='ascii'))
    data['Setup.ps1']=make_setup(root,data,table)
    for name,blob in data.items():
        if name.endswith(('.ps1','.txt','.cmd')) and re.search(rb'@[A-Z]+@',blob):
            raise ValueError('unresolved placeholder in '+name)
    data['SHA256SUMS.txt']=manifest(data)
    return data


def write_package(data, dest):
    dest.parent.mkdir(parents=True, exist_ok=True)
    # Never overwrite an existing archive with another device's package.
    with zipfile.ZipFile(dest, 'x', compression=zipfile.ZIP_DEFLATED) as z:
        for path, buf in sorted(data.items()):
            item = zipfile.ZipInfo(NAME + '/' + path, (2026,12,26,0,0,0))
            item.create_system = 0
            item.external_attr = 0x20
            z.writestr(item,buf,compress_type=zipfile.ZIP_DEFLATED,compresslevel=9)
    with zipfile.ZipFile(dest) as z:
        if z.testzip() is not None or any(z.read(NAME+'/'+p) != b for p,b in data.items()):
            raise ValueError("archive verification failed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, default=ROOT/'out'/(NAME+'.zip'))
    args = parser.parse_args()
    try:
        data = unified(ROOT)
        write_package(data, args.output)
        print(args.output, digest(args.output.read_bytes()))
    except (OSError,ValueError,KeyError) as exc:
        sys.exit(f"Packaging stopped. {exc}")


if __name__ == '__main__':
    main()
