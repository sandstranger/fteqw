#!/usr/bin/env python3
"""Builds the two packages of the -cstrike game mode (see README.md) from upstream checkouts:

    make_pk3.py <freehl checkout> <freecs checkout> <output dir>

writes <output dir>/valve/radtherapy.pk3 and <output dir>/cstrike/freecs.pk3. Files are taken from the checkouts'
committed HEAD (not their working trees), stored uncompressed (as Nuclide's own make_dist.sh does) with a fixed
time, in sorted order: the same commits always give the same bytes.
"""
import os
import subprocess
import sys
import zipfile
import fnmatch

FIXED_TIME = (2025, 10, 12, 0, 0, 0)

# never read by the game: sources, docs, packaging, GIMP sources, the large map preview sources
DROP_TOP = {'.github', '.forgejo', 'src', 'img', 'Documentation'}
DROP_FILES = {'.gitignore', '.gitattributes', '.dir.tiff', 'README.md', 'COPYING', 'PAK_NAME', 'PAK_COPYRIGHT',
              'PROJECT', 'DEPENDS', 'PLUGINS', 'engine.h', 'icon.ico', 'instructions.txt'}
DROP_GLOBS = ['install_*.sh', 'install_*.sha256', 'maps/*.xcf', 'maps/*_src.jpg', 'maps/*_src.png']
# Rad-Therapy's replacements of the engine's own programs do not compile as GLSL ES, and the engine's are newer:
# only the picture styles the engine has no programs for are kept (README.md)
KEEP_GLSL = {'glsl/postproc_software.glsl', 'glsl/postproc_unreal.glsl', 'glsl/postproc_voodoo.glsl'}

# CS 1.6's own default keys that FreeCS leaves unbound; the app's on-screen buttons send them
CSTRIKE_BINDS = (b'\n// added by make_pk3.py: CS 1.6\'s default keys that FreeCS leaves unbound\n'
                 b'bind n "nightvision"\nbind z "radio1"\nbind x "radio2"\nbind c "radio3"\n')
PATCHES = {'cstrike': {'default_cstrike.cfg': lambda data: data.rstrip(b'\r\n') + b'\n' + CSTRIKE_BINDS}}


def git(checkout, *args, data=None):
    return subprocess.run(['git', '-C', checkout] + list(args), input=data, capture_output=True, check=True).stdout


def wanted(path, kind):
    top = path.split('/')[0]
    if top in DROP_TOP or path in DROP_FILES or any(fnmatch.fnmatch(path, g) for g in DROP_GLOBS):
        return False
    if top == 'glsl' and kind == 'valve':
        return path in KEEP_GLSL
    return True


def blobs(checkout, paths):
    """the committed contents of paths, in order, through one git cat-file"""
    out = git(checkout, 'cat-file', '--batch', data=''.join('HEAD:%s\n' % p for p in paths).encode('utf-8'))
    pos = 0
    for p in paths:
        eol = out.index(b'\n', pos)
        header = out[pos:eol].split()
        if header[-1] == b'missing':
            raise SystemExit('missing in HEAD: ' + p)
        size = int(header[2])
        yield p, out[eol + 1:eol + 1 + size]
        pos = eol + 1 + size + 1


def build(checkout, kind, licence_name, out_path):
    paths = sorted(p for p in git(checkout, 'ls-files', '-z').decode('utf-8').split('\0') if p and wanted(p, kind))
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    total = 0
    with zipfile.ZipFile(out_path, 'w', zipfile.ZIP_STORED) as z:
        def add(name, data):
            info = zipfile.ZipInfo(name, FIXED_TIME)
            info.external_attr = 0o644 << 16
            z.writestr(info, data)
        for path, data in blobs(checkout, paths):
            patch = PATCHES.get(kind, {}).get(path)
            add(path, patch(data) if patch else data)
            total += len(data)
        add(licence_name, git(checkout, 'show', 'HEAD:COPYING'))
    head = git(checkout, 'rev-parse', '--short', 'HEAD').decode().strip()
    print('%s: %d files, %.1f MB, from %s' % (out_path, len(paths) + 1, total / 1048576.0, head))


if __name__ == '__main__':
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    freehl, freecs, out = sys.argv[1:]
    build(freehl, 'valve', 'LICENSE-radtherapy.txt', os.path.join(out, 'valve', 'radtherapy.pk3'))
    build(freecs, 'cstrike', 'LICENSE-freecs.txt', os.path.join(out, 'cstrike', 'freecs.pk3'))
