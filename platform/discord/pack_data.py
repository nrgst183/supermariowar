#!/usr/bin/env python3
"""The Discord Activity's data: a smaller copy of data/ for the web build to download.

    python pack_data.py SOURCE_DATA DESTINATION [--stamp FILE]

What the Activity plays (single games) is all kept; what makes it smaller:

- the World mode's files go (the Activity has none): the worlds but one (the menus preview one; no
  world's stages), the world music (its list stays: Music.txt); the docs' pictures;
- the pictures (PNG) are written again losslessly, compressed as much as PNG allows, in the same
  pixel format (not as palette pictures: the game reads some, e.g. the fonts, pixel by pixel);
- the sound effects (WAV) become mono at 22050 Hz, 16 bits (they were mostly stereo at 44100 Hz);
- the music (Ogg Vorbis, much of it at about 500 kbps) is encoded again at about 100 kbps (Vorbis
  quality 4: as good to the ear, through a game's speakers), when that makes it much smaller;
- the rest is copied as it is.

Only files that changed since the last run are done again (a file is redone when its source is newer).
Needs Pillow and numpy; the music, soundfile (pip install soundfile: without it the music is copied).
"""

import argparse
import io
import os
import shutil
import sys
import wave

import numpy as np
from PIL import Image

try:
    import soundfile
except ImportError:    # (the music copied as it is)
    soundfile = None

MUSIC_LEVEL = 0.6    # (libsndfile's Vorbis compression level: about Vorbis quality 4, ~100 kbps stereo)

# Paths (relative to data/, with /) left out, and folders left out entirely
SKIP_DIRS = {"gfx/docs"}
SKIP_EXTENSIONS_IN = {"music/world": {".ogg"}}
KEEP_ONE_WORLD = "worlds"


def skipped(rel):
    #(the worlds' own folders: their stages' maps, played only in World mode)
    if rel.startswith(KEEP_ONE_WORLD + "/") and rel.count("/") >= 1 and os.path.splitext(rel)[1].lower() != ".txt":
        return True
    for d in SKIP_DIRS:
        if rel == d or rel.startswith(d + "/"):
            return True
    for d, exts in SKIP_EXTENSIONS_IN.items():
        if rel.startswith(d + "/") and os.path.splitext(rel)[1].lower() in exts:
            return True
    return False


def png(src, dst):
    """The picture, written again losslessly and as small as PNG allows"""
    with Image.open(src) as im:
        im.load()
        candidates = []
        best = io.BytesIO()
        im.save(best, "PNG", optimize=True)
        candidates.append(best.getvalue())
    data = min(candidates, key=len)
    if len(data) >= os.path.getsize(src):
        shutil.copyfile(src, dst)
    else:
        with open(dst, "wb") as f:
            f.write(data)


def wav(src, dst):
    """The sound, mono at 22050 Hz, 16 bits"""
    with wave.open(src, "rb") as w:
        channels, width, rate, frames = w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()
        raw = w.readframes(frames)
    if width == 1:
        samples = (np.frombuffer(raw, dtype=np.uint8).astype(np.float64) - 128.0) * 256.0
    elif width == 2:
        samples = np.frombuffer(raw, dtype="<i2").astype(np.float64)
    else:
        shutil.copyfile(src, dst)
        return
    samples = samples.reshape(-1, channels).mean(axis=1)
    if rate > 22050:
        #(the halves' averages at 44100: the top half of the sound gone first, as a resample should)
        if rate == 44100:
            n = len(samples) // 2 * 2
            samples = samples[:n].reshape(-1, 2).mean(axis=1)
        else:
            count = int(len(samples) * 22050 / rate)
            samples = np.interp(np.linspace(0, len(samples) - 1, count), np.arange(len(samples)), samples)
        rate = 22050
    out = np.clip(np.round(samples), -32768, 32767).astype("<i2")
    with wave.open(dst, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(out.tobytes())


def ogg(src, dst):
    """The music, encoded again at about 100 kbps; as it is if that doesn't save much (or no soundfile)"""
    if soundfile is None:
        shutil.copyfile(src, dst)
        return
    data, rate = soundfile.read(src, dtype="float32", always_2d=True)
    out = io.BytesIO()
    #(written in blocks: libsndfile's Vorbis writer overflows its stack on a whole song at once)
    with soundfile.SoundFile(out, "w", rate, data.shape[1], format="OGG", subtype="VORBIS", compression_level=MUSIC_LEVEL) as f:
        for i in range(0, len(data), 4096):
            f.write(data[i:i + 4096])
    encoded = out.getvalue()
    if len(encoded) < os.path.getsize(src) * 0.85:
        with open(dst, "wb") as f:
            f.write(encoded)
    else:
        shutil.copyfile(src, dst)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("source")
    parser.add_argument("destination")
    parser.add_argument("--stamp", help="a file written when anything changed (for the build)")
    args = parser.parse_args()
    source = os.path.abspath(args.source)
    destination = os.path.abspath(args.destination)

    #The world the menus preview: the smallest
    worlds = [f for f in os.listdir(os.path.join(source, KEEP_ONE_WORLD)) if f.lower().endswith(".txt")]
    kept_world = min(worlds, key=lambda f: os.path.getsize(os.path.join(source, KEEP_ONE_WORLD, f))) if worlds else None

    wanted = set()
    changed = False
    before = after = 0
    for root, dirs, files in os.walk(source):
        rel_root = os.path.relpath(root, source).replace(os.sep, "/")
        rel_root = "" if rel_root == "." else rel_root
        dirs[:] = [d for d in dirs if not skipped((rel_root + "/" + d).lstrip("/"))]
        for name in files:
            rel = (rel_root + "/" + name).lstrip("/")
            src = os.path.join(root, name)
            before += os.path.getsize(src)
            if skipped(rel):
                continue
            if rel_root == KEEP_ONE_WORLD and name.lower().endswith(".txt") and name != kept_world:
                continue
            dst = os.path.join(destination, rel)
            wanted.add(os.path.normcase(dst))
            if not os.path.exists(dst) or os.path.getmtime(dst) < os.path.getmtime(src):
                changed = True
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                ext = os.path.splitext(name)[1].lower()
                try:
                    if ext == ".png":
                        png(src, dst)
                    elif ext == ".wav":
                        wav(src, dst)
                    elif ext == ".ogg" and rel.startswith("music/"):
                        ogg(src, dst)
                    else:
                        shutil.copyfile(src, dst)
                except Exception as err:    # (anything odd: the file as it is)
                    print(f"pack_data: {rel}: {err}; copied as it is", file=sys.stderr)
                    shutil.copyfile(src, dst)
            after += os.path.getsize(dst)

    #(files of an earlier run that are no longer wanted)
    for root, _, files in os.walk(destination):
        for name in files:
            path = os.path.join(root, name)
            if os.path.normcase(path) not in wanted:
                os.remove(path)
                changed = True

    for root, dirs, files in os.walk(destination, topdown=False):
        if root != destination and not os.listdir(root):
            os.rmdir(root)

    print(f"pack_data: {before / 1048576:.1f} MB -> {after / 1048576:.1f} MB")
    #(touched only when something changed: the game is packed again then)
    if args.stamp and (changed or not os.path.exists(args.stamp)):
        with open(args.stamp, "w") as f:
            f.write("done\n")


if __name__ == "__main__":
    main()
