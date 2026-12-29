#!/usr/bin/env python3
"""The website in every language, from site/index.html and site/strings/<code>.json.

    site.py build OUTDIR       the site to publish: English at the root, each translation in a folder named for its code
    site.py check              only the checks
    site.py english            the English texts, as a file to translate

site/index.html is the English page and the model for the others. What is translated in it is marked: data-t=KEY for
what is inside an element, data-t-NAME=KEY for its attribute NAME, and every text of the block of words that page.js
shows ("w." and its name). The marks are left out of what is published. SILTA_VERSION in it is published as the version in
src/update.h, which is how the download links name a release's files. docs/TRANSLATING.md has the rest.
"""
import glob
import json
import os
import re
import shutil
import sys
import unicodedata

HERE = os.path.dirname(os.path.abspath(__file__))
SITE = os.path.join(HERE, '..', 'site')
ADDRESS = 'https://digiex.github.io/Silta360/'
# The codes that a page's lang attribute writes in another way than the file's name.
TAGS = {'pt-br': 'pt-BR', 'sr': 'sr-Latn', 'zh-hans': 'zh-Hans', 'zh-hant': 'zh-Hant'}
FORMS = ('one', 'two', 'few', 'many', 'other')

MARKED = re.compile(r'<([a-z]\w*)((?:\s[^<>]*?)?) data-t=([\w.]+)>(.*?)</\1>', re.S)
MARKED_ATTRIBUTE = re.compile(r' ([\w:-]+)=("[^"]*"|[^\s">]+) data-t-\1=([\w.]+)')
WORDS = re.compile(r'(<script type=application/json id=words>)(.*?)(</script>)', re.S)
LANGUAGES = '<!-- languages -->'


def english(page):
    texts = {}

    def take(key, text):
        if texts.setdefault(key, text) != text:
            sys.exit('site: %s stands for two different texts in index.html' % key)

    for found in MARKED_ATTRIBUTE.finditer(page):
        take(found[3], found[2].strip('"'))
    for found in MARKED.finditer(page):
        take(found[3], found[4])
    marks = len(re.findall(r' data-t(?:-[\w:-]+)?=', page))
    if marks != len(MARKED.findall(page)) + len(MARKED_ATTRIBUTE.findall(page)):
        sys.exit('site: a data-t mark in index.html is not where this program finds it')
    for name, text in json.loads(WORDS.search(page)[2]).items():
        if name != 'copy':  # the same as the button's own text, game.copy
            take('w.' + name, text)
    return texts


def check(texts, base):
    """What is wrong with a language's texts, by key."""
    problems = {} if texts.get('language') else {'language': 'missing'}
    for key, text in texts.items():
        if key == 'language':
            continue
        model = base.get(key)
        if model is None and key.rsplit('.', 1)[-1] in FORMS:
            model = base.get(key.rsplit('.', 1)[0] + '.other')
        if model is None:
            problems[key] = 'no such text in English'
        elif sorted(re.findall(r'<[^>]*>', text)) != sorted(re.findall(r'<[^>]*>', model)):
            problems[key] = 'its tags differ from English\'s'
        elif sorted(re.findall(r'\{\d\}', text)) != sorted(re.findall(r'\{\d\}', model)):
            problems[key] = 'its placeholders differ from English\'s'
        elif re.search(r'&(?!\w+;)|"', re.sub(r'<[^>]*>', '', text)):
            problems[key] = 'an & or a straight quotation mark'
    return problems


def load():
    page = open(os.path.join(SITE, 'index.html'), encoding='utf-8').read()
    base, languages, problems, missing = english(page), {}, [], []
    for path in sorted(glob.glob(os.path.join(SITE, 'strings', '*.json'))):
        code = os.path.basename(path)[:-len('.json')]
        texts = json.load(open(path, encoding='utf-8'))
        wrong = check(texts, base)
        problems += ['%s: %s: %s' % (code, key, problem) for key, problem in wrong.items()]
        languages[code] = {key: text for key, text in texts.items() if key not in wrong}
    for code, texts in languages.items():
        # A country's file has only what the country says differently.
        if '-' in code and code.split('-')[0] in languages:
            texts = {**languages[code.split('-')[0]], **texts}
        # What it lacks is in English; a count without a form for one is a language without that form.
        lacks = [key for key in base if key not in texts and not (key.endswith('.one') and key[:-3] + 'other' in texts)]
        missing += ['%s: %s: not translated' % (code, key) for key in lacks]
        languages[code] = {'language': code, **{key: base[key] for key in lacks}, **texts}
    languages['en'] = {'language': 'English', **base}
    return page, languages, problems, missing


def tag(code):
    return TAGS.get(code, code)


def address(code):
    return ADDRESS if code == 'en' else ADDRESS + code + '/'


def version():
    """The version the download links are for: the one the source says it is."""
    source = open(os.path.join(HERE, '..', 'src', 'update.h'), encoding='utf-8').read()
    return re.search(r'#define SILTA_VERSION "(\d+\.\d+\.\d+)"', source)[1]


def make(page, code, languages):
    texts, up = languages[code], '' if code == 'en' else '../'
    order = sorted(languages, key=lambda c: (c != 'en', unicodedata.normalize('NFD', languages[c]['language']).casefold()))
    words = {key[2:]: text for key, text in texts.items() if key.startswith('w.')}
    words['copy'] = texts['game.copy']
    page = WORDS.sub(lambda m: m[1] + json.dumps(words, ensure_ascii=False).replace('<', '\\u003c') + m[3], page)
    page = MARKED.sub(lambda m: '<%s%s>%s</%s>' % (m[1], m[2], texts[m[3]], m[1]), page)
    page = MARKED_ATTRIBUTE.sub(lambda m: ' %s="%s"' % (m[1], texts[m[3]]), page)
    links = ''.join('<li><a href="%s%s" lang=%s hreflang=%s%s>%s</a></li>' % (up or './', '' if c == 'en' else c + '/', tag(c), tag(c),
        ' aria-current=page' if c == code else '', languages[c]['language']) for c in order)
    page = page.replace(LANGUAGES, links)
    page = page.replace('SILTA_VERSION', version())
    page = page.replace('<html lang=en>', '<html lang=%s>' % tag(code), 1)
    alternates = ''.join('<link rel=alternate hreflang=%s href="%s">\n' % (tag(c), address(c)) for c in order)
    alternates += '<link rel=alternate hreflang=x-default href="%s">\n' % ADDRESS
    page = page.replace('<link rel=canonical href="%s">\n' % ADDRESS, '<link rel=canonical href="%s">\n%s' % (address(code), alternates), 1)
    page = page.replace('<meta property=og:url content="%s">' % ADDRESS, '<meta property=og:url content="%s">' % address(code), 1)
    if up:
        # The site's own files are one folder up. <base> would do it, but it would take the links within the page along.
        page = re.sub(r' (href|src)=("?)(?=[\w/-]+\.(?:css|js|svg|png|woff)\b)', r' \1=\2' + up, page)
    return page


def build(out):
    page, languages, problems, missing = load()
    # A text that is wrong or missing is shown in English, so that a change of the English page can be published before
    # its translations are.
    for problem in problems + missing:
        print('site: in English: ' + problem, file=sys.stderr)
    if os.path.exists(out) and os.listdir(out):
        return ['%s is not empty' % out]
    shutil.copytree(SITE, out, ignore=shutil.ignore_patterns('test', 'strings'), dirs_exist_ok=True)
    for code in languages:
        folder = out if code == 'en' else os.path.join(out, code)
        os.makedirs(folder, exist_ok=True)
        with open(os.path.join(folder, 'index.html'), 'w', encoding='utf-8', newline='\n') as file:
            file.write(make(page, code, languages))
    urls = ''.join('  <url><loc>%s</loc></url>\n' % address(code) for code in sorted(languages, key=lambda c: (c != 'en', c)))
    with open(os.path.join(out, 'sitemap.xml'), 'w', encoding='utf-8', newline='\n') as file:
        file.write('<?xml version="1.0" encoding="UTF-8"?>\n<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">\n%s</urlset>\n' % urls)
    return []


def main():
    if sys.argv[1:] == ['english']:
        texts = load()[1]['en']
        sys.stdout.reconfigure(encoding='utf-8', newline='\n')
        print(json.dumps(texts, ensure_ascii=False, indent=1))
        return 0
    if len(sys.argv) == 3 and sys.argv[1] == 'build':
        problems = build(sys.argv[2])
    elif sys.argv[1:] == ['check']:
        _, _, problems, missing = load()
        for note in missing:
            print('site: ' + note)
    else:
        print(__doc__, file=sys.stderr)
        return 2
    for problem in problems:
        print('site: ' + problem, file=sys.stderr)
    return 1 if problems else 0


if __name__ == '__main__':
    sys.exit(main())
