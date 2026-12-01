"""MoonX360 interface catalogs: validate src/ui/i18n/*.txt and generate src/ui/translations.h.

Catalog files are UTF-8, one entry per line: <id>\t<text>. The id is the first
8 hex digits of SHA-1 over the English text, so a changed English key gets a new
id and its old translations show up as orphans. Escapes: \\n newline, \\t tab,
\\\\ backslash. Lines starting with # are comments.

    python -I tools/i18n_catalog.py            generate the header, then validate
    python -I tools/i18n_catalog.py --check    validate; fail if the header is stale
    python -I tools/i18n_catalog.py --report   coverage, dead keys, unknown literals
    python -I tools/i18n_catalog.py --add "English text" [...]   append new keys

Validation (errors fail the build): duplicate ids or English text, orphan ids,
printf placeholders that differ from English (order and type), glyphs missing
from either Inter font, invalid escapes. A missing or empty translation is not an
error: the lookup returns the English text.
"""
import hashlib
import os
import re
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CAT_DIR = os.path.join(ROOT, 'src', 'ui', 'i18n')
HEADER = os.path.join(ROOT, 'src', 'ui', 'translations.h')
FONTS = [os.path.join(ROOT, 'assets', 'fonts', n) for n in ('Inter-Regular.ttf', 'Inter-SemiBold.ttf')]
# Column order = enum config_language - 1 (English is the key).
LANGS = [('es', 'Spanish (neutral)'), ('pt-BR', 'Brazilian Portuguese'), ('fr', 'French'),
         ('it', 'Italian'), ('de', 'German'), ('pl', 'Polish'), ('ru', 'Russian')]
PRINTF = re.compile(r'%(?:%|[-+#0]*(?:\d+|\*)?(?:\.(?:\d+|\*))?(?:hh|h|ll|l|L|z|j|t|I64|I32|I)?[diouxXeEfgGcspn])')


def key_id(english):
    return hashlib.sha1(english.encode('utf-8')).hexdigest()[:8]


def unescape(text, where):
    out = []
    i = 0
    while i < len(text):
        c = text[i]
        if c == '\\':
            if i + 1 >= len(text):
                raise ValueError(f'{where}: trailing backslash')
            n = text[i + 1]
            if n not in 'nt\\':
                raise ValueError(f'{where}: invalid escape \\{n}')
            out.append({'n': '\n', 't': '\t', '\\': '\\'}[n])
            i += 2
            continue
        out.append(c)
        i += 1
    return ''.join(out)


def escape(text):
    return text.replace('\\', '\\\\').replace('\n', '\\n').replace('\t', '\\t')


def read_catalog(path):
    entries, errors = [], []
    if not os.path.exists(path):
        return entries, errors
    with open(path, encoding='utf-8') as f:
        for n, line in enumerate(f, 1):
            line = line.rstrip('\r\n')
            if not line or line.startswith('#'):
                continue
            if '\t' not in line:
                errors.append(f'{os.path.basename(path)}:{n}: missing tab')
                continue
            ident, raw = line.split('\t', 1)
            try:
                entries.append((ident, unescape(raw, f'{os.path.basename(path)}:{n}'), n))
            except ValueError as e:
                errors.append(str(e))
    return entries, errors


def font_codepoints(path):
    """Minimal cmap reader (formats 4 and 12); no external dependency."""
    data = open(path, 'rb').read()
    num = struct.unpack('>H', data[4:6])[0]
    cmap = None
    for i in range(num):
        tag, _, off, _ = struct.unpack('>4sIII', data[12 + 16 * i:28 + 16 * i])
        if tag == b'cmap':
            cmap = off
    cps = set()
    count = struct.unpack('>H', data[cmap + 2:cmap + 4])[0]
    for i in range(count):
        pid, eid, off = struct.unpack('>HHI', data[cmap + 4 + 8 * i:cmap + 12 + 8 * i])
        t = cmap + off
        fmt = struct.unpack('>H', data[t:t + 2])[0]
        if fmt == 4:
            segx2 = struct.unpack('>H', data[t + 6:t + 8])[0]
            seg = segx2 // 2
            ends = struct.unpack(f'>{seg}H', data[t + 14:t + 14 + segx2])
            starts = struct.unpack(f'>{seg}H', data[t + 16 + segx2:t + 16 + 2 * segx2])
            deltas = struct.unpack(f'>{seg}h', data[t + 16 + 2 * segx2:t + 16 + 3 * segx2])
            ro_base = t + 16 + 3 * segx2
            ros = struct.unpack(f'>{seg}H', data[ro_base:ro_base + segx2])
            for s in range(seg):
                for cp in range(starts[s], ends[s] + 1):
                    if cp == 0xFFFF:
                        continue
                    if ros[s] == 0:
                        g = (cp + deltas[s]) & 0xFFFF
                    else:
                        addr = ro_base + 2 * s + ros[s] + 2 * (cp - starts[s])
                        g = struct.unpack('>H', data[addr:addr + 2])[0]
                        if g:
                            g = (g + deltas[s]) & 0xFFFF
                    if g:
                        cps.add(cp)
        elif fmt == 12:
            groups = struct.unpack('>I', data[t + 12:t + 16])[0]
            for gi in range(groups):
                a, b, g = struct.unpack('>III', data[t + 16 + 12 * gi:t + 28 + 12 * gi])
                for cp in range(a, b + 1):
                    if g + cp - a:
                        cps.add(cp)
    return cps


def load():
    errors, warnings = [], []
    en, e = read_catalog(os.path.join(CAT_DIR, 'en.txt'))
    errors += e
    english, seen_text = {}, {}
    for ident, text, n in en:
        if ident != key_id(text):
            errors.append(f'en.txt:{n}: id {ident} does not match the text (expected {key_id(text)})')
        if ident in english:
            errors.append(f'en.txt:{n}: duplicate id {ident}')
        if text in seen_text:
            errors.append(f'en.txt:{n}: duplicate English key {text!r}')
        english[ident] = text
        seen_text[text] = ident
    tables = {}
    for code, _ in LANGS:
        rows, e = read_catalog(os.path.join(CAT_DIR, f'{code}.txt'))
        errors += e
        table = {}
        for ident, text, n in rows:
            where = f'{code}.txt:{n}'
            if ident not in english:
                errors.append(f'{where}: orphan id {ident} (English key changed or removed)')
                continue
            if ident in table:
                errors.append(f'{where}: duplicate id {ident}')
                continue
            src = english[ident]
            if text and PRINTF.findall(text) != PRINTF.findall(src):
                errors.append(f'{where}: placeholders {PRINTF.findall(text)} differ from English '
                              f'{PRINTF.findall(src)} in {src[:60]!r}')
            if text and src.count('\n') != text.count('\n'):
                warnings.append(f'{where}: line breaks differ from English ({src[:50]!r})')
            table[ident] = text
        tables[code] = table
    return english, tables, errors, warnings


def check_glyphs(tables, english):
    errors = []
    sets = [(os.path.basename(p), font_codepoints(p)) for p in FONTS if os.path.exists(p)]
    for code, table in tables.items():
        for ident, text in table.items():
            for ch in set(text):
                if ch in '\n\t' or ch == ' ':
                    continue
                for name, cps in sets:
                    if ord(ch) not in cps:
                        errors.append(f'{code}: U+{ord(ch):04X} {ch!r} missing from {name} in {english[ident][:40]!r}')
    return errors


def c_string(text):
    out = ['"']
    prev = ''
    for b in text.encode('utf-8'):
        ch = chr(b)
        if b >= 0x80 or b < 0x20 and ch not in '\n\t':
            out.append('\\%03o' % b)
        elif ch == '\n':
            out.append('\\n')
        elif ch == '\t':
            out.append('\\t')
        elif ch == '"':
            out.append('\\"')
        elif ch == '\\':
            out.append('\\\\')
        elif ch == '?' and prev == '?':
            out.append('\\?')  # never form a trigraph
        else:
            out.append(ch)
        prev = ch
    out.append('"')
    return ''.join(out)


def render(english, tables):
    lines = ['/* GENERATED by tools/i18n_catalog.py from src/ui/i18n/*.txt. Do not edit. */',
             '/* English keys sorted by strcmp. Columns follow enum config_language - 1:',
             ' * ' + ', '.join(c for c, _ in LANGS) + '. A NULL column falls back to English. */',
             '#pragma once',
             f'#define UI_CATALOG_COLUMNS {len(LANGS)}',
             'struct ui_translation {const char *en; const char *tr[UI_CATALOG_COLUMNS];};',
             'static const struct ui_translation ui_translations[]={']
    for ident, text in sorted(english.items(), key=lambda kv: kv[1].encode('utf-8')):
        cols = []
        for code, _ in LANGS:
            t = tables[code].get(ident, '')
            cols.append(c_string(t) if t else '0')
        lines.append('    {' + c_string(text) + ',{' + ','.join(cols) + '}},')
    lines.append('};')
    return '\n'.join(lines) + '\n'


SOURCES = ('src', 'xdk/src')


def source_literals():
    lits = set()
    pat = re.compile(r'"((?:[^"\\\n]|\\.)*)"')
    for base in SOURCES:
        for dirpath, _, files in os.walk(os.path.join(ROOT, base)):
            for name in files:
                if not name.endswith(('.c', '.h', '.cpp')) or name == 'translations.h':
                    continue
                text = open(os.path.join(dirpath, name), encoding='utf-8', errors='replace').read()
                text = re.sub(r'//[^\n]*', '', text)
                # Adjacent literals ("a" "b") form one key: a part alone is never
                # looked up, so it must not count as a reference.
                for m in re.finditer(r'"(?:[^"\\\n]|\\.)*"(?:\s*"(?:[^"\\\n]|\\.)*")*', text):
                    parts = pat.findall(m.group(0))
                    try:
                        lits.add(''.join(bytes(p, 'utf-8').decode('unicode_escape').encode('latin-1').decode('utf-8') for p in parts))
                    except (UnicodeDecodeError, UnicodeEncodeError):
                        pass
    return lits


def add_keys(texts):
    path = os.path.join(CAT_DIR, 'en.txt')
    english, _, _, _ = load()
    known = set(english.values())
    with open(path, 'a', encoding='utf-8', newline='\n') as f:
        for t in texts:
            t = unescape(t, 'argument')
            if t not in known:
                f.write(f'{key_id(t)}\t{escape(t)}\n')
                known.add(t)
                print(f'{key_id(t)}\t{escape(t)}')


def main(argv):
    if argv[:1] == ['--add']:
        add_keys(argv[1:])
        return 0
    english, tables, errors, warnings = load()
    errors += check_glyphs(tables, english)
    text = render(english, tables)
    if '--check' in argv:
        current = open(HEADER, encoding='utf-8').read() if os.path.exists(HEADER) else ''
        if current != text:
            errors.append('src/ui/translations.h is stale: run python -I tools/i18n_catalog.py')
    elif not errors:
        with open(HEADER, 'w', encoding='utf-8', newline='\n') as f:
            f.write(text)
    if '--report' in argv:
        lits = source_literals()
        dead = [t for t in english.values() if t not in lits]
        print(f'keys: {len(english)}  referenced in source: {len(english) - len(dead)}  unreferenced: {len(dead)}')
        live = [i for i, t in english.items() if t in lits]
        for code, name in LANGS:
            have = sum(1 for i in live if tables[code].get(i))
            print(f'  {code:6} {name:22} {have}/{len(live)} live keys translated')
        if '--dead' in argv:
            for t in sorted(dead):
                print('  unreferenced:', escape(t)[:100])
        if '--missing' in argv:
            for code, _ in LANGS:
                for i in live:
                    if not tables[code].get(i):
                        print(f'  missing {code}: {i}\t{escape(english[i])}')
    for w in warnings:
        print('warning:', w)
    for e in errors:
        print('error:', e)
    print(f'{len(english)} keys, {len(errors)} errors, {len(warnings)} warnings')
    return 1 if errors else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
