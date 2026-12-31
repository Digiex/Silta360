#!/usr/bin/env python3
"""Makes the two packages of a release, and stops at the first thing that is wrong with either.

    python tools/package.py [--out out/release] [--no-build] [--licenses ADK_LICENSES]

The console parts must be built first (build_xenon.sh, with none of the development options), so that out/ holds
the plugin others are given. The script then builds the app and the Silverdash plugin and writes, in --out:

    Silta360-VERSION.zip               the standalone app, with the plugin for a launcher's plugin slot
    Silta360-Silverdash-VERSION.zip    the Silverdash360 plugin, with the same plugin
    silverdash-app.json, icon.png      the Silverdash360 store's manifest, which lists the Silverdash plugin

These four files are a release's assets.
Each zip has its files at its root, as the store's FORMAT.md wants them, and carries the user guide, the licence
and the licence texts of what is linked into it. VERSION is SILTA_VERSION of src/update.h; plugin.json must agree.

Licence texts come from: the licenses folder of the Adk360.Runtime.Xenon NuGet package the app was built with (or
--licenses, another folder of them), for what the app's runtime is built from, the checkouts the build scripts use (MBEDTLS, SECP256K1, LIBJUICE), the NuGet cache
(SkiaSharp, HarfBuzzSharp) and this repository's licenses folder.
"""
import argparse, hashlib, json, os, re, shutil, subprocess, sys, zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REPO = 'https://github.com/Digiex/Silta360'
SUMMARY = 'System Link games over the internet, with other consoles and xenia-edge.'
DESCRIPTION = (
    'Silta360 lets System Link games find each other over the internet. A game that hosts or searches is put in '
    'a lobby with others playing the same game, with no account and no server of its own: consoles connect '
    'directly to each other.\n\n'
    'It also plays with xenia-edge, and friends can share a private room by its name.\n\n'
    'Other players in a lobby see your gamertag and your public IP address. The guide in the package says more.')

# What every package's native parts are built from.
NATIVE = ['mbedtls.txt', 'libjuice.txt', 'secp256k1.txt', 'xsdk.txt', 'newlib.txt',
          'gcc-runtime-library-exception.txt', 'gcc-gpl3.txt']
# What the app adds: the files of the kit's runtime\licenses are all taken as well.
MANAGED = ['avalonia.txt', 'microcom.txt', 'inter-ofl.txt', 'skiasharp.txt', 'harfbuzzsharp.txt']
# Never in a package: settings, logs and what only development uses.
# update.txt points the updater at another address than the project's releases: for trying an update only. update.*
# and version in the updater folder are an update's own marks, written on the console.
STRAYS = re.compile(r'(?i)(^|/)(silta360\.ini|.*\.log|linktest\.xex|dialogtest\.xex|.*\.pdb|launch\.ini.*|.*\.aotprofile'
                    r'|update\.txt|update-skip\.txt|update-restart\.txt|_update\.zip|rooms\.txt|updater/(update\..*|version))$')
# Left out of a package: what the app fetched while it ran in a build folder.
LEFT_OUT = re.compile(r'(?i)^(covers|shaders|tmp|bak|_update)/')
FILE_LIST = 'files.txt'
DEV_MARK = b'main: development port'  # the log line of a plugin built with DEV_PORT


def stop(text):
    sys.exit('package: ' + text)


def sha(path):
    with open(path, 'rb') as f:
        return hashlib.sha256(f.read()).hexdigest()


def version():
    text = open(os.path.join(ROOT, 'src', 'update.h'), encoding='utf-8').read()
    found = re.search(r'#define SILTA_VERSION "([0-9]+(?:\.[0-9]+){0,3})"', text)
    if not found:
        stop('no SILTA_VERSION in src/update.h')
    return found.group(1)


def newest(folder):
    """The folder of the highest version in a NuGet cache entry."""
    if not os.path.isdir(folder):
        return None
    names = sorted(os.listdir(folder), key=lambda n: [int(p) if p.isdigit() else 0 for p in re.split(r'[.-]', n)])
    return os.path.join(folder, names[-1]) if names else None


def nuget_cache():
    return os.environ.get('NUGET_PACKAGES') or os.path.join(os.path.expanduser('~'), '.nuget', 'packages')


def kit_licences():
    """The licenses folder of the kit's runtime package, at the version the app's project names."""
    project = open(os.path.join(ROOT, 'app', 'Silta360.App', 'Silta360.App.csproj'), encoding='utf-8').read()
    named = re.search(r'<Project Sdk="Adk360\.Sdk/([^"]+)"', project)
    if not named:
        stop('Silta360.App.csproj names no Adk360.Sdk version')
    return os.path.join(nuget_cache(), 'adk360.runtime.xenon', named.group(1), 'licenses')


def licence_sources(kit):
    nuget = nuget_cache()
    here = os.path.join(ROOT, 'licenses')

    def checkout(variable, name):
        folder = os.environ.get(variable)
        if not folder:
            stop('set %s to the checkout the plugin was built from, for its licence text' % variable)
        return os.path.join(folder, name)

    def cached(package):
        folder = newest(os.path.join(nuget, package))
        return os.path.join(folder, 'LICENSE.txt') if folder else os.path.join(nuget, package, 'LICENSE.txt')

    sources = {
        'mbedtls.txt': checkout('MBEDTLS', 'LICENSE'),
        'libjuice.txt': checkout('LIBJUICE', 'LICENSE'),
        'secp256k1.txt': checkout('SECP256K1', 'COPYING'),
        'skiasharp.txt': cached('skiasharp'),
        'harfbuzzsharp.txt': cached('harfbuzzsharp'),
    }
    for name in ('avalonia.txt', 'microcom.txt', 'inter-ofl.txt'):
        sources[name] = os.path.join(here, name)
    if not os.path.isdir(kit):
        stop('no folder %s: build the app first, or give --licenses a folder of the kit\'s licence texts' % kit)
    for name in os.listdir(kit):
        sources.setdefault(name, os.path.join(kit, name))
    return sources, sorted(os.listdir(kit))


def build(project, ver):
    done = subprocess.run(['dotnet', 'build', '-c', 'Release', '-p:Version=' + ver, '-v', 'q', '-nologo',
                           os.path.join(ROOT, 'app', project)])
    if done.returncode:
        stop('dotnet build of %s failed' % project)


def files_of(folder):
    out = []
    for base, _, names in os.walk(folder):
        for name in names:
            path = os.path.join(base, name)
            rel = os.path.relpath(path, folder).replace('\\', '/')
            if not LEFT_OUT.search(rel):
                out.append((rel, path))
    return sorted(out)


def check_layout(what, folder, needed, plugin):
    for name in needed:
        if not os.path.exists(os.path.join(folder, name)):
            stop('%s: %s is missing from %s' % (what, name, folder))
    if sha(os.path.join(folder, 'silta360.xex')) != sha(plugin):
        stop('%s: its silta360.xex is not the one in out/: build it again' % what)
    if re.search(r'[^A-Za-z0-9 ._\-()$]', 'silta360.xex'):
        stop('a launcher cannot read the plugin\'s file name')
    languages = [n for n in os.listdir(os.path.join(folder, 'lang')) if n.endswith('.txt')]
    translations = [n for n in os.listdir(os.path.join(ROOT, 'strings')) if re.match(r'Plugin\..+\.resx$', n)]
    if len(languages) != len(translations):
        stop('%s: %d plugin translations in lang, %d in strings' % (what, len(languages), len(translations)))
    for rel, _ in files_of(folder):
        if STRAYS.search(rel):
            stop('%s: %s does not belong in a package' % (what, rel))


def write_zip(path, folder, extras, licences, sources):
    """folder's files, then |extras| (name -> file) and licenses/NAME for each of |licences|."""
    entries = files_of(folder)
    taken = {rel.lower() for rel, _ in entries}
    for name, source in extras.items():
        if name.lower() in taken:
            stop('%s is in %s already' % (name, folder))
        entries.append((name, source))
    for name in licences:
        source = sources.get(name)
        if not source or not os.path.isfile(source):
            stop('no licence text for %s (looked for %s)' % (name, source))
        entries.append(('licenses/' + name, source))
    for rel, _ in entries:
        for part in rel.split('/'):
            if len(part) > 42 or re.search(r'[\\/:*?"<>|\x00-\x1f\x7f]', part) or part != part.strip() or part.endswith('.'):
                stop('%s: a name the console\'s drives do not take' % rel)
    # files.txt, where the build wrote one: the app's updater tells from it which files a version has, so it lists
    # what the zip has, the files added here too, as the build writes it.
    listed = sorted((rel for rel, _ in entries if rel.lower() != FILE_LIST), key=str.lower)
    with zipfile.ZipFile(path, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for rel, source in sorted(entries):
            info = zipfile.ZipInfo(rel, (1980, 1, 1, 0, 0, 0))  # the same bytes from the same files, whenever built
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o644 << 16
            if rel.lower() == FILE_LIST:
                z.writestr(info, ''.join(name + '\r\n' for name in listed).encode('ascii'))
                continue
            with open(source, 'rb') as f:
                z.writestr(info, f.read())
    return len(entries)


def manifest(folder, fields, icon):
    if icon:
        shutil.copyfile(icon, os.path.join(folder, 'icon.png'))
        fields['icon'] = 'icon.png'
    with open(os.path.join(folder, 'silverdash-app.json'), 'w', encoding='utf-8', newline='\n') as f:
        json.dump(fields, f, indent=2, ensure_ascii=False)
        f.write('\n')


def main():
    args = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    args.add_argument('--licenses', help='the kit\'s licence texts, in place of its runtime package\'s')
    args.add_argument('--out', default=os.path.join(ROOT, 'out', 'release'))
    args.add_argument('--no-build', action='store_true', help='package what the last dotnet builds left')
    args.add_argument('--icon', default=os.path.join(ROOT, 'site', 'touch-icon.png'))
    args.add_argument('--min-silverdash', default='1.1', help='the lowest Silverdash360 the plugin package loads in')
    a = args.parse_args()

    ver = version()
    described = json.load(open(os.path.join(ROOT, 'app', 'Silta360.Plugin', 'plugin.json'), encoding='utf-8'))
    if described.get('version') != ver:
        stop('plugin.json says version %s, src/update.h %s' % (described.get('version'), ver))

    plugin = os.path.join(ROOT, 'out', 'silta360.xex')
    if not os.path.isfile(plugin):
        stop('no out/silta360.xex: run build_xenon.sh first')
    if DEV_MARK in open(plugin, 'rb').read():
        stop('out/silta360.xex is a development build (it takes commands from the network)')
    if ver.encode() not in open(plugin, 'rb').read():
        stop('out/silta360.xex is not version %s' % ver)

    if not a.no_build:
        build('Silta360.App', ver)
        build('Silta360.Plugin', ver)
    sources, kit = licence_sources(a.licenses or kit_licences())

    app = os.path.join(ROOT, 'app', 'Silta360.App', 'bin', 'Release', 'xbox')
    dash = os.path.join(ROOT, 'app', 'Silta360.Plugin', 'bin', 'Release', 'Plugins', 'silta360')
    check_layout('the app', app, ['default.xex', 'updater/updater.xex', 'updater/planner.dll', 'files.txt', 'silta360.xex',
                                  'siltaload.dll', 'siltaload.relocs', 'lang', 'ssl/cert.pem', 'Fonts', 'Strings.fi.resources'], plugin)
    check_layout('the Silverdash plugin', dash, ['plugin.json', 'plugin.dll', 'silta360.xex', 'siltaload.dll', 'lang',
                                                 'Strings.fi.resources'], plugin)
    if sha(os.path.join(app, 'default.xex')) == sha(os.path.join(ROOT, 'out', 'default.xex')):
        stop('the app\'s default.xex is the development loader')
    # One file: the assemblies and their compiled images are all in default.xex, and the build is not a recording one.
    loose = [rel for rel, _ in files_of(app) if re.search(r'(?i)^[^/]+\.dll$', rel) and rel.lower() != 'siltaload.dll']
    if loose:
        stop('the app has assemblies beside default.xex (%s...): it is not a single-file build' % loose[0])
    if 'XSDK_AOT_PROFILE' in open(os.path.join(app, 'app.txt'), encoding='utf-8').read():
        stop('the app records an AOT profile at every run: build it without Adk360AotRecordProfile')
    laid = json.load(open(os.path.join(dash, 'plugin.json'), encoding='utf-8-sig'))
    if laid.get('version') != ver:
        stop('the built plugin.json says version %s' % laid.get('version'))

    guide = os.path.join(ROOT, 'docs', 'GUIDE.md')
    extras = {'GUIDE.md': guide, 'LICENSE.md': os.path.join(ROOT, 'LICENSE.md'),
              'THIRD-PARTY-NOTICES.md': os.path.join(ROOT, 'THIRD-PARTY-NOTICES.md')}
    for name, source in extras.items():
        if not os.path.isfile(source):
            stop('no %s' % source)

    icon = a.icon if a.icon and os.path.isfile(a.icon) else None
    common = {'schema': 1, 'name': 'Silta360', 'version': ver, 'summary': SUMMARY, 'description': DESCRIPTION,
              'license': 'PolyForm-Noncommercial-1.0.0', 'homepage': REPO}
    shutil.rmtree(a.out, ignore_errors=True)
    os.makedirs(a.out)
    made = []
    for folder, name, licences in ((app, 'Silta360-%s.zip' % ver, sorted(set(NATIVE + MANAGED + kit))),
                                   (dash, 'Silta360-Silverdash-%s.zip' % ver, NATIVE)):
        path = os.path.join(a.out, name)
        made.append((path, write_zip(path, folder, extras, licences, sources)))
    # The store lists one package for each repository: the Silverdash plugin, for Silverdash's users. The app is a
    # download for everyone else.
    manifest(a.out, dict(common, package=os.path.basename(made[1][0]), category='plugins', format='plugin',
                         platform='xbox360', minSilverdash=a.min_silverdash), icon)
    for path, count in made:
        print('%s  %d files, %d bytes, sha256 %s' % (os.path.relpath(path, ROOT), count, os.path.getsize(path), sha(path)))


if __name__ == '__main__':
    main()
