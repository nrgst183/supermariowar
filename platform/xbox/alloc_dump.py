#!/usr/bin/env python3
"""Reads the Xbox's allocation dumps (alloc_dump_*.txt, written by SDL_XboxDumpAllocations: a build with
SMW_XBOX_ALLOC_TRACK=ON run with --at-alloc-dump 1, tests/xbox/alloc_dump.txt) and names where the memory
went: each site's return addresses are looked up in the build's smw.exe (it has the debug info), and a
site is put down to the first frame in the game's own code (not the C++ library's, nor sdl_memory.cpp).

  python platform/xbox/alloc_dump.py smw.exe alloc_dump_menu.txt [alloc_dump_game.txt ...] [--top N]
      [--symbolizer PATH] [--diff]

With --diff and two dumps or more: what each later one has more (or less) of than the first.
"""
import argparse
import collections
import os
import re
import shutil
import subprocess
import sys

DEFAULT_SYMBOLIZER = r'C:\ProgramData\RXDK\llvm\xbox-windows-x64\bin\llvm-symbolizer.exe'
REPO = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))


def read_dump(path):
    d = {'label': os.path.basename(path), 'lines': [], 'sites': {}, 'largest': [], 'hist': []}
    for line in open(path, encoding='utf-8', errors='replace'):
        line = line.rstrip('\n')
        if line.startswith('# smw allocation dump:'):
            d['label'] = line.split(':', 1)[1].strip()
        elif line.startswith('site '):
            m = re.match(r'site (\d+) live (\d+) bytes (\d+) peak (\d+) total (\d+) pc ((?:\w+ ?)+)$', line)
            if m:
                k = int(m.group(1))
                pcs = []
                for p in m.group(6).split():
                    a = int(p, 16)
                    if a and a not in pcs:
                        pcs.append(a)
                d['sites'][k] = {'live': int(m.group(2)), 'bytes': int(m.group(3)), 'peak': int(m.group(4)),
                                 'total': int(m.group(5)), 'pc': pcs}
        elif line.startswith('largest '):
            p = line.split()
            d['largest'].append({'size': int(p[1]), 'kind': p[2], 'site': int(p[4]), 'seq': int(p[6])})
        elif line.startswith('hist '):
            p = line.split()
            d['hist'].append((int(p[1]), int(p[2]), int(p[3])))
        elif not line.startswith('#'):
            d['lines'].append(line)
    return d


def symbolize(exe, symbolizer, addresses):
    """address -> [(function, file, line)], innermost first (inlined frames included)"""
    if not addresses:
        return {}
    #(a return address: the call is just before it)
    query = ''.join('0x%x\n' % (a - 1) for a in addresses)
    out = subprocess.run([symbolizer, '--obj=' + exe, '--inlines', '--functions=short'], input=query,
                         capture_output=True, text=True).stdout
    result, frames, it = {}, [], iter(addresses)
    blocks = out.split('\n\n')
    for addr, block in zip(addresses, blocks):
        lines = [l for l in block.strip().split('\n') if l]
        frames = []
        for i in range(0, len(lines) - 1, 2):
            loc = lines[i + 1]
            m = re.match(r'(.*):(\d+):(\d+)$', loc)
            f, ln = (m.group(1), int(m.group(2))) if m else (loc, 0)
            frames.append((lines[i], f.replace('\\', '/'), ln))
        result[addr] = frames
    return result


def is_game(path):
    """the game's own code (or the Xbox layer's), not the C++ library's, the SDK's, or the allocator's"""
    p = path.replace('\\', '/').lower()
    repo = REPO.replace('\\', '/').lower()
    if '/sdl_memory.cpp' in p or '/vendor/' in p or '/rxdk/' in p:
        return False
    return p.startswith(repo + '/') or '/src/' in p or '/platform/xbox/' in p


def short(path):
    p = path.replace('\\', '/')
    repo = REPO.replace('\\', '/')
    if p.lower().startswith(repo.lower() + '/'):
        return p[len(repo) + 1:]
    return p.split('/include/')[-1] if '/include/' in p else os.path.basename(p)


def is_layer(path):
    return '/platform/xbox/' in path.replace('\\', '/').lower()


def site_label(site, syms):
    """where it was allocated: the first frame in the game's own code (src/), over the site's return
    addresses in order (the Xbox layer's, platform/xbox, only when the game's aren't found: a surface's
    pixels are put down to the game code that made the surface); and the next game frame up, for context"""
    frames = []
    for pc in site['pc']:
        for fn, path, ln in syms.get(pc, []):
            if is_game(path):
                label = '%s:%d %s' % (short(path), ln, fn)
                if not frames or frames[-1][0] != label:
                    frames.append((label, is_layer(path)))
                break
    game = [label for label, layer in frames if not layer]
    if game:
        return game[0], (' <- ' + game[1]) if len(game) > 1 else ''
    if frames:
        return frames[0][0], ''
    first = syms.get(site['pc'][0]) if site['pc'] else None
    fn, path, ln = (first or [('?', '?', 0)])[0]
    return '(library) %s:%d %s' % (short(path), ln, fn), ''


def mb(n):
    return '%.2f MB' % (n / 1048576.0) if n >= 1048576 else '%.1f KB' % (n / 1024.0)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('exe')
    ap.add_argument('dumps', nargs='+')
    ap.add_argument('--top', type=int, default=40)
    ap.add_argument('--symbolizer', default=shutil.which('llvm-symbolizer') or DEFAULT_SYMBOLIZER)
    ap.add_argument('--diff', action='store_true')
    a = ap.parse_args()

    dumps = [read_dump(p) for p in a.dumps]
    pcs = sorted({pc for d in dumps for s in d['sites'].values() for pc in s['pc'] if pc})
    syms = symbolize(a.exe, a.symbolizer, pcs)
    labels = {}
    for d in dumps:
        for k, s in d['sites'].items():
            labels[(tuple(s['pc']))] = site_label(s, syms)

    def by_label(d, key):
        acc = collections.defaultdict(lambda: [0, 0, 0, ''])
        for s in d['sites'].values():
            where, up = labels[tuple(s['pc'])]
            name = key(where)
            acc[name][0] += s['bytes']
            acc[name][1] += s['live']
            acc[name][2] += s['total']
            if not acc[name][3]:
                acc[name][3] = up
        return acc

    for d in dumps:
        print('=' * 100)
        print('%s' % d['label'])
        for line in d['lines']:
            print('  ' + line)
        live = sum(s['bytes'] for s in d['sites'].values())
        print('  live bytes by site: %s in %d blocks' % (mb(live), sum(s['live'] for s in d['sites'].values())))
        print('\n  sizes (blocks of 2^k bytes and up: count, bytes)')
        for size, count, b in d['hist']:
            print('    %9d  %7d  %s' % (size, count, mb(b)))
        print('\n  by place (file:line function), live bytes:')
        acc = by_label(d, lambda w: w)
        for name, (b, n, t, up) in sorted(acc.items(), key=lambda kv: -kv[1][0])[:a.top]:
            if b:
                print('    %10s %6d blocks (%7d ever)  %s%s' % (mb(b), n, t, name, up))
        print('\n  by file, live bytes:')
        acc = by_label(d, lambda w: w.split(':')[0])
        for name, (b, n, t, _) in sorted(acc.items(), key=lambda kv: -kv[1][0])[:a.top]:
            if b:
                print('    %10s %6d blocks  %s' % (mb(b), n, name))
        print('\n  the largest blocks:')
        sites = d['sites']
        for big in d['largest'][:min(a.top, 30)]:
            s = sites.get(big['site'])
            where, up = labels[tuple(s['pc'])] if s else ('?', '')
            print('    %10s %-5s #%-8d %s%s' % (mb(big['size']), big['kind'], big['seq'], where, up))

    if a.diff and len(dumps) > 1:
        base = by_label(dumps[0], lambda w: w)
        for d in dumps[1:]:
            print('=' * 100)
            print('%s vs %s: live bytes more (+) or less (-)' % (d['label'], dumps[0]['label']))
            acc = by_label(d, lambda w: w)
            names = set(acc) | set(base)
            rows = [(acc.get(n, [0, 0])[0] - base.get(n, [0, 0])[0], acc.get(n, [0, 0])[1] - base.get(n, [0, 0])[1], n)
                    for n in names]
            rows = [r for r in rows if r[0]]
            total = sum(r[0] for r in rows)
            print('  in all: %s%s' % ('+' if total >= 0 else '-', mb(abs(total))))
            for db, dn, n in sorted(rows, key=lambda r: -abs(r[0]))[:a.top]:
                print('    %s%10s %+6d blocks  %s' % ('+' if db >= 0 else '-', mb(abs(db)), dn, n))


if __name__ == '__main__':
    sys.exit(main())
