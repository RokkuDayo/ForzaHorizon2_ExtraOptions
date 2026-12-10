"""A small reader for the parts of a 64-bit Windows DLL the build test looks at."""
from pathlib import Path
import struct


class PeError(Exception):
    pass


def read(path):
    """Returns {'machine', 'dll_characteristics', 'exports': [names], 'imports': {dll: [names]}}."""
    data = Path(path).read_bytes()
    if data[:2] != b'MZ':
        raise PeError('not a PE file')
    pe = struct.unpack_from('<I', data, 0x3c)[0]
    if data[pe:pe + 4] != b'PE\0\0':
        raise PeError('no PE signature')
    machine, section_count, _, _, _, optional_size, _ = struct.unpack_from('<HHIIIHH', data, pe + 4)
    optional = pe + 24
    if struct.unpack_from('<H', data, optional)[0] != 0x20b:
        raise PeError('not a PE32+ (64-bit) image')
    dll_characteristics = struct.unpack_from('<H', data, optional + 70)[0]
    export_rva, _ = struct.unpack_from('<II', data, optional + 112)
    import_rva, _ = struct.unpack_from('<II', data, optional + 120)
    sections = []
    for index in range(section_count):
        _, virtual_size, virtual_address, raw_size, raw_pointer = struct.unpack_from(
            '<8sIIII', data, optional + optional_size + 40 * index)
        sections.append((virtual_address, max(virtual_size, raw_size), raw_pointer))

    def offset(rva):
        for address, size, pointer in sections:
            if address <= rva < address + size:
                return rva - address + pointer
        raise PeError('RVA 0x%x is outside every section' % rva)

    def text(rva):
        start = offset(rva)
        return data[start:data.index(b'\0', start)].decode('ascii')

    exports = []
    if export_rva:
        fields = struct.unpack_from('<IIHHIIIIIII', data, offset(export_rva))
        name_count, names_rva = fields[7], fields[9]
        exports = [text(rva) for rva in struct.unpack_from('<%dI' % name_count, data, offset(names_rva))]

    imports = {}
    if import_rva:
        position = offset(import_rva)
        while True:
            lookup, _, _, name_rva, address_table = struct.unpack_from('<IIIII', data, position)
            if not name_rva:
                break
            names, thunk = [], offset(lookup or address_table)
            while True:
                entry = struct.unpack_from('<Q', data, thunk)[0]
                if not entry:
                    break
                names.append('#%d' % (entry & 0xffff) if entry >> 63 else text((entry & 0x7fffffff) + 2))
                thunk += 8
            imports[text(name_rva)] = names
            position += 20
    return {'machine': machine, 'dll_characteristics': dll_characteristics,
            'exports': sorted(exports), 'imports': imports}
