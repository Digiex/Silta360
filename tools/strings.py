#!/usr/bin/env python3
"""The plugin's texts, from strings/Plugin*.resx.

    strings.py header OUT.h        English and the names, for the plugin's build
    strings.py files OUTDIR        silta360.<code>.txt for every translation, for the lang folder beside the plugin
    strings.py check               only the checks

Every translation is checked: its names exist in English, it keeps English's placeholders, it fits where the console
shows it, and it uses only characters the console's own fonts have (docs/TRANSLATING.md).
"""
import glob
import os
import re
import sys
import xml.etree.ElementTree as ET

HERE = os.path.dirname(os.path.abspath(__file__))
SOURCE = os.path.join(HERE, '..', 'strings')

# The most 16-bit units the console shows, by the kind of text, and how long each placeholder can get.
NOTIFICATION, BOX, BUTTON = 109, 255, 32
GAMERTAG, CODE, ROOM, ROOM_SHOWN = 15, 5, 79, 14
ARGUMENTS = {'Notify.PlayerConnectedLobby': GAMERTAG, 'Notify.PlayerConnected': GAMERTAG,
    'Notify.PlayerDisconnectedLobby': GAMERTAG, 'Notify.PlayerDisconnected': GAMERTAG, 'Notify.InRoom': ROOM,
    'Button.StayInRoom': ROOM_SHOWN, 'Box.PrivateRoom': ROOM_SHOWN, 'Text.PlayersLobby': GAMERTAG}
# Lobby names travel as UTF-8 in 31 bytes; "a player" stands where a gamertag does.
BYTES = {'Text.PlayersLobby': 31, 'Text.MyLobby': 31}
UNITS = {'Text.APlayer': GAMERTAG}

# What the console's system font draws (docs/TRANSLATING.md): inclusive ranges, from the font's character table.
# Western and Central European Latin, Greek, Cyrillic and common punctuation. Not yet here: Japanese, Korean and
# Chinese, which the console has in other fonts, until it is seen on a console that a text from the plugin gets them.
DRAWN = [(0x20, 0x7E), (0xA0, 0xFF), (0x102, 0x107), (0x10C, 0x111), (0x118, 0x11B), (0x131, 0x131), (0x139, 0x13A),
    (0x13D, 0x13E), (0x141, 0x144), (0x147, 0x148), (0x150, 0x155), (0x158, 0x15B), (0x15E, 0x165), (0x16E, 0x171),
    (0x178, 0x17E), (0x384, 0x386), (0x388, 0x38A), (0x38C, 0x38C), (0x38E, 0x3A1), (0x3A3, 0x3CE), (0x401, 0x40C),
    (0x40E, 0x44F), (0x451, 0x45C), (0x45E, 0x45F), (0x490, 0x491), (0x2013, 0x2015), (0x2018, 0x201A),
    (0x201C, 0x201E), (0x2020, 0x2022), (0x2026, 0x2026), (0x2030, 0x2030), (0x2039, 0x203A), (0x20AC, 0x20AC),
    (0x2122, 0x2122)]

def read(path):
    rows = {}
    for data in ET.parse(path).getroot().iter('data'):
        rows[data.get('name')] = data.findtext('value') or ''
    return rows


def units(text):
    return len(text.encode('utf-16-be')) // 2


def limit(name):
    if name in UNITS:
        return UNITS[name]
    return {'Notify': NOTIFICATION, 'Box': BOX, 'Button': BUTTON}.get(name.split('.')[0])


def check(code, rows, english, drawn):
    problems = []
    for name, text in rows.items():
        if name not in english:
            problems.append('%s: no such text in English' % name)
            continue
        if sorted(re.findall(r'\{\d\}', text)) != sorted(re.findall(r'\{\d\}', english[name])):
            problems.append('%s: its placeholders differ from English\'s' % name)
        longest = units(re.sub(r'\{\d\}', '', text)) + ARGUMENTS.get(name, CODE) * len(re.findall(r'\{\d\}', text))
        most = limit(name)
        if most and longest > most:
            problems.append('%s: %d characters at its longest, %d fit' % (name, longest, most))
        if name in BYTES:
            size = len(re.sub(r'\{\d\}', '', text).encode('utf-8')) + ARGUMENTS.get(name, 0)
            if size > BYTES[name]:
                problems.append('%s: %d bytes at its longest, %d fit' % (name, size, BYTES[name]))
        if '\n' in text or '\r' in text:
            problems.append('%s: a line break' % name)
        if name.startswith('Language.'):
            continue
        missing = sorted(set(c for c in text if not any(a <= ord(c) <= b for a, b in drawn)))
        if missing:
            problems.append('%s: the console cannot draw %s' % (name, ' '.join('%s (U+%04X)' % (c, ord(c)) for c in missing)))
    return ['%s: %s' % (code, p) for p in problems]


def load():
    english = read(os.path.join(SOURCE, 'Plugin.resx'))
    translations = {}
    for path in sorted(glob.glob(os.path.join(SOURCE, 'Plugin.*.resx'))):
        translations[os.path.basename(path)[len('Plugin.'):-len('.resx')].lower()] = read(path)
    problems = check('en', english, english, DRAWN)
    for code, rows in translations.items():
        problems += check(code, rows, english, DRAWN)
    return english, translations, problems


def c_string(text):
    out = ''
    for byte in text.encode('utf-8'):
        out += chr(byte) if 0x20 <= byte < 0x7F and chr(byte) not in '"\\?' else '\\%03o' % byte
    return '"%s"' % out


def header(english, path):
    names = [n for n in english if not n.startswith('Language.')]
    lines = ['// Made by tools/strings.py from strings/Plugin.resx. Not for editing.', '#pragma once', '', 'enum {']
    lines += ['\tSTR_%s,' % n.replace('.', '_') for n in names] + ['\tSTR_COUNT', '};', '', '#ifdef STRINGS_TABLES']
    lines += ['static const char *const STRINGS_NAMES[STR_COUNT] = {'] + ['\t"%s",' % n for n in names] + ['};']
    lines += ['static const char *const STRINGS_ENGLISH[STR_COUNT] = {'] + ['\t%s,' % c_string(english[n]) for n in names]
    lines += ['};', '#endif', '']
    text = '\n'.join(lines)
    if not os.path.exists(path) or open(path, encoding='utf-8').read() != text:
        with open(path, 'w', encoding='utf-8', newline='\n') as out:
            out.write(text)


def files(english, translations, folder):
    os.makedirs(folder, exist_ok=True)
    for code, rows in translations.items():
        # A country's file has only what the country says differently: the language's is under it.
        merged = dict(translations.get(code.split('-')[0], {})) if '-' in code else {}
        merged.update(rows)
        with open(os.path.join(folder, 'silta360.%s.txt' % code), 'w', encoding='utf-8', newline='\n') as out:
            out.write('# Silta360 in %s. Made from strings/Plugin.%s.resx: change that, not this.\n' % (merged.get('Language.Name', code), code))
            for name in english:
                if name in merged and merged[name]:
                    out.write('%s=%s\n' % (name, merged[name]))


def main():
    english, translations, problems = load()
    for problem in problems:
        print('strings: ' + problem, file=sys.stderr)
    if problems:
        return 1
    if len(sys.argv) == 3 and sys.argv[1] == 'header':
        header(english, sys.argv[2])
    elif len(sys.argv) == 3 and sys.argv[1] == 'files':
        files(english, translations, sys.argv[2])
    elif sys.argv[1:] != ['check']:
        print(__doc__, file=sys.stderr)
        return 2
    return 0


if __name__ == '__main__':
    sys.exit(main())
