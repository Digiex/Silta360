# Translating

The plugin's texts for the player are the notifications, the notice, the questions over a game and their buttons:
34 texts. English is built into the plugin. Every other language is a file beside it,
`lang\silta360.<code>.txt`, so a translation can be added or corrected without a new plugin.

The app's own pages are translated separately, in the app.

## Which language is shown

1. The language picked in an app, kept as `lang=<code>` in `silta360.ini`.
2. Otherwise the console's, chosen as the console's own apps choose:
   - the country's language, for Sweden and Norway and for the countries whose language the console has no menus
     in (Denmark, Finland, Greece, Hungary, Slovakia, the Czech Republic);
   - then the menus' language with the country, such as `pt-br`;
   - then the language alone, `pt`.
3. English, when there is no file for any of them.

A text a file lacks is shown in English, so a translation can be done a part at a time.

## Making a translation

The texts are in [`strings`](../strings). `Plugin.resx` is English; a translation is a copy named for its language.

1. Copy `Plugin.resx` to `Plugin.<code>.resx`, such as `Plugin.de.resx`. The code is the language's in lower case:
   `de`, `pt-br`, `zh-hant`.
2. Translate each `<value>` and leave the `name`s as they are. Each text's `<comment>` says where it shows.
3. Keep the placeholders. `{0}` stands for a gamertag, a lobby's code or a room's name, and may be moved to where
   the language wants it.
4. `Language.Name` is the language's name for itself, as a language list shows it: `suomi`, `Deutsch`.
5. Run the checks, then build; the files land in `out/lang`:

```sh
python3 tools/strings.py check
```

A country's file (`Plugin.es-es.resx`) needs only what that country says differently; the rest comes from the
language's (`Plugin.es.resx`).

## What the checks hold a translation to

- **Length.** The console cuts what does not fit: a notification holds 109 characters with its longest gamertag
  or code, a message box 255, a button 32. A suggested lobby name is 31 bytes, since other players are sent it.
- **Placeholders.** The same ones as in English. The plugin also checks this when it reads a file, and shows
  English for a text that fails.
- **Characters.** Only what the console's own fonts draw (below). The plugin shows its texts through the system, with the
  system's fonts, so a character the font lacks would be an empty box.

## Characters the console can draw

[`strings/font.chars`](../strings/font.chars) lists them, and the checks hold every translation to it. The list is
read from the console's own font files with `tools/fontmap.py FONT [PATCH]`; the fonts are not in this repository.
A font file keeps its character table in an ordinary compressed block, so reading it takes nothing but the file.

The console draws its texts with one font for nearly every language, the one that also has Japanese and Korean,
with a small patch file laid over it; only a console set to Chinese uses another. `font.chars` is that font and its
patch as a console with system software 2.0.17559 has them. The list was also checked on the console itself: a
development build showed 49,560 characters in the system's message box, and which ones came out as an empty box
agreed with the file.

| | |
|---|---|
| Drawn | Western and Central European Latin, Turkish, Greek, Russian and Bulgarian Cyrillic, the usual punctuation (`“ ” „ ‘ ’ … – — € ™`), Japanese, Korean |
| Languages that fit | Bulgarian, Catalan, Croatian, Czech, Danish, Dutch, English, Estonian, Finnish, French, German, Greek, Hungarian, Icelandic, Italian, Japanese, Korean, Norwegian, Polish, Portuguese, Romanian, Russian, Serbian in Latin letters, Slovak, Slovenian, Spanish, Swedish, Turkish |
| Letters missing | Latvian and Lithuanian letters with macrons and ogoneks; the Cyrillic letters of Ukrainian (`Ґ Є І Ї`), Belarusian, Serbian and Macedonian; Vietnamese |
| Not drawn at all | Arabic, Hebrew, Thai |

Chinese has lists of its own, since a console set to Chinese draws with a Chinese font and any other console
lacks most of its characters: `font.zh-hant.chars` (Traditional, 5,717 Chinese characters) and
`font.zh-hans.chars` (Simplified, 6,764). The plugin shows a Chinese translation only on a console set to that
Chinese. The Simplified font comes with a system update onto the console's storage; a console set to Simplified
Chinese without it draws with the main font, which has only half of those characters.

A language with a list of its own, `font.<code>.chars`, is checked against that instead of the main one.

### A similar letter for a missing one

[`strings/font.subst`](../strings/font.subst) names letters the fonts lack and what is shown in their place. It is
for letters a reader would hardly tell apart: Romanian `Ș ș Ț ț` are shown with a cedilla (`Ş ş Ţ ţ`), Dutch `ĳ` as
`ij`, Catalan `ŀ` as `l·`. The `.resx` keeps the right letter; the replacement is made when the language files are written, so a later
map that has the letter needs only the line taken out. A replacement that changes how a word reads is not in the
file; that is for a speaker of the language to decide.

## The file the plugin reads

`tools/strings.py files DIR` writes one `silta360.<code>.txt` for each translation: UTF-8, a `Name=text` line for
each text, `#` for a comment. The plugin reads one file when it starts and when the language is changed; at most
24 KB.
