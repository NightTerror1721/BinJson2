#!/usr/bin/env python3
"""BinJson 2 shared benchmark corpus generator (PERF-001, ADR 0017).

Writes spec/benchmarks/corpus.json: named documents whose bytes are produced by the
independent reference encoder in tools/bj2ref.py, written from spec/FORMAT.md. Neither the
C# nor the C++ implementation is used, so the benchmark input cannot be tuned to (or become
circular with) either one.

The corpus is a fixture, not a source of truth. It is deterministic: the generator uses only
integer arithmetic (a splitmix64 sequence) for its patterns, and `--check` regenerates the
whole file in memory and reports drift.

Usage:
    python tools/gen_bench.py            # write spec/benchmarks/corpus.json
    python tools/gen_bench.py --check    # verify the tracked file is current

Only the Python standard library is used.
"""
import difflib
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, '..'))
OUT = os.path.join(ROOT, 'spec', 'benchmarks', 'corpus.json')

sys.path.insert(0, HERE)
import bj2ref  # noqa: E402

MASK64 = (1 << 64) - 1
GOLDEN = 0x9E3779B97F4A7C15

# The three container documents use this kind, content version and (when present) HMAC key.
KIND = b'BENC'
CONTENT_VERSION = 1
KEY = bytes(range(32))

# The documents use the canonical writer with interning off. The benchmark harness can decode
# these trees and time an interned re-encode; keeping the fixture simple keeps the bytes stable.


# ---------------------------------------------------------------- deterministic pattern

class Rng:
    """splitmix64: a tiny deterministic generator, independent of Python's random module."""

    def __init__(self, seed):
        self._state = seed & MASK64

    def next_u64(self):
        self._state = (self._state + GOLDEN) & MASK64
        z = self._state
        z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & MASK64
        z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & MASK64
        return (z ^ (z >> 31)) & MASK64

    def below(self, n):
        return self.next_u64() % n

    def between(self, lo, hi):
        return lo + self.below(hi - lo + 1)


def signed64(u):
    return u - (1 << 64) if u >> 63 else u


# ---------------------------------------------------------------- numbers / strings

def numbers_value():
    """100,000 mixed integers and floats with a deterministic pattern."""
    rng = Rng(0x0B3E2C1D4F5A6978)
    boundaries = [0, 63, 64, 127, 128, 300, -1, -32, -33, -(1 << 63), (1 << 63) - 1,
                  1 << 63, (1 << 64) - 1]
    items = [['int', n] for n in boundaries]
    while len(items) < 100_000:
        pick = rng.below(10)
        if pick < 5:
            items.append(['int', rng.between(-2048, 2048)])
        elif pick < 7:
            items.append(['int', signed64(rng.next_u64())])
        elif pick < 8:
            items.append(['int', rng.next_u64()])
        elif pick < 9:
            items.append(['f32', rng.between(-1_000_000, 1_000_000) / 64.0])
        else:
            items.append(['f64', (rng.next_u64() / float(1 << 64)) * 4_000_000.0 - 2_000_000.0])
    return ['arr', items]


WORDS = ['stone', 'wood', 'iron', 'gold', 'plank', 'torch', 'rope', 'arrow', 'herb',
         'potion', 'shield', 'sword', 'ember', 'frost', 'rune', 'crate', 'barrel',
         'key', 'door', 'map', 'lantern', 'compass', 'scroll', 'gem', 'ore', 'hide',
         'feather', 'thread', 'salt', 'bread', 'water', 'flint', 'resin', 'bone',
         'nandu', 'japanese', 'emoji']


def random_text(rng, length):
    return ''.join(chr(97 + rng.below(26)) for _ in range(length))


def strings_value():
    """20,000 short/medium strings with repeats (string table and interning workload)."""
    rng = Rng(0x6C2A1F8D93B7E504)
    unicode_words = ['\u00f1and\u00fa', '\u65e5\u672c\u8a9e', '\U0001F600ok', 'caf\u00e9']
    items = []
    while len(items) < 20_000:
        pick = rng.below(10)
        if pick < 6:
            word = WORDS[rng.below(len(WORDS))]
            if rng.below(3) == 0:
                word = '%s-%d' % (word, rng.below(1000))
            items.append(['str', word])
        elif pick < 8:
            # 0..31 bytes: the FixStr range, including the empty string.
            items.append(['str', random_text(rng, rng.below(32))])
        elif pick < 9:
            # 32..64 bytes: the shortest tag-08 string through the default intern range.
            items.append(['str', random_text(rng, rng.between(32, 64))])
        else:
            # Longer strings, with a fixed sample of non-ASCII text.
            if rng.below(8) == 0:
                items.append(['str', unicode_words[rng.below(len(unicode_words))]])
            else:
                items.append(['str', random_text(rng, rng.between(65, 128))])
    return ['arr', items]


# ---------------------------------------------------------------- realistic save

def inventory_value(rng, count):
    items = []
    names = ['iron sword', 'health potion', 'torch', 'rope', 'ancient key', 'frost rune',
             'leather shield', 'salt bread', 'compass', 'silver ore']
    for i in range(count):
        items.append(['obj', [
            ('id', ['int', 1000 + i]),
            ('name', ['str', names[rng.below(len(names))]]),
            ('count', ['int', rng.below(64)]),
            ('weight', ['f32', rng.between(1, 400) / 8.0]),
        ]])
    return ['arr', items]


def history_value(large):
    """A block of `rec` (type 2) records; structured values so Deflate has something to do."""
    count = 56_000 if large else 90
    records = []
    time_ms = 1_000_000
    for i in range(count):
        time_ms += (i * 7) % 250
        records.append({
            'flags': i & 7,
            'kind': (i % 5) - 2,
            'level': 1 + (i % 500),
            'score': (i % 1000) * 10,
            'time_ms': time_ms,
        })
    return ['block', 2, records]


def notes_value(large):
    rng = Rng(0x3D7B9E1C5A8F2460)
    count = 2_400 if large else 8
    items = []
    for i in range(count):
        items.append(['str', '%s %s %d' % (WORDS[i % len(WORDS)], WORDS[(i * 7 + 3) % len(WORDS)], i)])
    return ['arr', items]


def save_value(large):
    rng = Rng(0x51A7E3B9C2D4F608 if large else 0x2F6D8C41B3A95E07)
    floats = [rng.between(-1_000_000, 1_000_000) / 128.0 for _ in range(20_000 if large else 128)]
    doubles = [rng.next_u64() / float(1 << 53) for _ in range(10_000 if large else 64)]
    thumbnail = bytes(rng.next_u64() & 0xFF for _ in range(160_000 if large else 192))
    extras = bytes.fromhex('deadbeef') + bytes(range(28))
    stats = ['obj', [
        ('flags', ['int', 5]),
        ('kind', ['int', -1]),
        ('level', ['int', 1]),
        ('score', ['int', 2500000]),
        ('time_ms', ['int', 61234]),
        ('kills', ['int', 812]),
        ('deaths', ['int', 43]),
    ]]
    profile = ['obj', [
        ('name', ['str', 'Marc']),
        ('locale', ['str', 'es-ES']),
        ('tags', ['arr', [['str', 'alpha'], ['str', 'beta'], ['str', '\u00f1']]]),
    ]]
    return ['obj', [
        ('format', ['int', 3]),
        ('name', ['str', 'save-large' if large else 'save-small']),
        ('level', ['str', 'eg-01']),
        ('seed', ['int', rng.next_u64()]),
        ('created', ['time', 1793440800000]),
        ('wallet', ['guid', '00112233-4455-6677-8899-aabbccddeeff']),
        ('stats', stats),
        ('profile', profile),
        ('position', ['struct', 1, {'x': 1.5, 'y': -2.0, 'z': 0.25}]),
        ('inventory', inventory_value(rng, 600 if large else 32)),
        ('history', history_value(large)),
        ('samples', ['tarr', 'float32', floats]),
        ('times', ['tarr', 'float64', doubles]),
        ('thumbnail', ['bin', thumbnail.hex()]),
        ('extras', ['ext', 40, extras.hex()]),
        ('notes', notes_value(large)),
    ]]


# ---------------------------------------------------------------- corpus

def registry_meta():
    return {str(k): {'name': name, 'fields': [{'name': f, 'type': t} for f, t in layout]}
            for k, (name, layout) in bj2ref.REGISTRY.items()}


def document(name, data, description, **extra):
    entry = {'name': name, 'description': description}
    entry.update(extra)
    entry['hex'] = data.hex()
    return entry


def build_corpus():
    if len(bj2ref.VALUES) != 55:
        raise SystemExit('ADR 0017 pins the values document to the 55 vectors; found %d'
                         % len(bj2ref.VALUES))
    values = bj2ref.encode_value(['arr', [v for _, _, v, _ in bj2ref.VALUES]])
    numbers = bj2ref.encode_value(numbers_value())
    strings = bj2ref.encode_value(strings_value())
    save_small = bj2ref.encode_value(save_value(False))
    save_large = bj2ref.encode_value(save_value(True))

    sections = [('save_small', 1, save_small), ('numbers', 1, numbers)]
    hmac_sections = bj2ref.container(bj2ref.sections_body(sections), KIND, CONTENT_VERSION,
                                     key=KEY, sections=True)

    docs = [
        document('values', values,
                 'The 55 spec/vectors/values.json values in one bare array (canonical writer defaults).',
                 registry=True),
        document('numbers', numbers, '100,000 mixed integers and floats, deterministic pattern.'),
        document('strings', strings, '20,000 short/medium strings with repeats, deterministic pattern.'),
        document('save_small', save_small,
                 'A realistic ~4 KB save object: strings, binary, guid, time, typed arrays, '
                 'pt3 (1), rec block (2), blob extension (40).',
                 registry=True),
        document('save_large', save_large,
                 'The save_small schema scaled to ~1 MiB with more records and strings.',
                 registry=True),
        document('container_plain', bj2ref.container(save_small, KIND, CONTENT_VERSION),
                 'Kind BENC, content version 1, no flags, body = save_small.',
                 registry=True, kind=KIND.decode('ascii'), contentVersion=CONTENT_VERSION),
        document('container_deflate', bj2ref.container(save_large, KIND, CONTENT_VERSION, deflate=True),
                 'Kind BENC, content version 1, Deflate, body = save_large.',
                 registry=True, kind=KIND.decode('ascii'), contentVersion=CONTENT_VERSION),
        document('container_hmac_sections', hmac_sections,
                 'Kind BENC, content version 1, HMAC + sections: save_small and numbers.',
                 registry=True, kind=KIND.decode('ascii'), contentVersion=CONTENT_VERSION,
                 hmacKey=KEY.hex(),
                 sections=[{'name': name, 'version': version} for name, version, _ in sections]),
    ]
    return {
        'format': 'BinJson 2 benchmark corpus',
        'formatVersion': 1,
        'generator': 'tools/gen_bench.py',
        'note': ('Generated from spec/FORMAT.md with the independent encoder tools/bj2ref.py. '
                 'Neither the C# nor the C++ implementation produced these bytes. '
                 'Documents marked registry=true use the vector registry (types 1/2/3/40).'),
        'registry': registry_meta(),
        'extensions': {str(k): v for k, v in bj2ref.EXTENSIONS.items()},
        'hmacKey': KEY.hex(),
        'documents': docs,
    }


def render(corpus):
    text = json.dumps(corpus, ensure_ascii=True, indent=1) + '\n'
    if not text.isascii() or '\r' in text:
        raise AssertionError('the corpus must be ASCII with LF line endings')
    return text


def sizes(corpus):
    rows = []
    for doc in corpus['documents']:
        rows.append((doc['name'], len(doc['hex']) // 2))
    return rows


def check_file(path, text, corpus):
    try:
        with open(path, 'r', encoding='utf-8', newline=None) as f:
            current = f.read()
    except FileNotFoundError:
        current = None
    if current == text:
        return True

    print('stale: %s' % os.path.relpath(path, ROOT))
    try:
        old = json.loads(current) if current is not None else None
    except ValueError as exc:
        print('  the tracked file is not valid JSON: %s' % exc)
        old = None
    if isinstance(old, dict) and isinstance(old.get('documents'), list):
        old_docs = {d.get('name'): d for d in old['documents'] if isinstance(d, dict)}
        new_docs = {d['name']: d for d in corpus['documents']}
        for name in [d['name'] for d in corpus['documents']]:
            if name not in old_docs:
                print('  missing document: %s' % name)
            elif old_docs[name].get('hex') != new_docs[name]['hex']:
                print('  different bytes: %s' % name)
            elif old_docs[name] != new_docs[name]:
                print('  different metadata: %s' % name)
        for name in sorted(set(old_docs) - set(new_docs)):
            print('  unexpected document: %s' % name)
        for key in ('format', 'formatVersion', 'generator', 'registry', 'extensions', 'hmacKey'):
            if old.get(key) != corpus.get(key):
                print('  different metadata: %s' % key)
    diff = list(difflib.unified_diff(
        (current or '').splitlines(keepends=True), text.splitlines(keepends=True),
        fromfile=os.path.relpath(path, ROOT) + ' (on disk)',
        tofile=os.path.relpath(path, ROOT) + ' (regenerated)', n=1))
    if diff:
        # A single document is one very long line; show only the first few changed lines.
        shown = 0
        for line in diff:
            if line.startswith(('---', '+++', '@@')) or shown < 6:
                sys.stdout.write(line if len(line) <= 200 else line[:200] + '...\n')
                if not line.startswith(('---', '+++', '@@')):
                    shown += 1
    if current is None:
        print('  (the file does not exist)')
    return False


def main(argv):
    check_only = '--check' in argv[1:]
    unknown = [a for a in argv[1:] if a != '--check']
    if unknown:
        print('usage: python tools/gen_bench.py [--check]', file=sys.stderr)
        return 2

    corpus = build_corpus()
    text = render(corpus)
    rows = sizes(corpus)
    total = sum(n for _, n in rows)

    if check_only:
        if not check_file(OUT, text, corpus):
            print('gen_bench: tracked corpus is stale; run python tools/gen_bench.py')
            return 1
        print('gen_bench: up to date (%d documents, %d bytes)' % (len(rows), total))
        for name, n in rows:
            print('  %-22s %9d bytes' % (name, n))
        return 0

    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)
    print('wrote %s: %d documents, %d bytes' % (os.path.relpath(OUT, ROOT), len(rows), total))
    for name, n in rows:
        print('  %-22s %9d bytes' % (name, n))
    print('  %-22s %9d bytes' % ('total', total))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
