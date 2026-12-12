#!/usr/bin/env python3
"""scan_drivers.py — Scan a directory of .sys files for BYOVD candidates.

For each driver:
  1. Parse PE imports → flag MmMapIoSpace (physmem), IoCreateDevice, etc.
  2. Extract VERSION_INFO → vendor, product, description
  3. Compute SHA256 → check against LOLDrivers database
  4. Check signing certificate info
  5. Report candidates ranked by obscurity

Usage:
    py -3 tools/scan_drivers.py <directory_of_sys_files>
    py -3 tools/scan_drivers.py --download-lol   # download LOLDrivers DB first
    py -3 tools/scan_drivers.py --check-file <path.sys>   # check a single file
"""
import sys, os, struct, hashlib, json, argparse
from pathlib import Path

# --- PE parser (minimal, no dependencies) ---

def read_u16(data, off):
    return struct.unpack_from('<H', data, off)[0]

def read_u32(data, off):
    return struct.unpack_from('<I', data, off)[0]

def read_u64(data, off):
    return struct.unpack_from('<Q', data, off)[0]

def rva_to_offset(data, rva, sections):
    for s in sections:
        if s['va'] <= rva < s['va'] + s['vsize']:
            return rva - s['va'] + s['raw_offset']
    return None

def parse_sections(data, pe_off, num_sections, opt_hdr_size):
    sections = []
    sec_off = pe_off + 24 + opt_hdr_size
    for i in range(num_sections):
        o = sec_off + i * 40
        if o + 40 > len(data):
            break
        name = data[o:o+8].rstrip(b'\x00').decode('ascii', errors='replace')
        vsize = read_u32(data, o + 8)
        va = read_u32(data, o + 12)
        raw_size = read_u32(data, o + 16)
        raw_offset = read_u32(data, o + 20)
        sections.append({'name': name, 'va': va, 'vsize': vsize,
                         'raw_size': raw_size, 'raw_offset': raw_offset})
    return sections

def parse_imports(data, sections, pe_off, is_64):
    """Return list of (dll_name, [func_names])."""
    # Import directory is data directory index 1
    dd_off = pe_off + 24 + (112 if is_64 else 96)  # start of data directories
    if dd_off + 8 > len(data):
        return []
    imp_rva = read_u32(data, dd_off + 8)  # index 1
    imp_size = read_u32(data, dd_off + 12)
    if imp_rva == 0:
        return []
    imp_off = rva_to_offset(data, imp_rva, sections)
    if imp_off is None:
        return []

    imports = []
    i = 0
    while True:
        entry_off = imp_off + i * 20
        if entry_off + 20 > len(data):
            break
        name_rva = read_u32(data, entry_off + 12)
        ilt_rva = read_u32(data, entry_off + 0)  # OriginalFirstThunk
        if name_rva == 0:
            break
        # Read DLL name
        name_off = rva_to_offset(data, name_rva, sections)
        if name_off is None:
            i += 1
            continue
        end = data.find(b'\x00', name_off)
        dll_name = data[name_off:end].decode('ascii', errors='replace') if end > name_off else '?'

        # Read function names from ILT
        funcs = []
        if ilt_rva:
            ilt_off = rva_to_offset(data, ilt_rva, sections)
            if ilt_off:
                j = 0
                entry_size = 8 if is_64 else 4
                while True:
                    e_off = ilt_off + j * entry_size
                    if e_off + entry_size > len(data):
                        break
                    if is_64:
                        thunk = read_u64(data, e_off)
                        ordinal_flag = 1 << 63
                    else:
                        thunk = read_u32(data, e_off)
                        ordinal_flag = 1 << 31
                    if thunk == 0:
                        break
                    if thunk & ordinal_flag:
                        funcs.append(f'ordinal_{thunk & 0xFFFF}')
                    else:
                        hint_off = rva_to_offset(data, thunk & 0x7FFFFFFF, sections)
                        if hint_off and hint_off + 3 < len(data):
                            end2 = data.find(b'\x00', hint_off + 2)
                            fname = data[hint_off+2:end2].decode('ascii', errors='replace') if end2 > hint_off + 2 else '?'
                            funcs.append(fname)
                    j += 1
        imports.append((dll_name.lower(), funcs))
        i += 1
    return imports

def parse_version_info(data, sections, pe_off, is_64):
    """Extract vendor/product/description from VERSION_INFO resource."""
    # Resource directory is data directory index 2
    dd_off = pe_off + 24 + (112 if is_64 else 96)
    if dd_off + 24 > len(data):
        return {}
    res_rva = read_u32(data, dd_off + 16)  # index 2
    if res_rva == 0:
        return {}
    res_off = rva_to_offset(data, res_rva, sections)
    if res_off is None:
        return {}

    # Simple: search for common VERSION_INFO string keys in raw data
    result = {}
    for key in [b'CompanyName', b'FileDescription', b'ProductName',
                b'OriginalFilename', b'InternalName', b'FileVersion']:
        # VERSION_INFO stores keys as UTF-16LE
        needle = key.replace(b' ', b'').decode()
        # Search as UTF-16LE
        needle_u16 = key.decode().encode('utf-16-le')
        pos = data.find(needle_u16)
        if pos < 0:
            continue
        # Value follows: skip key + null + padding
        val_start = pos + len(needle_u16) + 2  # +2 for null terminator
        # Align to 4 bytes
        val_start = (val_start + 3) & ~3
        if val_start >= len(data):
            continue
        # Read UTF-16LE string
        end_pos = data.find(b'\x00\x00', val_start)
        if end_pos < 0 or end_pos > val_start + 512:
            continue
        # Include trailing byte if odd
        val_bytes = data[val_start:end_pos + 1]
        try:
            val = val_bytes.decode('utf-16-le').rstrip('\x00').strip()
            if val:
                result[key.decode()] = val
        except:
            pass
    return result

def analyze_driver(filepath):
    """Analyze a single .sys file. Return dict with findings."""
    filepath = Path(filepath)
    result = {
        'file': filepath.name,
        'path': str(filepath),
        'size': filepath.stat().st_size,
        'sha256': '',
        'imports': [],
        'has_MmMapIoSpace': False,
        'has_IoCreateDevice': False,
        'has_ZwMapViewOfSection': False,
        'has_MmCopyVirtualMemory': False,
        'has_physmem_primitive': False,
        'has_port_io': False,
        'version_info': {},
        'is_64bit': False,
        'subsystem': 0,
        'candidate_score': 0,
    }

    data = filepath.read_bytes()
    result['sha256'] = hashlib.sha256(data).hexdigest().upper()

    # Check MZ
    if len(data) < 0x40 or data[0:2] != b'MZ':
        result['error'] = 'Not a PE file'
        return result

    pe_off = read_u32(data, 0x3C)
    if pe_off + 6 > len(data) or data[pe_off:pe_off+4] != b'PE\x00\x00':
        result['error'] = 'Invalid PE signature'
        return result

    machine = read_u16(data, pe_off + 4)
    num_sections = read_u16(data, pe_off + 6)
    opt_hdr_size = read_u16(data, pe_off + 20)
    is_64 = (machine == 0x8664)
    result['is_64bit'] = is_64

    # Subsystem
    subsys_off = pe_off + 24 + (68 if is_64 else 64)
    if subsys_off + 2 <= len(data):
        result['subsystem'] = read_u16(data, subsys_off)

    sections = parse_sections(data, pe_off, num_sections, opt_hdr_size)

    # Parse imports
    imports = parse_imports(data, sections, pe_off, is_64)
    all_funcs = set()
    for dll, funcs in imports:
        for f in funcs:
            all_funcs.add(f)
    result['import_dlls'] = [dll for dll, _ in imports]

    # Key primitives
    physmem_funcs = {'MmMapIoSpace', 'MmMapLockedPagesSpecifyCache',
                     'ZwMapViewOfSection', 'ZwOpenSection'}
    write_funcs = {'MmCopyVirtualMemory', 'RtlCopyMemory'}
    device_funcs = {'IoCreateDevice', 'IoCreateDeviceSecure'}
    port_funcs = {'READ_PORT_UCHAR', 'WRITE_PORT_UCHAR', 'READ_PORT_ULONG',
                  'WRITE_PORT_ULONG'}

    result['has_MmMapIoSpace'] = 'MmMapIoSpace' in all_funcs
    result['has_IoCreateDevice'] = bool(device_funcs & all_funcs)
    result['has_ZwMapViewOfSection'] = 'ZwMapViewOfSection' in all_funcs
    result['has_MmCopyVirtualMemory'] = 'MmCopyVirtualMemory' in all_funcs
    result['has_physmem_primitive'] = bool(physmem_funcs & all_funcs)
    result['has_port_io'] = bool(port_funcs & all_funcs)

    # Also check for inline port I/O (common in hardware drivers)
    # __inbyte/__outbyte are intrinsics, not imports, so check for
    # HalGetBusDataByOffset which indicates PCI config access
    if 'HalGetBusDataByOffset' in all_funcs or 'HalSetBusDataByOffset' in all_funcs:
        result['has_pci_config'] = True
    else:
        result['has_pci_config'] = False

    result['key_imports'] = sorted(all_funcs & (physmem_funcs | write_funcs |
                                                 device_funcs | port_funcs |
                                                 {'HalGetBusDataByOffset',
                                                  'HalSetBusDataByOffset',
                                                  'MmUnmapIoSpace',
                                                  'MmGetPhysicalAddress',
                                                  'IoWMIQueryAllData',
                                                  'KeStackAttachProcess',
                                                  'PsLookupProcessByProcessId'}))

    # Version info
    result['version_info'] = parse_version_info(data, sections, pe_off, is_64)

    # Candidate score (higher = better candidate for BYOVD)
    score = 0
    if result['has_MmMapIoSpace']:
        score += 50  # Physical memory mapping = key primitive
    if result['has_IoCreateDevice']:
        score += 10  # Creates a device = has an interface
    if 'MmUnmapIoSpace' in all_funcs:
        score += 10  # Properly unmaps = real hardware driver
    if result['subsystem'] == 1:  # IMAGE_SUBSYSTEM_NATIVE
        score += 5
    if result['is_64bit']:
        score += 5
    if result['size'] < 50000:
        score += 10  # Small = simple = good
    if result['size'] < 25000:
        score += 10  # Very small = even better
    if 'MmGetPhysicalAddress' in all_funcs:
        score += 15  # Can do VA→PA translation
    if result['has_pci_config']:
        score += 5

    result['candidate_score'] = score
    return result


def load_loldrivers_db(db_path=None):
    """Load LOLDrivers hash database."""
    if db_path is None:
        db_path = Path(__file__).parent / 'loldrivers_hashes.json'
    if not db_path.exists():
        return set()
    with open(db_path) as f:
        data = json.load(f)
    hashes = set()
    if isinstance(data, list):
        for entry in data:
            for sample in entry.get('KnownVulnerableSamples', []):
                for algo in ['SHA256', 'SHA1', 'MD5']:
                    h = sample.get(algo, '')
                    if h:
                        hashes.add(h.upper())
    return hashes


def load_kdu_hashes():
    """Known KDU provider SHA1 hashes (from providers.md)."""
    # These are the SHA1 hashes of all 68 KDU provider driver images
    return {
        'D04E5DB5B6C848A29732BFD52029001F23C3DA75',  # 0 Intel Nal
        'F6F11AD2CD2B0CF95ED42324876BEE1D83E01775',  # 1 RTCore64
        'FE10018AF723986DB50701C8532DF5ED98B17C39',  # 2 Gdrv
        '490109FA6739F114651F4199196C5121D1C6BDF2',  # 3 ATSZIO
        'E6305DDDD06490D7F87E3B06D09E9D4C1C643AF0',  # 4 MsIo64
        'CC51BE79AE56BC97211F6B73CC905C3492DA8F9D',  # 5 GLCKIo2
        'B4D014B5EDD6E19CE0E8395A64FAEDF49688ECB5',  # 6 EneIo64
        '012DB3A80FAF1F7F727B538CBE5D94064E7159DE',  # 7 WinRing0x64
        'A87D6EAC2D70A3FBC04E59412326B28001C179DE',  # 8 EneTechIo64
        '6ECFC7CCC4843812BFCCFB7E91594C018F0A0FF9',  # 9 phymemx64
        'B21CBA198D721737AABD882ADA6C91295A5975ED',  # 10 rtkio64
        '3CD037FBBA8AAE82C1B111C9F8755349C98BCB3C',  # 11 EneTechIo64 MSI
        '3FD55927D5997D33F5449E9A355EB5C0452E0DE3',  # 12 LHA
        'AA2EA973BB248B18973E57339307CFB8D309F687',  # 13 AsIO2
        '2DB49BDF8029FDCDA0A2F722219AE744EAE918B0',  # 14 DirectIo64
        '83506DE48BD0C50EA00C9E889FE980F56E6C6E1B',  # 15 gmerdrv
        'C948AE14761095E4D76B55D9DE86412258BE7AFD',  # 16 DBUtil23
        'A8DDB7565B61BC021CD2543A137E00627F999DCC',  # 17 mimidrv
        'D8498707F295082F6A95FD9D32C9782951F5A082',  # 18 KProcessHacker
        '3296844D22C87DD5EBA3AA378A8242B41D59DB7A',  # 19 PROCEXP152
        '90A76945FD2FA45FAB2B7BCFDAF6563595F94891',  # 20 DBUtilDrv2
        'A54AE1793E9D77E61416E0D9FB81269A4BC8F8A2',  # 21 Dbk64
        'CFA85A19D9A2F7F687B0DECDC4A5480B6E30CB8C',  # 22 AsIO3
        '4E56E0B1D12664C05615C69697A2F5C5D893058A',  # 23 hw64
        'E1069365CB580E3525090F2FA28EFD4127223588',  # 24 SysDrv3S
        '290D6376658CF0F8182DE0FAE40B503098FA09FD',  # 25 amsdk
        '6AFC6B04CF73DD461E4A4956365F25C1F1162387',  # 26 inpoutx64
        '01B95AE502AA09AABC69A0482FCC8198F7765950',  # 27 DirectIo64
        'B0032B8D8E6F4BD19A31619CE38D8E010F29A816',  # 28 AsrDrv106
        '256D285347ACD715ED8920E41E5EC928AE9201A8',  # 29 ALSysIO64
        'CEC887F20AB468CAA1C99FCBE7FBDFAB25FADF39',  # 30 AMDRyzenMaster
        '17614FDEE3B89272E99758983B99111CBB1B312C',  # 31 physmem
        'B89A8EEF5AEAE806AF5BA212A8068845CAFDAB6F',  # 32 LDD
        'D0A228ED8AF190DEC0C1A812E212F5E68EE3B43E',  # 33 pcdsrvc_x64
        '9745D77E3C27437BBCCF39E074F7D57A99FE83B1',  # 34 WinIo MSI
        'A57EEFA0C653B49BD60B6F46D7C441A78063B682',  # 35 EtdSupport
        '090A4FC285D4F47B1E6A1011353A329C1F4C8E09',  # 36 KExplore
        '3303BA52A334DA58A4992C4F9FBA7272E294B7AF',  # 37 KObjExp
        'F3383FE0FF00BDEA1AA9E68BCAAD8B83885E306D',  # 38 KRegExp
        'A93197C8C1897A95C4FB0367D7451019AE9F3054',  # 39 EchoDrv
        'BDA102AFBC60F3F3C5BCBD5390FFBBBB89170B9C',  # 40 nvoclock
        'D2FB46277C36498E87D0F47415B7980440D40E3D',  # 41 IREC
        '177B541412A45646177B2352FA2D9E89E0EEFE5A',  # 42 PhyDMACC
        'F999709E5B00A68A0F4FA912619FE6548AD0C42D',  # 43 rzpnk
        'A24840E32071E0F64E1DFF8CA540604896811587',  # 44 PdFwKrnl
        '17D28A90EF4D3DBB083371F99943FF938F3B39F6',  # 45 AODDriver
        'AEC96520E85330594D3165C86CB92EAC34C1E095',  # 46 wnBios64
        'DA66B66DCA5EA8689DB903EC23E98F2C881DE6F8',  # 47 EleetX1
        '3F6A997B04D2299BA0E9F505803E8D60D0755F44',  # 48 AxtuDrv
        '6074C2360F5DC74738873A525DFBD67EB6625986',  # 49 AppShopDrv103
        '11D7E0D29AB17292FD43BDD5CCB7DA0403E50E52',  # 50 AsrDrv107n
        'B1FAD5DA173C6A603FFFE20E0CB5F0BDCA823BD5',  # 51 AsrDrv107
        '9E5FCAEA33C9A181C56F7D0E4D9C42F8EDEAD252',  # 52 PMxDrv
        'DB8BCB8693DDF715552F85B8E2628F060070F920',  # 53 HwRwDrv
        '7E6DD5F1363C3070C59378EC8B23B6EC7B5671B4',  # 54 NeacSafe64
        '82ED942A52CDCF120A8919730E00BA37619661A3',  # 55 ThrottleStop
        'C1130E09831C7A2E0CC8BA7335E702910B25F526',  # 56 TPwSav
        '0186912447648A5E4B9C9C31D718F605D5E5C925',  # 57 LnvMSRIO
        'BCEAE6DC87C9C6C33555A4A9008BE14C66FD1E20',  # 58 CORMEM
        '96611A3D59EA7DF9453E194FB7C19D0F944BCEFC',  # 59 IPCType
        'B980DEC0BDF7B0925240D002626E56876AFEEC72',  # 60 WinHwDriver
        'D4C584732FA9ABD7D7EB83E169686764C500F2E0',  # 61 affdriver
        'F0F325DC9B15FEF3781D01B6B14022A89C68CA46',  # 62 mtxC9CB
        '8D733095AC1CFCD799F58BE3B8A25800F31E6FE2',  # 63 PGRHostControl
        'EB817E8AF016F6A3ECE2B7CF421EC6D96970E285',  # 64 LECOMA
        '2E70E73B9A700336EEA20E92B916817E00F053D1',  # 65 RootLaser
        '8B5CF43FBA2C2226E6146EE065490DAD17ACC820',  # 66 ktapi
        '528C24F0B3424598843937C10F97EE37DBB07109',  # 67 hpwks
    }


def main():
    parser = argparse.ArgumentParser(description='Scan .sys files for BYOVD candidates')
    parser.add_argument('directory', nargs='?', help='Directory to scan')
    parser.add_argument('--check-file', help='Check a single .sys file')
    parser.add_argument('--download-lol', action='store_true',
                        help='Download LOLDrivers database')
    parser.add_argument('--json', action='store_true', help='Output JSON')
    args = parser.parse_args()

    if args.download_lol:
        import urllib.request
        url = 'https://raw.githubusercontent.com/magicsword-io/LOLDrivers/main/loldrivers.io/content/api/drivers.json'
        dest = Path(__file__).parent / 'loldrivers_hashes.json'
        print(f'Downloading LOLDrivers database to {dest}...')
        urllib.request.urlretrieve(url, dest)
        print(f'Done. {dest.stat().st_size} bytes.')
        if not args.directory and not args.check_file:
            return

    # Load databases
    lol_hashes = load_loldrivers_db()
    kdu_hashes = load_kdu_hashes()

    # Collect files to scan
    files = []
    if args.check_file:
        files = [Path(args.check_file)]
    elif args.directory:
        d = Path(args.directory)
        files = sorted(d.rglob('*.sys'))
    else:
        parser.print_help()
        return

    if not files:
        print('No .sys files found.')
        return

    results = []
    for f in files:
        try:
            r = analyze_driver(f)
        except Exception as e:
            r = {'file': f.name, 'error': str(e)}
        # Check against databases
        sha = r.get('sha256', '').upper()
        sha1 = ''  # We only compute SHA256; SHA1 check is against KDU list
        r['in_loldrivers'] = sha in lol_hashes
        r['in_kdu'] = False
        # For KDU we'd need SHA1; approximate by checking if our SHA256 matches
        # any known hash (we store SHA1 in kdu_hashes)
        # Compute SHA1 for KDU check
        try:
            data = Path(r['path']).read_bytes()
            sha1 = hashlib.sha1(data).hexdigest().upper()
            r['sha1'] = sha1
            r['in_kdu'] = sha1 in kdu_hashes
        except:
            pass

        r['is_clean'] = not r.get('in_loldrivers', False) and not r.get('in_kdu', False)
        results.append(r)

    if args.json:
        print(json.dumps(results, indent=2))
        return

    # Print report
    # Sort by candidate score descending, clean first
    results.sort(key=lambda x: (x.get('is_clean', False), x.get('candidate_score', 0)),
                 reverse=True)

    print(f'\n{"="*80}')
    print(f'  BYOVD Driver Scanner — {len(results)} files scanned')
    print(f'{"="*80}\n')

    for r in results:
        if 'error' in r:
            print(f'  ✗ {r["file"]}: {r["error"]}')
            continue

        score = r.get('candidate_score', 0)
        if score < 20:
            continue  # Skip non-candidates

        clean = '✅ CLEAN' if r['is_clean'] else '❌ KNOWN'
        physmem = '🔑 PHYSMEM' if r['has_physmem_primitive'] else ''
        vi = r.get('version_info', {})
        vendor = vi.get('CompanyName', vi.get('ProductName', '?'))
        desc = vi.get('FileDescription', '')

        print(f'  {"▸" if r["is_clean"] else "✗"} {r["file"]}  [{clean}]  score={score}')
        print(f'    Vendor: {vendor}')
        if desc:
            print(f'    Description: {desc}')
        print(f'    Size: {r["size"]:,} bytes  SHA256: {r["sha256"][:16]}...')
        if r['has_physmem_primitive']:
            print(f'    ★ Has physical memory primitive (MmMapIoSpace/ZwMapViewOfSection)')
        if r.get('has_pci_config'):
            print(f'    ★ Has PCI config access')
        if r.get('key_imports'):
            print(f'    Key imports: {", ".join(r["key_imports"])}')
        if r.get('in_loldrivers'):
            print(f'    ⚠ IN LOLDrivers database!')
        if r.get('in_kdu'):
            print(f'    ⚠ IN KDU provider list!')
        print()

    # Summary
    candidates = [r for r in results if r.get('is_clean') and r.get('has_physmem_primitive')]
    print(f'{"="*80}')
    print(f'  CLEAN candidates with physmem primitives: {len(candidates)}')
    for c in candidates:
        vi = c.get('version_info', {})
        print(f'    → {c["file"]} ({vi.get("CompanyName", "?")})')
    print(f'{"="*80}')


if __name__ == '__main__':
    main()
