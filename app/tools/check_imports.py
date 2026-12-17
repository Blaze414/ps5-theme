#!/usr/bin/env python3
"""Check, before a console test, that every import of a built program binds on your console.

A program the console's loader can't fully bind never starts ("Can't start the game or app",
CE-100008-9). This reads the program's imports and looks each one up in the modules that will publish
it: the console's own system libraries, copied read-only from /system/common/lib (the FTP server hands
them over decrypted), and the app's own sce_module folder. For every import it checks the module and its
version, the library and the symbol, the way the loader does.

usage: check_imports.py <eboot.bin> <system modules dir> <app sce_module dir>

The system modules are Sony's: keep them outside the repository.
"""
import collections
import os
import struct
import sys

PT_LOAD, PT_DYNAMIC = 1, 2
DT_NEEDED, DT_STRTAB, DT_SYMTAB, DT_HASH = 1, 5, 6, 4
DT_MODULE_INFO, DT_NEEDED_MODULE, DT_IMPORT_LIB, DT_EXPORT_LIB = 0x61000043, 0x61000045, 0x61000049, 0x61000047
ALPHABET = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+-'


def decode_id(text):
    n = 0
    for ch in text:
        n = n * 64 + ALPHABET.index(ch)
    return n


def read_module(path):
    """A program or module, read through its program headers (it may have no section table)."""
    data = open(path, 'rb').read()
    if data[:4] != b'\x7fELF':
        raise ValueError(f'{path} is not a plain ELF')
    phoff, = struct.unpack_from('<Q', data, 0x20)
    phentsize, phnum = struct.unpack_from('<HH', data, 0x36)
    segments = [struct.unpack_from('<IIQQQQQQ', data, phoff + i * phentsize) for i in range(phnum)]

    def at(vaddr):
        for p_type, _, offset, va, _, filesz, _, _ in segments:
            if p_type == PT_LOAD and va <= vaddr < va + filesz:
                return offset + vaddr - va
        raise ValueError(f'{path}: address {vaddr:#x} is in no loaded segment')

    dyn = next(s for s in segments if s[0] == PT_DYNAMIC)
    tags = []
    for i in range(dyn[5] // 16):
        tag, val = struct.unpack_from('<qQ', data, dyn[2] + i * 16)
        if tag == 0:
            break
        tags.append((tag, val))
    first = {}
    for tag, val in tags:
        first.setdefault(tag, val)
    strtab = at(first[DT_STRTAB])

    def string(off):
        return data[strtab + off:data.index(b'\0', strtab + off)].decode('latin1')

    records = collections.defaultdict(list)
    for tag, val in tags:
        if tag in (DT_MODULE_INFO, DT_NEEDED_MODULE, DT_IMPORT_LIB, DT_EXPORT_LIB):
            records[tag].append({'name': string(val & 0xffffffff), 'version': (val >> 32) & 0xffff, 'id': val >> 48})
    nsyms = struct.unpack_from('<II', data, at(first[DT_HASH]))[1]
    symtab = at(first[DT_SYMTAB])
    symbols = []
    for i in range(nsyms):
        st_name, st_info, _, st_shndx, _, _ = struct.unpack_from('<IBBHQQ', data, symtab + i * 24)
        symbols.append((string(st_name), st_info & 15, st_shndx != 0))
    return records, symbols


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    program, system_dir, app_dir = sys.argv[1:]
    records, symbols = read_module(program)
    needed = {r['id']: r for r in records[DT_NEEDED_MODULE]}
    libraries = {r['id']: r['name'] for r in records[DT_IMPORT_LIB]}

    modules = {}
    problems = []
    for r in records[DT_NEEDED_MODULE]:
        name = r['name']
        path = next((p for p in (os.path.join(app_dir, name + '.prx'), os.path.join(system_dir, name + '.sprx'))
                     if os.path.exists(p)), None)
        if path is None:
            problems.append(f'module {name}: not found in {app_dir} or {system_dir}')
            continue
        m_records, m_symbols = read_module(path)
        # An older version than the console's binds (apps asking for 0x1 start against 0x101); a newer
        # one is a module the console doesn't have yet.
        published = m_records[DT_MODULE_INFO][0]['version']
        if r['version'] > published:
            problems.append(f'module {name}: the program wants version {r["version"]:#x}, the console has {published:#x}')
        exports = {e['name']: e['id'] for e in m_records[DT_EXPORT_LIB]}
        by_library = collections.defaultdict(dict)
        for sym, kind, defined in m_symbols:
            if defined and '#' in sym:
                nid, lib = sym.split('#')[:2]
                by_library[decode_id(lib)][nid] = kind
        modules[name] = (exports, by_library)

    bound = collections.Counter()
    for sym, kind, defined in symbols:
        if defined or '#' not in sym:
            continue
        nid, lib, mod = sym.split('#')[:3]
        library = libraries[decode_id(lib)]
        module = needed[decode_id(mod)]['name']
        if module not in modules:
            continue
        exports, by_library = modules[module]
        if library not in exports:
            problems.append(f'{nid}: library {library} is not published by {module}')
        elif nid not in by_library[exports[library]]:
            problems.append(f'{nid}: not published by {library} in {module}')
        elif by_library[exports[library]][nid] != kind:
            problems.append(f'{nid}: {library} publishes it as a different kind (data or function)')
        else:
            bound[library] += 1

    print(f'{sum(bound.values())} imports bind: ' + ', '.join(f'{k} {v}' for k, v in sorted(bound.items())))
    for p in problems:
        print('  ' + p)
    if problems:
        sys.exit(f'{len(problems)} import(s) would not bind: the console would refuse to start this program.')


if __name__ == '__main__':
    main()
