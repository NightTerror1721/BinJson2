#!/usr/bin/env python3
"""Generates CSharp/BinJson2/Runtime/Diagnostics/BJSelfTestVectors.cs from spec/vectors (standard library only).

The canonical text (see BJCanonical.cs) is:
  null | true | false | i:<decimal> | f:<4 LE bytes hex> | d:<8 LE bytes hex> | s:<utf-8 hex> | b:<hex>
  g:<guid D form> | t:<ms> | [v,v,...] | {<key utf-8 hex>=v,...}
  ta:<element type>[e,e,...] (elements as above: true/false, i:, f:, d:, s:, g:)
  st:<id>:<hex> | bl:<id>:<record size>:<count>:<hex> | ex:<id>:<hex>   (registered types, raw)
Run:  python3 tools/gen_selftest.py
"""
import json
import os
import struct
import sys
import uuid

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bj2ref  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, '..'))
LIB = os.path.join(ROOT, 'CSharp', 'BinJson2')
VECTORS = os.path.join(ROOT, 'spec', 'vectors')
OUT = os.path.join(LIB, 'Runtime', 'Diagnostics', 'BJSelfTestVectors.cs')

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


FIELD_CS = {'int8': 'Int8', 'uint8': 'UInt8', 'int16': 'Int16', 'uint16': 'UInt16', 'int32': 'Int32', 'uint32': 'UInt32',
            'int64': 'Int64', 'uint64': 'UInt64', 'float32': 'Float32', 'float64': 'Float64', 'bool8': 'Bool8'}


def container_summary(v):
    """kind|contentVersion|flags|body, where body is the canonical value or name:version=value;... for sections."""
    kind = v['kind'].encode('latin-1').hex()
    if 'sections' in v:
        body = ';'.join('%s:%d=%s' % (s['name'], s['version'], canon(s['value'])) for s in v['sections'])
    else:
        body = canon(v['value'])
    return '%s|%d|%d|%s' % (kind, v['contentVersion'], v['flags'], body)


def cs(s):
    return '"' + s.replace('\\', '\\\\').replace('"', '\\"') + '"'


def main():
    values = json.load(open(os.path.join(VECTORS, 'values.json'), encoding='utf-8'))['vectors']
    invalid = json.load(open(os.path.join(VECTORS, 'invalid.json'), encoding='utf-8'))['vectors']

    lines = []
    for v in values:
        intern = 'true' if v['options'].get('intern') else 'false'
        text = canon(v['value'])
        lines.append('            new ValueVector(%s, %s, %s, %s),' % (cs(v['name']), cs(v['hex']), cs(text), intern))

    bad = []
    for v in invalid:
        if v['root'] != 'value':
            continue
        lim = v.get('limits', {})
        bad.append('            new InvalidVector(%s, %s, BJErrorCode.%s, BJLimitKind.%s, %d, %d, %d, %s),' % (
            cs(v['name']), cs(v['hex']), v['error'], v.get('limit', 'None'),
            lim.get('maxDepth', 0), lim.get('maxStringBytes', -1), lim.get('maxContainerCount', -1),
            'true' if v.get('registry') else 'false'))

    reg = []
    for tid, (name, layout) in sorted(bj2ref.REGISTRY.items()):
        fields = ', '.join('(%s, BJFieldType.%s)' % (cs(f), FIELD_CS[t]) for f, t in layout)
        reg.append('            types.RegisterStruct(%d, %s, BJStructLayout.Create(%s));' % (tid, cs(name), fields))
    for tid, name in sorted(bj2ref.EXTENSIONS.items()):
        reg.append('            types.RegisterExtension(%d, %s);' % (tid, cs(name)))

    containers = json.load(open(os.path.join(VECTORS, 'containers.json'), encoding='utf-8'))['vectors']
    cont = []
    for v in containers:
        cont.append('            new ContainerVector(%s, %s, %s, %s),' % (
            cs(v['name']), cs(v['hex']), cs(v.get('hmacKey', '')), cs(container_summary(v))))
    bad_cont = []
    for v in invalid:
        if v['root'] != 'container':
            continue
        preset = v.get('limits', {}).get('preset', '')
        bad_cont.append('            new InvalidContainerVector(%s, %s, BJErrorCode.%s, BJLimitKind.%s, %s, %s, %s),' % (
            cs(v['name']), cs(v['hex']), v['error'], v.get('limit', 'None'), cs(v.get('hmacKey', '')),
            cs(v.get('expectKind', '')), cs(preset)))

    src = '''#nullable enable

// <auto-generated>
// Generated by tools/gen_selftest.py from spec/vectors. Do not edit by hand.
// </auto-generated>

namespace BinJson2
{
    internal static class BJSelfTestVectors
    {
        internal readonly struct ValueVector
        {
            public ValueVector(string name, string hex, string canonical, bool intern)
            {
                Name = name;
                Hex = hex;
                Canonical = canonical;
                Intern = intern;
            }

            public readonly string Name;
            public readonly string Hex;
            /// <summary>Canonical text (BJCanonical).</summary>
            public readonly string Canonical;
            public readonly bool Intern;
        }

        internal readonly struct InvalidVector
        {
            public InvalidVector(string name, string hex, BJErrorCode error, BJLimitKind limit, int maxDepth, int maxStringBytes, int maxContainerCount, bool registry)
            {
                Registry = registry;
                Name = name;
                Hex = hex;
                Error = error;
                Limit = limit;
                MaxDepth = maxDepth;
                MaxStringBytes = maxStringBytes;
                MaxContainerCount = maxContainerCount;
            }

            public readonly string Name;
            public readonly string Hex;
            public readonly BJErrorCode Error;
            public readonly BJLimitKind Limit;
            public readonly int MaxDepth;           // 0 = preset value
            public readonly int MaxStringBytes;     // -1 = preset value
            public readonly int MaxContainerCount;  // -1 = preset value
            public readonly bool Registry;          // read with the vector registry
        }

        internal readonly struct ContainerVector
        {
            public ContainerVector(string name, string hex, string keyHex, string summary)
            {
                Name = name;
                Hex = hex;
                KeyHex = keyHex;
                Summary = summary;
            }

            public readonly string Name;
            public readonly string Hex;
            public readonly string KeyHex;   // "" = no HMAC
            /// <summary>kind hex|content version|flags|canonical body, or name:version=value;… for sections.</summary>
            public readonly string Summary;
        }

        internal readonly struct InvalidContainerVector
        {
            public InvalidContainerVector(string name, string hex, BJErrorCode error, BJLimitKind limit, string keyHex, string expectKind, string preset)
            {
                Name = name;
                Hex = hex;
                Error = error;
                Limit = limit;
                KeyHex = keyHex;
                ExpectKind = expectKind;
                Preset = preset;
            }

            public readonly string Name;
            public readonly string Hex;
            public readonly BJErrorCode Error;
            public readonly BJLimitKind Limit;
            public readonly string KeyHex;      // "" = no key
            public readonly string ExpectKind;  // "" = any kind
            public readonly string Preset;      // "" = Default, else "Save"
        }

        /// <summary>The registry of the vectors (structs without a C# type, raw extensions). Built on each call.</summary>
        internal static BJTypeRegistry Registry()
        {
            var types = new BJTypeRegistry();
%s
            return types.Seal();
        }

        // Built on each call (no static state to initialize).
        internal static ValueVector[] Values() => new[]
        {
%s
        };

        internal static InvalidVector[] Invalid() => new[]
        {
%s
        };

        internal static ContainerVector[] Containers() => new[]
        {
%s
        };

        internal static InvalidContainerVector[] InvalidContainers() => new[]
        {
%s
        };
    }
}
''' % ('\n'.join(reg), '\n'.join(lines), '\n'.join(bad), '\n'.join(cont), '\n'.join(bad_cont))
    with open(OUT, 'w', encoding='utf-8', newline='\n') as f:
        f.write(src)
    print('wrote %s: %d values, %d invalid, %d containers, %d invalid containers' % (OUT, len(lines), len(bad), len(cont), len(bad_cont)))


if __name__ == '__main__':
    sys.exit(main())
