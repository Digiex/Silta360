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
- **Characters.** Only what the console's own font draws. The plugin shows its texts through the system, with the
  system's fonts, so a character the font lacks would be an empty box.

## Characters the console can draw

From the character tables of the console's two fonts:

| | |
|---|---|
| Drawn | Western and Central European Latin, Greek, Cyrillic, and the usual punctuation (`“ ” ‘ ’ … – — € ™`) |
| Languages that fit | Bulgarian, Catalan, Croatian, Czech, Danish, Dutch, English, Estonian, Finnish, French, German, Greek, Hungarian, Icelandic, Italian, Norwegian, Polish, Portuguese, Russian, Serbian, Slovak, Slovenian, Spanish, Swedish, Ukrainian |
| Letters missing | Turkish `Ğ ğ İ`, Romanian `Ș ș Ț ț`, Latvian and Lithuanian letters with macrons and ogoneks |
| Not drawn at all | Arabic, Hebrew, Thai, Vietnamese |
| Not yet allowed | Japanese, Korean, Chinese |

The tables read were copies of the fonts that are older than the ones in a current console, and the console has
menus in Turkish, so its own fonts may have more. Japanese, Korean and Chinese are in the console's fonts; what is
not known is whether a text from the plugin gets them on a console set to another language, and Simplified Chinese
is in a font that only some consoles have. Until that is seen on a console, the checks refuse them. A development
build shows any text in a message box and a notification for this (`G TEXT` on its command port).

## The file the plugin reads

`tools/strings.py files DIR` writes one `silta360.<code>.txt` for each translation: UTF-8, a `Name=text` line for
each text, `#` for a comment. The plugin reads one file when it starts and when the language is changed; at most
24 KB.
