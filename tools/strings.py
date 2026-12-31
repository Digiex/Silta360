#!/usr/bin/env python3
"""The plugin's texts, from strings/Plugin*.resx, and the checks of the app's, app/Strings/Strings*.resx.

    strings.py header OUT.h        English and the names, for the plugin's build
    strings.py files OUTDIR        silta360.<code>.txt for every translation, for the lang folder beside the plugin
    strings.py check               only the checks

Every translation is checked: its names exist in English, it keeps English's placeholders, it fits where the console
shows it, and it uses only characters the console's own fonts have (docs/TRANSLATING.md). The app's build makes its own
files of its texts; here they are only checked, against the page's room and the names the code asks for.
"""
import glob
import os
import re
import sys
import unicodedata
import xml.etree.ElementTree as ET

HERE = os.path.dirname(os.path.abspath(__file__))
SOURCE = os.path.join(HERE, '..', 'strings')
APP = os.path.join(HERE, '..', 'app')

# The most 16-bit units the console shows, by the kind of text, and how long each placeholder can get.
NOTIFICATION, BOX, BUTTON = 109, 255, 32
GAMERTAG, CODE, ROOM, ROOM_SHOWN, ROOM_BOX = 15, 5, 79, 14, 48
ARGUMENTS = {'Notify.PlayerConnectedLobby': GAMERTAG, 'Notify.PlayerConnected': GAMERTAG,
    'Notify.PlayerDisconnectedLobby': GAMERTAG, 'Notify.PlayerDisconnected': GAMERTAG, 'Notify.InRoom': ROOM,
    'Button.StayInRoom': ROOM_SHOWN, 'Box.PrivateRoom': ROOM_BOX, 'Text.PlayersLobby': GAMERTAG,
    'Button.JoinLobbies': 2, 'Box.MenuRoom': ROOM_BOX, 'Box.MenuLobby': 2}
# Lobby names travel as UTF-8 in 31 bytes; "a player" stands where a gamertag does.
BYTES = {'Text.PlayersLobby': 31, 'Text.MyLobby': 31}
UNITS = {'Text.APlayer': GAMERTAG}

# What the console's system fonts draw is in strings/font.chars, made from the fonts by tools/fontmap.py. A letter
# they lack can stand in strings/font.subst with what is shown in its place: a letter that looks the same. The
# language files get the replacement; the .resx keeps the right letter.
def read_map(code=''):
    # A language whose console draws with another font has a map of its own: font.<code>.chars.
    path = os.path.join(SOURCE, 'font.%s.chars' % code)
    if not code or not os.path.exists(path):
        path = os.path.join(SOURCE, 'font.%s.chars' % code.split('-')[0])
    if not code or not os.path.exists(path):
        path = os.path.join(SOURCE, 'font.chars')
    drawn = []
    for line in open(path, encoding='utf-8'):
        line = line.split('#')[0].strip()
        if line:
            ends = line.split('-')
            drawn.append((int(ends[0], 16), int(ends[-1], 16)))
    return drawn

def read_subst(drawn):
    subst = {}
    for line in open(os.path.join(SOURCE, 'font.subst'), encoding='utf-8'):
        line = line.split('#')[0].split()
        if len(line) >= 2:
            subst[chr(int(line[0], 16))] = ''.join(chr(int(c, 16)) for c in line[1:])
    for letter, shown in subst.items():
        if not all(has(drawn, c) for c in shown):
            sys.exit('strings: font.subst: U+%04X is replaced with something the fonts lack too' % ord(letter))
    return subst

def has(drawn, c):
    return any(a <= ord(c) <= b for a, b in drawn)

def replaced(text, subst):
    return ''.join(subst.get(c, c) for c in text)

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


def check(code, rows, english, drawn, subst):
    problems = []
    for name, text in rows.items():
        text = replaced(text, subst)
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
        missing = sorted(set(c for c in text if not has(drawn, c)))
        if missing:
            problems.append('%s: the console cannot draw %s' % (name, ' '.join('%s (U+%04X)' % (c, ord(c)) for c in missing)))
    return ['%s: %s' % (code, p) for p in problems]


# The room the app's page has, in letters of a usual width; a Chinese, Japanese or Korean character takes two. By the
# start of the name, the first that fits. Texts of the console's own message boxes and keyboard are Box and Button.
PAGE = [('Box.', 383), ('Button.', 32), ('Bridge.NotReached.Legend', 20), ('Bridge.', 28), ('Settings.Back', 26), ('Settings.Change', 20),
    ('Settings.Sub', 90), ('Settings.Frames', 90), ('Settings.On', 8), ('Settings.Off', 8), ('Settings.Automatic.', 49),
    ('Settings.Notifications.', 49), ('Settings.Slot.', 49), ('Settings.AddRelay.', 49), ('Settings.BuiltIn.', 20), ('Settings.Language.', 37), ('Settings.', 37),
    ('Notice.Lead', 180), ('Notice.SeenTitle', 40), ('Notice.Seen', 340), ('Notice.ListedTitle', 34), ('Notice.JoinsTitle', 34),
    ('Notice.Listed', 280), ('Notice.Joins', 280), ('Notice.GotIt', 20), ('Off.Text', 175), ('Off.Start', 24), ('Relays.', 25),
    ('Player.', 24), ('Game.', 27), ('List.PrivateRoom', 27), ('List.Empty', 250), ('Room.Lead', 90), ('Message.', 180), ('Load.', 175),
    ('Slot.', 180), ('Idle.Clock', 105), ('Idle.', 90), ('Lobby.', 90)]
FORMS = ('One', 'Two', 'Few', 'Many', 'Other')


def cells(text):
    return sum(2 if unicodedata.east_asian_width(c) in 'WF' else 1 for c in re.sub(r'\{\d\}', '', text) if not unicodedata.combining(c))


def model_of(name, english):
    """English's text for a name; a count can have forms that English has not."""
    if name not in english and name.rsplit('.', 1)[-1] in FORMS:
        return english.get(name.rsplit('.', 1)[0] + '.Other')
    return english.get(name)


def check_app():
    english = read(os.path.join(APP, 'Strings', 'Strings.resx'))
    subst = read_subst(read_map())
    code = ''
    for path in glob.glob(os.path.join(APP, '*', '*.cs')) + glob.glob(os.path.join(APP, 'Shared', '*.axaml')):
        code += open(path, encoding='utf-8').read()
    asked = set(re.findall(r'\{local:Text ([\w.]+)\}', code)) | set(re.findall(r'"([A-Z]\w+(?:\.[A-Z]\w+)+)"', code))
    groups = {name.split('.')[0] for name in english}
    problems = ['app: the code asks for %s, which is not in Strings.resx' % name for name in sorted(asked)
        if name.split('.')[0] in groups and name not in english and name + '.Other' not in english]
    problems += ['app: nothing asks for %s' % name for name in english if name != 'Language.Name' and name not in asked
        and not (name.rsplit('.', 1)[-1] in FORMS and name.rsplit('.', 1)[0] in asked)]
    # The settings list the languages by the names in Languages.cs, so that not every file is read for its own.
    listed = dict(re.findall(r'\("([\w-]+)", "([^"]+)"\)', open(os.path.join(APP, 'Shared', 'Languages.cs'), encoding='utf-8').read()))
    for path in sorted(glob.glob(os.path.join(APP, 'Strings', 'Strings*.resx'))):
        code = os.path.basename(path)[len('Strings.'):-len('.resx')].lower() or 'en'
        rows, drawn = read(path), read_map(code)
        if listed.get(code) != rows.get('Language.Name'):
            problems.append('app: %s: Languages.cs lists it as %s, its Language.Name is %s' % (code, listed.get(code), rows.get('Language.Name')))
        for name, text in rows.items():
            model, say = model_of(name, english), 'app: %s: %s: ' % (code, name)
            if model is None:
                problems.append(say + 'no such text in English')
                continue
            if sorted(re.findall(r'\{\d\}', text)) != sorted(re.findall(r'\{\d\}', model)):
                problems.append(say + 'its placeholders differ from English\'s')
            most = next((most for start, most in PAGE if name.startswith(start)), None)
            # The console counts characters, whatever their width.
            size = units(text) if name.startswith(('Box.', 'Button.')) else cells(text)
            if most and size > most:
                problems.append(say + '%d letters, %d fit' % (size, most))
            if name.startswith(('Box.', 'Button.')) or name == 'Settings.Slot':
                missing = sorted(set(c for c in replaced(text, subst) if not has(drawn, c)))
                if missing:
                    problems.append(say + 'the console cannot draw %s' % ' '.join('%s (U+%04X)' % (c, ord(c)) for c in missing))
    return problems


def load():
    english = read(os.path.join(SOURCE, 'Plugin.resx'))
    translations = {}
    for path in sorted(glob.glob(os.path.join(SOURCE, 'Plugin.*.resx'))):
        translations[os.path.basename(path)[len('Plugin.'):-len('.resx')].lower()] = read(path)
    drawn = read_map()
    subst = read_subst(drawn)
    problems = check('en', english, english, drawn, subst)
    for code, rows in translations.items():
        problems += check(code, rows, english, read_map(code), subst)
    return english, translations, problems, subst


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


def files(english, translations, folder, subst):
    os.makedirs(folder, exist_ok=True)
    for code, rows in translations.items():
        # A country's file has only what the country says differently: the language's is under it.
        merged = dict(translations.get(code.split('-')[0], {})) if '-' in code else {}
        merged.update(rows)
        with open(os.path.join(folder, 'silta360.%s.txt' % code), 'w', encoding='utf-8', newline='\n') as out:
            out.write('# Silta360 in %s. Made from strings/Plugin.%s.resx: change that, not this.\n' % (merged.get('Language.Name', code), code))
            for name in english:
                if name in merged and merged[name]:
                    out.write('%s=%s\n' % (name, replaced(merged[name], subst)))


def main():
    english, translations, problems, subst = load()
    if sys.argv[1:] == ['check']:
        problems += check_app()
    for problem in problems:
        print('strings: ' + problem, file=sys.stderr)
    if problems:
        return 1
    if len(sys.argv) == 3 and sys.argv[1] == 'header':
        header(english, sys.argv[2])
    elif len(sys.argv) == 3 and sys.argv[1] == 'files':
        files(english, translations, sys.argv[2], subst)
    elif sys.argv[1:] != ['check']:
        print(__doc__, file=sys.stderr)
        return 2
    return 0


if __name__ == '__main__':
    sys.exit(main())
