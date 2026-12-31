# Translating

Silta360 has three sets of texts, each with English and a file per language:

| | English | A translation | Checked by |
|---|---|---|---|
| The console plugin | [`strings/Plugin.resx`](../strings) | `strings/Plugin.<code>.resx` | `python3 tools/strings.py check` |
| The app, also as a Silverdash360 plugin | [`app/Strings/Strings.resx`](../app/Strings) | `app/Strings/Strings.<code>.resx` | the same |
| The website | [`site/index.html`](../site/index.html) | `site/strings/<code>.json` | `python3 tools/site.py check` |

They are in Bulgarian, Catalan, Chinese (Simplified and Traditional), Croatian, Czech, Danish, Dutch, Estonian,
Finnish, French, German, Greek, Hungarian, Icelandic, Italian, Japanese, Korean, Norwegian, Polish, Portuguese
(Portugal, and Brazil where it differs), Romanian, Russian, Serbian in Latin letters, Slovak, Slovenian, Spanish,
Swedish and Turkish. **They were made by machine translation, so they want a native speaker's eye**: corrections are very
welcome. Use the same word for the same thing (lobby, room, host, relay) in all three.

## The plugin

The plugin's texts for the player are the notifications, the notice, the questions over a game and their buttons:
34 texts. English is built into the plugin. Every other language is a file beside it,
`lang\silta360.<code>.txt`, so a translation can be added or corrected without a new plugin.

## Which language is shown

1. The language picked in the app's settings, kept as `lang=<code>` in `silta360.ini`.
2. Otherwise the console's, chosen as the console's own apps choose:
   - the country's language, for Sweden and Norway and for the countries whose language the console has no menus
     in (Denmark, Finland, Greece, Hungary, Slovakia, the Czech Republic);
   - then the menus' language with the country, such as `pt-br`;
   - then the language alone, `pt`.
3. English, when there is no file for any of them.

The app makes the same choice for its page, from the same setting and the same tables (`app/Shared/Languages.cs`).
The console has no Bulgarian, Catalan, Croatian, Estonian, Icelandic, Romanian, Serbian or Slovenian to choose, so those
are shown only when picked. The settings list the languages whose files are installed, each by its own name; the two
kinds of Chinese are listed only on a console set to that one, whose own font is the only one with all its characters.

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

## The app

`Strings.resx` is English, built into the app. A translation is made and named as the plugin's is, and the build puts it
beside the app as `Strings.<code>.resources`. The way of it is Silverdash360's. Besides what is said above:

- **Room.** The page is a television's, and does not grow. The checks count letters, a Chinese, Japanese or Korean one
  as two. To see the page in a language, build the app and draw it on the PC with the ADK's `adk360-preview`:
  `SILTA_LANG=de adk360-preview app/Silta360.App --view Previews.Settings` (the others are in `Previews.cs`).
- **The guide.** Its steps (`Guide.` texts other than `Guide.Open` and `Guide.Sub`) go with pictures of the console's screens in
  English, and stay in English with them. The website has the same steps translated, beside the same pictures.
- **Characters.** The page has fonts of its own, but `Box.` and `Button.` texts, and `Settings.Slot`, are shown by the console: the
  plugin's rules for characters hold for them, and a message box shows 383 characters. The letters of `font.subst` are replaced when
  they are shown.
- **Counts.** A text for a count has the forms its language needs, after CLDR: `.One` and `.Other` in most; `.One`, `.Few` and
  `.Other` in Croatian, Czech, Romanian, Serbian and Slovak; `.One`, `.Few`, `.Many` and `.Other` in Polish and Russian; `.One`, `.Two`, `.Few`
  and `.Other` in Slovenian; `.Other` alone in Chinese, Japanese, Korean and Turkish.

A new language needs a line in the list of names in `Languages.cs`, which the settings show and the checks compare with
`Language.Name`. It needs no other change in the code, unless it is one the console can be set to and `Languages.cs` and
`src/texts.c` do not know, or has other forms for counts (`Strings.cs`). The standalone app shows Chinese, Japanese and Korean with fonts it
takes from a Silverdash360 checkout when it is built ([BUILDING.md](BUILDING.md)).

## The website

`site/index.html` is the English page and the model for the rest. `tools/site.py build` makes the site that is published:
English at its root and every other language in a folder, `fi/`, with a menu of the languages and the links search
engines read. Only the English page is in the repository; the website's workflow makes the others. The English page sends
a visitor on to the page in their browser's language, or in the one they last picked in the menu (`site/language.js`).

1. `python3 tools/site.py english > site/strings/<code>.json`
2. Translate the texts. `language` is the language's name for itself, for the menu.
3. Keep tags and `{0}` as they are; a count's forms are written in lower case (`w.players.few`).
4. `python3 tools/site.py check`. To look at it: `python3 tools/site.py build out/site`, then
   `python3 -m http.server -d out/site`.

A new English text in `index.html` gets a mark, `data-t=KEY`, or `data-t-NAME=KEY` for the attribute `NAME`. The texts
that `page.js` shows are in the block of words at the end of the page. The picture guide (`guide.` texts) names the buttons of
the plugin's notice, so those names are the plugin's own `Button.GotIt` and `Button.TurnOff` in that language. Until a language
has the new text, its page has it in English; the check lists those. When the meaning of an English text changes,
give it a new key, or its old translations stay.

## The file the plugin reads

`tools/strings.py files DIR` writes one `silta360.<code>.txt` for each translation: UTF-8, a `Name=text` line for
each text, `#` for a comment. The plugin reads one file when it starts and when the language is changed; at most
24 KB.
