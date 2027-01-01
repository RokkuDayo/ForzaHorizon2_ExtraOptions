#pragma once

// XML overrides run inside the native resolver. Read the original archive
// directly so resolving the base cannot recurse into the XML cache lock.
enum { XML_LIMIT = 16 * 1024 * 1024, ZIP_DIRECTORY_LIMIT = 32 * 1024 * 1024 };

typedef struct {
    const unsigned char *p, *end;
    unsigned bits, available;
    int failed;
} XmlBits;

static unsigned zip_bits(XmlBits *b, unsigned n) {
    while (b->available < n) {
        if (b->p == b->end) {
            b->failed = 1;
            return 0;
        }
        b->bits |= (unsigned)*b->p++ << b->available;
        b->available += 8;
    }
    unsigned value = b->bits & ((1u << n) - 1);
    b->bits >>= n;
    b->available -= n;
    return value;
}

// Canonical DEFLATE codes, ordered first by bit length and then by symbol.
typedef struct {
    unsigned short count[16], symbols[288];
} XmlCodes;

static int zip_codes(XmlCodes *tree, const unsigned char *lengths, unsigned n, int alphabet) {
    unsigned short offsets[16];
    for (unsigned i = 0; i < 16; ++i)
        tree->count[i] = 0;
    for (unsigned i = 0; i < n; ++i)
        ++tree->count[lengths[i]];
    int remaining = 1;
    unsigned sum = 0;
    for (unsigned i = 1; i <= 15; ++i) {
        remaining = 2 * remaining - tree->count[i];
        if (remaining < 0) return 0;
        offsets[i] = (unsigned short)sum;
        sum += tree->count[i];
    }
    if (remaining && (alphabet || sum != tree->count[1] || sum > 1)) return 0;
    for (unsigned i = 0; i < n; ++i)
        if (lengths[i]) tree->symbols[offsets[lengths[i]]++] = (unsigned short)i;
    return 1;
}

static unsigned zip_symbol(XmlBits *b, const XmlCodes *tree) {
    unsigned base = 0, code = 0;
    for (unsigned i = 1; i <= 15; ++i) {
        code = 2 * code + zip_bits(b, 1);
        if (code < tree->count[i]) return tree->symbols[base + code];
        code -= tree->count[i];
        base += tree->count[i];
    }
    b->failed = 1;
    return 0;
}

static int zip_tables(XmlBits *b, unsigned type, XmlCodes *literal, XmlCodes *distance) {
    unsigned char lengths[320];
    unsigned nl = 288, nd = 32;
    if (type == 1) {
        for (unsigned i = 0; i < nl; ++i)
            lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
        for (unsigned i = 0; i < nd; ++i)
            lengths[nl + i] = 5;
    } else {
        static const unsigned char order[] = {16, 17, 18, 0, 8,  7, 9,  6, 10, 5,
                                              11, 4,  12, 3, 13, 2, 14, 1, 15};
        nl = 257 + zip_bits(b, 5);
        nd = 1 + zip_bits(b, 5);
        unsigned nc = 4 + zip_bits(b, 4);
        if (nl > 286 || nd > 30) return 0;
        for (unsigned i = 0; i < 19; ++i)
            lengths[order[i]] = i < nc ? zip_bits(b, 3) : 0;
        if (!zip_codes(literal, lengths, 19, 1)) return 0;
        for (unsigned i = 0; i < nl + nd;) {
            unsigned s = zip_symbol(b, literal), repeat = 1;
            if (s >= 16) {
                if (s == 16 && !i) return 0;
                repeat = s == 18 ? 11 + zip_bits(b, 7) : 3 + zip_bits(b, s == 16 ? 2 : 3);
                s = s == 16 ? lengths[i - 1] : 0;
            }
            if (b->failed || repeat > nl + nd - i) return 0;
            while (repeat--)
                lengths[i++] = (unsigned char)s;
        }
    }
    return lengths[256] && zip_codes(literal, lengths, nl, 0) && zip_codes(distance, lengths + nl, nd, 0);
}

static inline int zip_inflate(const unsigned char *src, unsigned packed, unsigned char *dst, unsigned size) {
    static const unsigned short lengths[] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                             31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    XmlBits b = {src, src + packed, 0, 0, 0};
    XmlCodes literal, distance;
    unsigned pos = 0, last;
    do {
        last = zip_bits(&b, 1);
        unsigned type = zip_bits(&b, 2);
        if (b.failed || type == 3) return 0;
        if (!type) {
            b.bits = b.available = 0;
            unsigned n = zip_bits(&b, 16);
            unsigned inv = zip_bits(&b, 16);
            if (b.failed || (n ^ inv) != 65535 || n > size - pos || n > (size_t)(b.end - b.p)) return 0;
            memory_copy(dst + pos, b.p, n);
            b.p += n;
            pos += n;
            continue;
        }
        if (!zip_tables(&b, type, &literal, &distance)) return 0;
        for (;;) {
            unsigned s = zip_symbol(&b, &literal);
            if (b.failed || s > 285) return 0;
            if (s == 256) break;
            if (s < 256) {
                if (pos == size) return 0;
                dst[pos++] = (unsigned char)s;
                continue;
            }
            unsigned i = s - 257;
            unsigned n = lengths[i] + zip_bits(&b, i < 8 || i == 28 ? 0 : i / 4 - 1);
            unsigned d = zip_symbol(&b, &distance);
            if (d >= 30) return 0;
            unsigned extra = d < 4 ? 0 : d / 2 - 1;
            unsigned back = d < 4 ? d + 1 : ((2 + (d & 1)) << extra) + 1 + zip_bits(&b, extra);
            if (b.failed || back > pos || n > size - pos) return 0;
            while (n--) {
                dst[pos] = dst[pos - back];
                ++pos;
            }
        }
    } while (!last);
    return pos == size && b.p == b.end;
}

static unsigned zip16(const unsigned char *p) {
    return p[0] | ((unsigned)p[1] << 8);
}
static unsigned zip32(const unsigned char *p) {
    return zip16(p) | (zip16(p + 2) << 16);
}

static int zip_read(HANDLE h, uint64_t offset, void *out, DWORD bytes) {
    LARGE_INTEGER at;
    at.QuadPart = offset;
    DWORD got;
    return SetFilePointerEx(h, at, NULL, FILE_BEGIN) && ReadFile(h, out, bytes, &got, NULL) && got == bytes;
}

static inline unsigned zip_crc(const unsigned char *p, unsigned n) {
    unsigned table[256];
    for (unsigned i = 0; i < 256; ++i) {
        unsigned v = i;
        for (unsigned j = 0; j < 8; ++j)
            v = (v >> 1) ^ ((v & 1) ? 0xedb88320u : 0);
        table[i] = v;
    }
    unsigned crc = ~0u;
    while (n--)
        crc = (crc >> 8) ^ table[(crc ^ *p++) & 255];
    return ~crc;
}

#ifndef EO_ZIP_PRIMITIVES_ONLY
#include "shared/addon_lzx.h"
static unsigned char *zip_extract_data(HANDLE h, const unsigned char *entry, unsigned directory,
                                       unsigned *bytes) {
    unsigned method = zip16(entry + 10), packed = zip32(entry + 20), size = zip32(entry + 24);
    uint64_t offset = zip32(entry + 42);
    unsigned char header[30];
    if ((zip16(entry + 8) & 1) || (method != 0 && method != 8 && method != 21) || !size ||
        size > 32 * 1024 * 1024 || !packed || packed > 32 * 1024 * 1024 + 65536 ||
        (!method && packed != size) || !zip_read(h, offset, header, sizeof(header)) ||
        zip32(header) != 0x04034b50 || zip16(header + 8) != method || (zip16(header + 6) & 1))
        return NULL;
    offset += 30 + zip16(header + 26) + zip16(header + 28);
    if (offset + packed > directory) return NULL;
    unsigned char *data = allocate_xml(size + 1);
    unsigned char *input = method ? allocate_xml(packed) : data;
    unsigned char *result = NULL;
    if (data && input && zip_read(h, offset, input, packed) &&
        (!method ||
         (method == 21 ? zip_lzx(input, packed, data, size) : zip_inflate(input, packed, data, size))) &&
        zip_crc(data, size) == zip32(entry + 16)) {
        result = data;
        *bytes = size;
    }
    if (method) discard(input);
    if (!result) discard(data);
    return result;
}

// Search only the central directory of the candidate ZIP. Member names are
// compared as Windows paths, regardless of the slash style in the archive.
static unsigned char *zip_member_data(HANDLE h, const wchar_t *member, unsigned *bytes) {
    LARGE_INTEGER size;
    if (!GetFileSizeEx(h, &size) || size.QuadPart < 22 || size.QuadPart > 0xffffffffLL) return NULL;
    unsigned tail = size.LowPart < 65557 ? size.LowPart : 65557;
    unsigned char *end = allocate_xml(tail), *entries = NULL;
    wchar_t *name = NULL;
    unsigned char *result = NULL;
    if (!end || !zip_read(h, size.LowPart - tail, end, tail)) goto done;
    unsigned i = tail - 22;
    while (zip32(end + i) != 0x06054b50 || zip16(end + i + 20) != tail - i - 22) {
        if (!i) goto done;
        --i;
    }
    const unsigned char *record = end + i;
    unsigned count = zip16(record + 10), length = zip32(record + 12), offset = zip32(record + 16);
    if (zip32(record + 4) || zip16(record + 8) != count || length > ZIP_DIRECTORY_LIMIT ||
        (uint64_t)offset + length > size.LowPart - tail + i || length < count * 46u)
        goto done;
    entries = allocate_xml(length);
    name = buffer();
    if (!entries || !name || !zip_read(h, offset, entries, length)) goto done;
    int wanted = lstrlenW(member);
    unsigned at = 0;
    for (unsigned j = 0; j < count; ++j) {
        const unsigned char *e = entries + at;
        if (length - at < 46 || zip32(e) != 0x02014b50) break;
        unsigned n = zip16(e + 28), span = 46 + n + zip16(e + 30) + zip16(e + 32);
        if (span > length - at) break;
        at += span;
        if (n < (unsigned)wanted || n > 3u * wanted) continue;
        int chars = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)(e + 46), n, name,
                                        PATH_CAPACITY);
        if (chars != wanted) continue;
        for (int k = 0; k < chars; ++k)
            if (name[k] == L'/') name[k] = L'\\';
        if (CompareStringOrdinal(name, chars, member, wanted, TRUE) == CSTR_EQUAL) {
            result = zip_extract_data(h, e, offset, bytes);
            break;
        }
    }
done:
    discard(name);
    discard(entries);
    discard(end);
    return result;
}

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport)
#endif
unsigned char *addon_zip_read(const wchar_t *path, const wchar_t *member, unsigned *bytes) {
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    unsigned char *data = zip_member_data(h, member, bytes);
    CloseHandle(h);
    return data;
}

static BSTR archived_xml(const wchar_t *media, const wchar_t *relative, wchar_t *path) {
    if (!path_join(path, media, relative)) return NULL;
    size_t prefix = lstrlenW(path) - lstrlenW(relative);
    for (size_t i = lstrlenW(relative); i > 0; --i) {
        if (relative[i - 1] != L'\\') continue;
        // ".zip" fits in the space occupied by the separator and XML filename.
        lstrcpyW(path + prefix + i - 1, L".zip");
        HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE) continue;
        unsigned n = 0;
        unsigned char *raw = zip_member_data(h, relative + i, &n);
        BSTR data = raw && n <= XML_LIMIT ? xml_utf8((const char *)raw, n) : NULL;
        discard(raw);
        CloseHandle(h);
        if (data) return data;
    }
    return NULL;
}

#endif
