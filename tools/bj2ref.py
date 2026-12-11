#!/usr/bin/env python3
"""BinJson 2 reference encoder and test-vector generator.

Written from spec/FORMAT.md, independently of the C# library, so that the vectors
check the library against the specification and not against itself.

Usage:  python3 tools/bj2ref.py <output folder>     (normally spec/vectors)

Values are described with the explicit "typed notation" of spec/vectors/README.md.
Only the Python standard library is used.
"""
import base64
import hashlib
import hmac
import json
import os
import struct
import sys
import uuid
import zlib

from xxh64 import xxh64

# ---------------------------------------------------------------- primitives

def varint(n):
    if n < 0 or n >= 1 << 64:
        raise ValueError(n)
    out = bytearray()
    while True:
        b = n & 0x7F
        n >>= 7
        if n:
            out.append(b | 0x80)
        else:
            out.append(b)
            return bytes(out)


def zigzag(n):
    if not -(1 << 63) <= n < (1 << 63):
        raise ValueError(n)
    return ((n << 1) ^ (n >> 63)) & ((1 << 64) - 1)


def f32_bits(x):
    return struct.pack('<f', x)


# ---------------------------------------------------------------- test registry
# Field types: name -> (struct format, size)
FIELD = {
    'int8': ('<b', 1), 'uint8': ('<B', 1), 'bool8': ('<?', 1),
    'int16': ('<h', 2), 'uint16': ('<H', 2),
    'int32': ('<i', 4), 'uint32': ('<I', 4), 'float32': ('<f', 4),
    'int64': ('<q', 8), 'uint64': ('<Q', 8), 'float64': ('<d', 8),
}

# The registry used by the vectors (documented in spec/vectors/README.md).
REGISTRY = {
    1: ('pt3', [('x', 'float32'), ('y', 'float32'), ('z', 'float32')]),
    2: ('rec', [('flags', 'uint8'), ('kind', 'int8'), ('level', 'uint16'), ('score', 'int32'), ('time_ms', 'uint32')]),
    3: ('allf', [('a', 'int8'), ('b', 'uint8'), ('c', 'int16'), ('d', 'uint16'), ('e', 'int32'), ('f', 'uint32'),
                 ('g', 'int64'), ('h', 'uint64'), ('i', 'float32'), ('j', 'float64'), ('k', 'bool8')]),
}
EXTENSIONS = {40: 'blob'}


def struct_bytes(type_id, fields):
    name, layout = REGISTRY[type_id]
    out = bytearray()
    for fname, ftype in layout:
        fmt, _ = FIELD[ftype]
        out += struct.pack(fmt, fields[fname])
    return bytes(out)


def struct_size(type_id):
    return sum(FIELD[t][1] for _, t in REGISTRY[type_id][1])


# ---------------------------------------------------------------- writer

class Writer:
    def __init__(self, intern=False, intern_min=4, intern_max=64):
        self.out = bytearray()
        self.keys = {}
        self.strings = {}
        self.intern = intern
        self.intern_min = intern_min
        self.intern_max = intern_max

    def key(self, k):
        if k in self.keys:
            self.out += varint(self.keys[k] << 1)
        else:
            b = k.encode('utf-8')
            self.keys[k] = len(self.keys)
            self.out += varint((len(b) << 1) | 1) + b

    def string(self, s):
        b = s.encode('utf-8')
        n = len(b)
        if self.intern and self.intern_min <= n <= self.intern_max:
            if s in self.strings:
                self.out += b'\x09' + varint(self.strings[s])
            else:
                self.strings[s] = len(self.strings)
                self.out += b'\x0A' + varint(n) + b
        elif n <= 31:
            self.out += bytes([0x80 + n]) + b
        else:
            self.out += b'\x08' + varint(n) + b

    def value(self, v):
        t = v[0]
        o = self.out
        if t == 'null':
            o.append(0x00)
        elif t == 'bool':
            o.append(0x02 if v[1] else 0x01)
        elif t == 'int':
            n = v[1]
            if 0 <= n <= 63:
                o.append(0x40 + n)
            elif -32 <= n <= -1:
                o.append(0x100 + n)
            elif n >= 1 << 63:
                o.append(0x04)
                o += varint(n)
            else:
                o.append(0x03)
                o += varint(zigzag(n))
        elif t == 'f32':
            raw = f32_bits(v[1]) if not isinstance(v[1], str) else bytes.fromhex(v[1])
            x = struct.unpack('<f', raw)[0]
            neg_zero = raw == b'\x00\x00\x00\x80'
            if x == x and x not in (float('inf'), float('-inf')) and x == int(x) and abs(x) < (1 << 24) and not neg_zero:
                o.append(0x07)
                o += varint(zigzag(int(x)))
            else:
                o.append(0x05)
                o += raw
        elif t == 'f64':
            raw = struct.pack('<d', v[1]) if not isinstance(v[1], str) else bytes.fromhex(v[1])
            o.append(0x06)
            o += raw
        elif t == 'str':
            self.string(v[1])
        elif t == 'bin':
            b = bytes.fromhex(v[1])
            o.append(0x0B)
            o += varint(len(b)) + b
        elif t == 'arr':
            items = v[1]
            n = len(items)
            if n <= 15:
                o.append(0xA0 + n)
            else:
                o.append(0x0C)
                o += varint(n)
            for it in items:
                self.value(it)
        elif t == 'obj':
            fields = v[1]
            n = len(fields)
            if n <= 15:
                o.append(0xB0 + n)
            else:
                o.append(0x0D)
                o += varint(n)
            for k, fv in fields:
                self.key(k)
                self.value(fv)
        elif t == 'tarr':
            elem, items = v[1], v[2]
            data = bytearray()
            if elem == 'bool':
                code = 0x01
                data = bytearray((len(items) + 7) // 8)
                for i, b in enumerate(items):
                    if b:
                        data[i // 8] |= 1 << (i % 8)
            elif elem == 'int':
                code = 0x02
                for n in items:
                    data += varint(zigzag(n))
            elif elem == 'float32':
                code = 0x03
                for x in items:
                    data += f32_bits(x)
            elif elem == 'float64':
                code = 0x04
                for x in items:
                    data += struct.pack('<d', x)
            elif elem == 'string':
                code = 0x05
                for s in items:
                    b = s.encode('utf-8')
                    data += varint(len(b)) + b
            elif elem == 'guid':
                code = 0x06
                for g in items:
                    data += uuid.UUID(g).bytes_le
            else:
                raise ValueError(elem)
            o.append(0x0E)
            o.append(code)
            o += varint(len(items)) + varint(len(data)) + data
        elif t == 'struct':
            b = struct_bytes(v[1], v[2])
            o.append(0x10)
            o += varint(v[1]) + varint(len(b)) + b
        elif t == 'block':
            size = struct_size(v[1])
            o.append(0x0F)
            o += varint(v[1]) + varint(size) + varint(len(v[2]))
            for rec in v[2]:
                o += struct_bytes(v[1], rec)
        elif t == 'ext':
            b = bytes.fromhex(v[2])
            o.append(0x11)
            o += varint(v[1]) + varint(len(b)) + b
        elif t == 'guid':
            o.append(0x12)
            o += uuid.UUID(v[1]).bytes_le
        elif t == 'time':
            o.append(0x13)
            o += varint(zigzag(v[1]))
        else:
            raise ValueError(t)


def encode_value(v, **opts):
    w = Writer(**opts)
    w.value(v)
    return bytes(w.out)


# ---------------------------------------------------------------- container

MAGIC = b'BJ2\x00'
F_DEFLATE, F_HMAC, F_SECTIONS = 1, 2, 4


def deflate_raw(data):
    c = zlib.compressobj(9, zlib.DEFLATED, -15)
    return c.compress(data) + c.flush()


def sections_body(sections):
    out = bytearray(varint(len(sections)))
    for name, version, payload in sections:
        nb = name.encode('ascii')
        out += varint(len(nb)) + nb + varint(version) + varint(len(payload)) + payload
    return bytes(out)


def container(body, kind=b'\x00\x00\x00\x00', content_version=0, deflate=False, key=None, sections=False,
              stored_override=None):
    flags = (F_DEFLATE if deflate else 0) | (F_HMAC if key is not None else 0) | (F_SECTIONS if sections else 0)
    stored = deflate_raw(body) if deflate else body
    if stored_override is not None:
        stored = stored_override
    h = bytearray(MAGIC + bytes([1, flags, 0, 0]) + kind + struct.pack('<III', content_version, len(stored), len(body)))
    h += struct.pack('<Q', xxh64(bytes(h) + stored))
    mac = hmac.new(key, bytes(h) + stored, hashlib.sha256).digest() if key is not None else b''
    return bytes(h) + mac + stored


def rehash(file_bytes):
    """Recomputes the xxHash64 of a container (used to build vectors that fail later checks)."""
    b = bytearray(file_bytes)
    flags = b[5]
    off = 64 if flags & F_HMAC else 32
    b[24:32] = struct.pack('<Q', xxh64(bytes(b[0:24]) + bytes(b[off:])))
    return bytes(b)


# ---------------------------------------------------------------- vectors

def I(n): return ['int', n]
def S(s): return ['str', s]
def F(x): return ['f32', x]
def D(x): return ['f64', x]
def A(*xs): return ['arr', list(xs)]
def O(*kv): return ['obj', list(kv)]

PT = {'x': 1.5, 'y': -2.0, 'z': 0.25}
REC = {'flags': 5, 'kind': -1, 'level': 156, 'score': 2500000, 'time_ms': 61234}

VALUES = [
    ('null', 'Null', ['null'], {}),
    ('false', 'False', ['bool', False], {}),
    ('true', 'True', ['bool', True], {}),
    ('int_0', 'FixInt lower bound', I(0), {}),
    ('int_63', 'FixInt upper bound', I(63), {}),
    ('int_64', 'First integer that needs tag 03', I(64), {}),
    ('int_neg1', 'FixNeg -1', I(-1), {}),
    ('int_neg32', 'FixNeg lower bound', I(-32), {}),
    ('int_neg33', 'First negative that needs tag 03', I(-33), {}),
    ('int_300', 'Two-byte varint', I(300), {}),
    ('int_min', 'long.MinValue', I(-(1 << 63)), {}),
    ('int_max', 'long.MaxValue', I((1 << 63) - 1), {}),
    ('uint_big', '2^63 needs UIntBig', I(1 << 63), {}),
    ('uint_max', 'ulong.MaxValue', I((1 << 64) - 1), {}),
    ('f32_3', 'Integral float32 is compacted (tag 07), still a float', F(3.0), {}),
    ('f32_neg1000', 'Negative integral float32', F(-1000.0), {}),
    ('f32_1_5', 'Fractional float32', F(1.5), {}),
    ('f32_0_1', 'float32 0.1 (rounded)', F(0.1), {}),
    ('f32_neg0', '-0.0 is never compacted', ['f32', '00000080'], {}),
    ('f32_2pow24', '2^24 is not compacted', F(16777216.0), {}),
    ('f32_nan', 'NaN keeps its bits', ['f32', '0000c07f'], {}),
    ('f64_0_1', 'float64 is never compacted', D(0.1), {}),
    ('f64_2', 'Integral float64', D(2.0), {}),
    ('str_empty', 'Empty string', S(''), {}),
    ('str_ascii', 'Short string', S('hola'), {}),
    ('str_utf8', 'Multi-byte UTF-8 (Japanese, emoji)', S('ñ日本\U0001F600'), {}),
    ('str_31', 'Longest FixStr', S('a' * 31), {}),
    ('str_32', 'Shortest tag-08 string', S('b' * 32), {}),
    ('bin_empty', 'Empty binary', ['bin', ''], {}),
    ('bin_bytes', 'Binary', ['bin', '00ff10'], {}),
    ('arr_empty', 'Empty array', A(), {}),
    ('arr_mixed', 'Mixed array', A(I(1), S('a'), ['null'], A(['bool', True])), {}),
    ('arr_16', 'Array that needs tag 0C', ['arr', [I(i) for i in range(16)]], {}),
    ('obj_empty', 'Empty object', O(), {}),
    ('obj_keys', 'Key table: definitions then references', A(
        O(('x', I(3)), ('y', I(-2)), ('script', S(''))),
        O(('x', I(4)), ('y', I(5)), ('script', S('')))), {}),
    ('obj_16', 'Object that needs tag 0D', ['obj', [('k%02d' % i, I(i)) for i in range(16)]], {}),
    ('obj_empty_key', 'The empty key', O(('', I(1))), {}),
    ('obj_nested', 'Nested objects share one key table', O(
        ('a', O(('b', O(('a', I(1)))))), ('b', I(2))), {}),
    ('intern', 'Interned strings (writer option)', A(S('stone'), S('stone'), S('abc'), S('stone'), S('x' * 65)),
     {'intern': True}),
    ('tarr_bool', 'Typed bool array, 10 bits', ['tarr', 'bool', [True, False, True, True, False, False, False, False, True, True]], {}),
    ('tarr_int', 'Typed int array', ['tarr', 'int', [0, -1, 1, 300, -(1 << 63)]], {}),
    ('tarr_f32', 'Typed float32 array', ['tarr', 'float32', [1.0, -0.5, 3.25]], {}),
    ('tarr_f64', 'Typed float64 array', ['tarr', 'float64', [0.1]], {}),
    ('tarr_str', 'Typed string array (never interned)', ['tarr', 'string', ['', 'ab', 'ñ']], {}),
    ('tarr_guid', 'Typed guid array', ['tarr', 'guid', ['00112233-4455-6677-8899-aabbccddeeff']], {}),
    ('tarr_empty', 'Empty typed array', ['tarr', 'int', []], {}),
    ('struct_pt3', 'Registered struct pt3 (12 bytes)', ['struct', 1, PT], {}),
    ('struct_allf', 'Registered struct with every field type', ['struct', 3, {
        'a': -1, 'b': 255, 'c': -2, 'd': 65535, 'e': -3, 'f': 4294967295, 'g': -4, 'h': (1 << 64) - 1,
        'i': 1.5, 'j': -2.5, 'k': True}], {}),
    ('block_rec', 'Block of two rec records', ['block', 2, [REC, {'flags': 0, 'kind': 0, 'level': 1, 'score': 0, 'time_ms': 0}]], {}),
    ('block_empty', 'Empty block', ['block', 1, []], {}),
    ('ext_blob', 'Extension 40 with an opaque payload', ['ext', 40, 'deadbeef'], {}),
    ('guid', 'Guid byte order', ['guid', '00112233-4455-6677-8899-aabbccddeeff'], {}),
    ('time_epoch', 'Timestamp 0', ['time', 0], {}),
    ('time_2026', 'Timestamp 2026-10-31T10:00:00.000Z', ['time', 1793440800000], {}),
    ('time_neg', 'Timestamp before 1970', ['time', -1], {}),
]

KEY = bytes(range(32))

LEVEL = O(('id', S('eg-01')), ('size', ['struct', 1, PT]), ('items', A(O(('x', I(1)), ('y', I(2))), O(('x', I(3)), ('y', I(4))))))


def container_vectors():
    body = encode_value(LEVEL)
    big = encode_value(['arr', [S('repeated text value') for _ in range(64)]])
    secs = [('profile', 1, encode_value(O(('name', S('Marc'))))),
            ('runs', 3, encode_value(['block', 2, [REC]]))]
    return [
        ('plain', 'Kind RQLV, content version 7, no flags', container(body, b'RQLV', 7), LEVEL, None, None),
        ('no_kind', 'Kind 0000', container(body), LEVEL, None, None),
        ('hmac', 'HMAC-SHA256 with key 00..1f', container(body, b'RQSV', 1, key=KEY), LEVEL, None, KEY),
        ('deflate', 'Deflate body (decode-only: compressor output is not canonical)',
         container(big, b'RQSV', 1, deflate=True), ['arr', [S('repeated text value') for _ in range(64)]], None, None),
        ('sections', 'Two sections with independent key tables', container(sections_body(secs), b'RQPF', 2, sections=True),
         None, [('profile', 1, O(('name', S('Marc')))), ('runs', 3, ['block', 2, [REC]])], None),
        ('all_flags', 'Deflate + HMAC + sections', container(sections_body(secs), b'RQPF', 2, deflate=True, key=KEY, sections=True),
         None, [('profile', 1, O(('name', S('Marc')))), ('runs', 3, ['block', 2, [REC]])], KEY),
    ]


def invalid_vectors():
    good = container(encode_value(LEVEL), b'RQLV', 7)
    hm = container(encode_value(LEVEL), b'RQSV', 1, key=KEY)
    V = []

    def val(name, hexs, err, desc, **extra):
        V.append(dict(name=name, root='value', hex=hexs, error=err, description=desc, **extra))

    def cont(name, data, err, desc, **extra):
        V.append(dict(name=name, root='container', hex=data.hex(), error=err, description=desc, **extra))

    val('empty_input', '', 'Truncated', 'No bytes at all')
    val('int_truncated', '03', 'Truncated', 'Int tag without its varint')
    val('varint_11_bytes', '03' + '80' * 10 + '00', 'VarintOverflow', 'Varint longer than 10 bytes')
    val('varint_10th_byte', '03' + 'ff' * 9 + '02', 'VarintOverflow', '10th byte above 1')
    val('reserved_tag_14', '14', 'ReservedTag', 'First reserved tag')
    val('reserved_tag_3f', '3f', 'ReservedTag', 'Last reserved tag of the low range')
    val('reserved_tag_c0', 'c0', 'ReservedTag', 'Reserved high range')
    val('uintbig_small', '0401', 'BadTag', 'UIntBig with a value below 2^63')
    val('fixstr_truncated', '83616263'[:6], 'Truncated', 'FixStr of 3 bytes with only 2')
    val('bad_utf8', '81ff', 'InvalidUtf8', 'Invalid UTF-8 byte')
    val('overlong_utf8', '82c0af', 'InvalidUtf8', 'Overlong UTF-8 encoding')
    val('count_beyond_data', '0c' + varint(1000).hex() + '40', 'Truncated', 'Array count larger than the remaining bytes')
    val('key_index_out_of_range', 'b10240', 'KeyIndexOutOfRange', 'Reference to key 1 in an empty table')
    val('duplicate_key_definition', 'a2' + 'b1037840' + 'b1037841', 'DuplicateKeyDefinition', 'Key "x" defined twice in one root')
    val('duplicate_key', 'b2037840' + '0041', 'DuplicateKey', 'Same key twice in one object')
    val('string_ref_out_of_range', '0900', 'StringIndexOutOfRange', 'StringRef with an empty string table')
    val('typed_bad_element', '0e070000', 'BadElementType', 'Unknown element type 07')
    val('typed_f32_length', '0e030207' + '00' * 7, 'TypedArrayLengthMismatch', '2 float32 declared with 7 bytes')
    val('typed_int_leftover', '0e02010240' + '00', 'TypedArrayLengthMismatch', '1 int declared, 2 bytes, 1 byte left over')
    val('typed_bool_padding', '0e01010102', 'TypedArrayLengthMismatch', 'Unused bool bit set')
    val('trailing_bytes', '4040', 'TrailingBytes', 'Second value after the root')
    val('struct_size_mismatch', '100108' + '00' * 8, 'StructSizeMismatch', 'pt3 is 12 bytes, 8 declared (with the vector registry)', registry=True)
    val('block_size_mismatch', '0f010801' + '00' * 8, 'StructSizeMismatch', 'Block of pt3 with record size 8 (with the vector registry)', registry=True)
    val('type_id_zero', '100000', 'BadTag', 'Struct with type id 0')
    val('depth_limit', 'a1' * 5 + 'a0', 'LimitExceeded', 'Six nested arrays with MaxDepth 5', limits={'maxDepth': 5}, limit='Depth')
    val('string_limit', '85' + '61' * 5, 'LimitExceeded', '5-byte string with MaxStringBytes 4', limits={'maxStringBytes': 4}, limit='StringBytes')
    val('count_limit', 'a3404040', 'LimitExceeded', '3 elements with MaxContainerCount 2', limits={'maxContainerCount': 2}, limit='ContainerCount')

    cont('too_short', good[:31], 'Truncated', 'Header shorter than 32 bytes')
    b = bytearray(good); b[0] = 0x43
    cont('bad_magic', bytes(b), 'BadMagic', 'Magic CJ2\\0')
    b = bytearray(good); b[4] = 2
    cont('container_version', bytes(b), 'UnsupportedContainerVersion', 'Container version 2')
    b = bytearray(good); b[5] = 8
    cont('unknown_flags', bytes(b), 'UnknownFlags', 'Flag bit 3')
    b = bytearray(good); b[6] = 1
    cont('reserved_not_zero', bytes(b), 'ReservedNotZero', 'Reserved byte 6')
    cont('kind_mismatch', good, 'KindMismatch', 'Caller expects RQSV, file is RQLV', expectKind='RQSV')
    cont('length_short', good[:-1], 'LengthMismatch', 'Body one byte shorter than declared')
    cont('length_long', good + b'\x00', 'LengthMismatch', 'One extra byte after the body')
    b = bytearray(good); b[16:20] = struct.pack('<I', len(good)); b[20:24] = struct.pack('<I', len(good))
    cont('length_huge', bytes(b), 'LengthMismatch', 'Declared body longer than the file')
    b = bytearray(good); b[-1] ^= 1
    cont('hash_mismatch', bytes(b), 'HashMismatch', 'One body bit flipped')
    b = bytearray(hm); b[-1] ^= 1
    cont('hmac_mismatch', rehash(bytes(b)), 'HmacMismatch', 'Body edited and xxHash recomputed, HMAC not', hmacKey=KEY.hex())
    cont('hmac_wrong_key', hm, 'HmacMismatch', 'Right file, wrong key', hmacKey=bytes(32).hex())
    cont('hmac_key_required', hm, 'HmacKeyRequired', 'File has a MAC, caller gave no key')
    cont('hmac_missing', good, 'HmacKeyRequired', 'Caller requires a MAC, file has none', hmacKey=KEY.hex(), requireHmac=True)
    bad = container(encode_value(LEVEL), deflate=True, stored_override=b'\xff\xff\xff\xff')
    cont('deflate_garbage', bad, 'DecompressionFailed', 'Invalid Deflate stream')
    body = encode_value(LEVEL)
    b = bytearray(container(body, deflate=True)); b[20:24] = struct.pack('<I', len(body) - 1)
    cont('deflate_longer', rehash(bytes(b)), 'DecompressionFailed', 'Inflates to more bytes than declared')
    # One non-final stored block (BFINAL=0, BTYPE=00, LEN=1, NLEN=FEFF, data 40 = fixint 0):
    # the decoded length matches, but the stream never sets BFINAL, so it is not a complete
    # raw Deflate stream (RFC 1951, section 3.2.3).
    cont('deflate_no_final_block',
         container(b'\x40', deflate=True, stored_override=bytes.fromhex('000100feff40')),
         'DecompressionFailed', 'Raw Deflate with no BFINAL=1 block; decoded length already satisfied')
    b = bytearray(container(body)); b[20:24] = struct.pack('<I', 1 << 30)
    cont('plain_lengths_differ', rehash(bytes(b)), 'LengthMismatch', 'Not compressed but lengths differ')
    b = bytearray(container(body, deflate=True)); b[20:24] = struct.pack('<I', 1 << 30)
    cont('decoded_limit', rehash(bytes(b)), 'LimitExceeded', 'Declares 1 GiB decoded with the Save preset', limit='DecodedBytes', limits={'preset': 'Save'})
    dup = sections_body([('a', 1, encode_value(I(1))), ('a', 1, encode_value(I(2)))])
    cont('section_duplicate', container(dup, sections=True), 'BadSection', 'Two sections named "a"')
    badname = sections_body([('A!', 1, encode_value(I(1)))])
    cont('section_bad_name', container(badname, sections=True), 'BadSection', 'Section name outside [a-z0-9._-]')
    over = bytearray(varint(1) + varint(1) + b'a' + varint(1) + varint(5) + encode_value(I(1)))
    cont('section_length', container(bytes(over), sections=True), 'Truncated', 'Section declares 5 bytes, 1 present')
    trail = encode_value(I(1)) + b'\x40'
    cont('body_trailing', container(trail), 'TrailingBytes', 'Body has a second value')
    return V


def main(out_dir):
    os.makedirs(out_dir, exist_ok=True)
    values = []
    for name, desc, v, opts in VALUES:
        values.append(dict(name=name, description=desc, options=opts, value=v, hex=encode_value(v, **opts).hex()))
    containers = []
    for name, desc, data, v, secs, key in container_vectors():
        e = dict(name=name, description=desc, hex=data.hex(), kind=data[8:12].decode('latin-1'),
                 contentVersion=struct.unpack('<I', data[12:16])[0], flags=data[5])
        if key is not None:
            e['hmacKey'] = key.hex()
        if v is not None:
            e['value'] = v
        if secs is not None:
            e['sections'] = [dict(name=n, version=ver, value=val) for n, ver, val in secs]
        containers.append(e)
    invalid = invalid_vectors()
    reg = {str(k): dict(name=n, fields=[dict(name=f, type=t) for f, t in lay]) for k, (n, lay) in REGISTRY.items()}
    meta = dict(format='BinJson 2 test vectors', formatVersion=1, generator='tools/bj2ref.py',
                registry=reg, extensions={str(k): v for k, v in EXTENSIONS.items()})
    for fname, items in (('values.json', values), ('containers.json', containers), ('invalid.json', invalid)):
        with open(os.path.join(out_dir, fname), 'w', encoding='utf-8', newline='\n') as f:
            json.dump(dict(meta, vectors=items), f, ensure_ascii=False, indent=1)
            f.write('\n')
    print('%d values, %d containers, %d invalid' % (len(values), len(containers), len(invalid)))


if __name__ == '__main__':
    main(sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), '..', 'spec', 'vectors'))
