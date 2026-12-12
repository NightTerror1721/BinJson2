#!/usr/bin/env python3
"""Generates the C++ embedded self-test vectors from spec/vectors (standard library only).

The C++ counterpart of tools/gen_selftest.py. It reads the same spec/vectors JSON and the
same bj2ref.REGISTRY / bj2ref.EXTENSIONS, and writes:

  CPP/include/binjson2/diagnostics/self_test_vectors.hpp
  CPP/src/diagnostics/self_test_vectors.cpp

The canonical text is the same BJCanonical notation that gen_selftest.py embeds:
  null | true | false | i:<decimal> | f:<4 LE bytes hex> | d:<8 LE bytes hex> |
  s:<utf-8 hex> | b:<hex> | g:<guid D form> | t:<ms> | [v,v,...] |
  {<key utf-8 hex>=v,...} | ta:<element type>[e,e,...] |
  st:<id>:<hex> | bl:<id>:<record size>:<count>:<hex> | ex:<id>:<hex>

Usage:
  python tools/gen_selftest_cpp.py            write both files
  python tools/gen_selftest_cpp.py --check    fail with a diff when the tracked files are stale
"""
import difflib
import json
import os
import struct
import sys
import uuid

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bj2ref  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, '..'))
CPP = os.path.join(ROOT, 'CPP')
VECTORS = os.path.join(ROOT, 'spec', 'vectors')
HEADER = os.path.join(CPP, 'include', 'binjson2', 'diagnostics', 'self_test_vectors.hpp')
SOURCE = os.path.join(CPP, 'src', 'diagnostics', 'self_test_vectors.cpp')


def fbits(x, fmt):
    if isinstance(x, str):
        return x
    return struct.pack(fmt, x).hex()


def canon(v):
    kind = v[0]
    if kind == 'null':
        return 'null'
    if kind == 'bool':
        return 'true' if v[1] else 'false'
    if kind == 'int':
        return 'i:%d' % v[1]
    if kind == 'f32':
        return 'f:' + fbits(v[1], '<f')
    if kind == 'f64':
        return 'd:' + fbits(v[1], '<d')
    if kind == 'str':
        return 's:' + v[1].encode('utf-8').hex()
    if kind == 'bin':
        return 'b:' + v[1]
    if kind == 'guid':
        return 'g:' + v[1]
    if kind == 'time':
        return 't:%d' % v[1]
    if kind == 'arr':
        return '[' + ','.join(canon(x) for x in v[1]) + ']'
    if kind == 'obj':
        return '{' + ','.join(k.encode('utf-8').hex() + '=' + canon(x) for k, x in v[1]) + '}'
    if kind == 'tarr':
        return 'ta:%s[%s]' % (v[1], ','.join(canon_element(v[1], x) for x in v[2]))
    if kind == 'struct':
        return 'st:%d:%s' % (v[1], bj2ref.struct_bytes(v[1], v[2]).hex())
    if kind == 'block':
        data = b''.join(bj2ref.struct_bytes(v[1], r) for r in v[2])
        return 'bl:%d:%d:%d:%s' % (v[1], bj2ref.struct_size(v[1]), len(v[2]), data.hex())
    if kind == 'ext':
        return 'ex:%d:%s' % (v[1], v[2])
    raise ValueError(kind)


def canon_element(t, x):
    if t == 'bool':
        return 'true' if x else 'false'
    if t == 'int':
        return 'i:%d' % x
    if t == 'float32':
        return 'f:' + struct.pack('<f', x).hex()
    if t == 'float64':
        return 'd:' + struct.pack('<d', x).hex()
    if t == 'string':
        return 's:' + x.encode('utf-8').hex()
    if t == 'guid':
        return 'g:' + str(uuid.UUID(x))
    raise ValueError(t)


# Same mapping as gen_selftest.py: the spec field-type spelling to the enum name. The C++ and
# C# enumerator spellings are identical (FieldType::Int8 / BJFieldType.Int8).
FIELD_ENUM = {'int8': 'Int8', 'uint8': 'UInt8', 'int16': 'Int16', 'uint16': 'UInt16',
              'int32': 'Int32', 'uint32': 'UInt32', 'int64': 'Int64', 'uint64': 'UInt64',
              'float32': 'Float32', 'float64': 'Float64', 'bool8': 'Bool8'}


def container_summary(v):
    """kind|contentVersion|flags|body, where body is the canonical value or name:version=value;... for sections."""
    kind = v['kind'].encode('latin-1').hex()
    if 'sections' in v:
        body = ';'.join('%s:%d=%s' % (s['name'], s['version'], canon(s['value'])) for s in v['sections'])
    else:
        body = canon(v['value'])
    return '%s|%d|%d|%s' % (kind, v['contentVersion'], v['flags'], body)


def cpp(s):
    """A C++ string literal for `s`; the generated files are ASCII only."""
    out = []
    for ch in s:
        code = ord(ch)
        if code < 0x20 or code > 0x7E:
            raise ValueError('non-ASCII or control character in generated text: %r' % s)
        if ch == '\\':
            out.append('\\\\')
        elif ch == '"':
            out.append('\\"')
        else:
            out.append(ch)
    return '"' + ''.join(out) + '"'


def build():
    values = json.load(open(os.path.join(VECTORS, 'values.json'), encoding='utf-8'))['vectors']
    invalid = json.load(open(os.path.join(VECTORS, 'invalid.json'), encoding='utf-8'))['vectors']
    containers = json.load(open(os.path.join(VECTORS, 'containers.json'), encoding='utf-8'))['vectors']

    lines = []
    for v in values:
        intern = 'true' if v['options'].get('intern') else 'false'
        lines.append('    {%s, %s, %s, %s},' % (
            cpp(v['name']), cpp(v['hex']), cpp(canon(v['value'])), intern))

    bad = []
    for v in invalid:
        if v['root'] != 'value':
            continue
        lim = v.get('limits', {})
        bad.append('    {%s, %s, ErrorCode::%s, LimitKind::%s, %d, %d, %d, %s},' % (
            cpp(v['name']), cpp(v['hex']), v['error'], v.get('limit', 'None'),
            lim.get('maxDepth', 0), lim.get('maxStringBytes', -1), lim.get('maxContainerCount', -1),
            'true' if v.get('registry') else 'false'))

    cont = []
    for v in containers:
        cont.append('    {%s, %s, %s, %s},' % (
            cpp(v['name']), cpp(v['hex']), cpp(v.get('hmacKey', '')), cpp(container_summary(v))))

    bad_cont = []
    for v in invalid:
        if v['root'] != 'container':
            continue
        preset = v.get('limits', {}).get('preset', '')
        bad_cont.append('    {%s, %s, ErrorCode::%s, LimitKind::%s, %s, %s, %s},' % (
            cpp(v['name']), cpp(v['hex']), v['error'], v.get('limit', 'None'),
            cpp(v.get('hmacKey', '')), cpp(v.get('expectKind', '')), cpp(preset)))

    reg = []
    for tid, (name, layout) in sorted(bj2ref.REGISTRY.items()):
        fields = ', '.join('{%s, FieldType::%s}' % (cpp(f), FIELD_ENUM[t]) for f, t in layout)
        reg.append('    registry.registerStruct(%d, %s, StructLayout::create({%s}));' % (
            tid, cpp(name), fields))
    for tid, name in sorted(bj2ref.EXTENSIONS.items()):
        reg.append('    registry.registerExtension(%d, %s);' % (tid, cpp(name)))

    header = '''#pragma once

// <auto-generated>
// Generated by tools/gen_selftest_cpp.py from spec/vectors. Do not edit by hand.
// </auto-generated>

// The shared self-test vectors (spec/vectors) as C++ data. The C# counterpart is
// BJSelfTestVectors.cs, generated from the same JSON by tools/gen_selftest.py; the two
// generators use their own canonical text routines, and the vectors are produced by the
// independent encoder in tools/bj2ref.py, so neither implementation defines the expected
// bytes.
//
// `registerTypes` builds the vector registry (three structs without a C++ type and one raw
// extension) that the vectors use; it mirrors BJSelfTestVectors.Registry(). Each accessor
// returns a view over a static array and adds no allocation.

#include <binjson2/core/errors.hpp>
#include <binjson2/types/registry.hpp>
#include <binjson2/types/struct_layout.hpp>

#include <span>
#include <string_view>

namespace binjson2::selftest {

// One bare value vector: the writer produces `hex` for the value whose canonical text is
// `canonical` (BJCanonical notation), the reader turns `hex` into that value, and `intern`
// selects the writer's intern option.
struct ValueVector final {
    std::string_view name;
    std::string_view hex;
    std::string_view canonical;
    bool intern;
};

// One invalid bare value: reading `hex` fails with `error`. A LimitExceeded error carries
// `limit`; maxDepth 0 and maxStringBytes/maxContainerCount -1 mean "use the preset value".
// `registry` selects the vector registry instead of no registry.
struct InvalidVector final {
    std::string_view name;
    std::string_view hex;
    ErrorCode error;
    LimitKind limit;
    Int32 maxDepth;
    Int32 maxStringBytes;
    Int32 maxContainerCount;
    bool registry;
};

// One complete file: the reader opens `hex` (with `keyHex` as HMAC key when non-empty) and
// gets the summary `kind hex|content version|flags|canonical body`.
struct ContainerVector final {
    std::string_view name;
    std::string_view hex;
    std::string_view keyHex;
    std::string_view summary;
};

// One broken container: opening `hex` fails with `error`/`limit`; `keyHex` empty means no
// key, `expectKind` empty means any kind, `preset` empty means the Default limits.
struct InvalidContainerVector final {
    std::string_view name;
    std::string_view hex;
    ErrorCode error;
    LimitKind limit;
    std::string_view keyHex;
    std::string_view expectKind;
    std::string_view preset;
};

[[nodiscard]] std::span<const ValueVector> values() noexcept;
[[nodiscard]] std::span<const InvalidVector> invalid() noexcept;
[[nodiscard]] std::span<const ContainerVector> containers() noexcept;
[[nodiscard]] std::span<const InvalidContainerVector> invalidContainers() noexcept;

// The registry of the vectors: the structs without a C++ type and the raw extensions, in id
// order, mirroring BJSelfTestVectors.Registry(). Built on each call; the caller owns it and
// may seal it (the self-test does, as the C# Registry() does).
void registerTypes(TypeRegistry& registry);

} // namespace binjson2::selftest
'''

    source = '''// <auto-generated>
// Generated by tools/gen_selftest_cpp.py from spec/vectors. Do not edit by hand.
// </auto-generated>

#include <binjson2/diagnostics/self_test_vectors.hpp>

namespace binjson2::selftest {
namespace {

constexpr ValueVector ValueVectors[]{
%s
};

constexpr InvalidVector InvalidVectors[]{
%s
};

constexpr ContainerVector ContainerVectors[]{
%s
};

constexpr InvalidContainerVector InvalidContainerVectors[]{
%s
};

} // namespace

std::span<const ValueVector> values() noexcept
{
    return std::span<const ValueVector>{ValueVectors};
}

std::span<const InvalidVector> invalid() noexcept
{
    return std::span<const InvalidVector>{InvalidVectors};
}

std::span<const ContainerVector> containers() noexcept
{
    return std::span<const ContainerVector>{ContainerVectors};
}

std::span<const InvalidContainerVector> invalidContainers() noexcept
{
    return std::span<const InvalidContainerVector>{InvalidContainerVectors};
}

void registerTypes(TypeRegistry& registry)
{
%s
}

} // namespace binjson2::selftest
''' % ('\n'.join(lines), '\n'.join(bad), '\n'.join(cont), '\n'.join(bad_cont), '\n'.join(reg))

    counts = (len(lines), len(bad), len(cont), len(bad_cont))
    return header, source, counts


def write_file(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)


def check_file(path, text):
    """True when `path` holds exactly `text` (as UTF-8/LF). Prints a unified diff when not.

    The comparison uses universal newlines, so a Windows checkout with core.autocrlf=true is
    not reported as stale; a missing file, a BOM or any other text difference is.
    """
    try:
        with open(path, 'r', encoding='utf-8', newline=None) as f:
            current = f.read()
    except FileNotFoundError:
        current = None
    if current == text:
        return True
    rel = os.path.relpath(path, ROOT)
    print('stale: %s' % rel)
    diff = list(difflib.unified_diff(
        (current or '').splitlines(keepends=True), text.splitlines(keepends=True),
        fromfile=rel + ' (on disk)', tofile=rel + ' (regenerated)'))
    sys.stdout.writelines(diff)
    if diff and not diff[-1].endswith('\n'):
        print()
    if current is None:
        print('(the file does not exist)')
    return False


def main(argv):
    check_only = '--check' in argv[1:]
    unknown = [a for a in argv[1:] if a != '--check']
    if unknown:
        print('usage: python tools/gen_selftest_cpp.py [--check]', file=sys.stderr)
        return 2

    header, source, (nv, ni, nc, nic) = build()
    counts = '%d values, %d invalid, %d containers, %d invalid containers' % (nv, ni, nc, nic)

    if check_only:
        ok = check_file(HEADER, header)
        ok = check_file(SOURCE, source) and ok
        if not ok:
            print('gen_selftest_cpp: tracked files are stale; run python tools/gen_selftest_cpp.py')
            return 1
        print('gen_selftest_cpp: up to date (%s)' % counts)
        return 0

    write_file(HEADER, header)
    write_file(SOURCE, source)
    print('wrote %s' % os.path.relpath(HEADER, ROOT))
    print('wrote %s' % os.path.relpath(SOURCE, ROOT))
    print('gen_selftest_cpp: %s' % counts)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
