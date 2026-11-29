#!/usr/bin/env python3
"""The XBE's title image (128x128, the dashboard's icon) and default save image (64x64), made from the
Windows icon (resources/icons/smw.ico): scaled up by whole pixels (it's pixel art), DXT1 XPR0 (.xbx)
with the RXDK's bundler. The .xbx files are kept in the repository, so a build doesn't need this; run
it again when the icon changes.

    python platform/xbox/make_title_images.py [--bundler C:/ProgramData/RXDK/tools/bundler.exe]
"""
import argparse
import os
import shutil
import subprocess
import tempfile

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))

ap = argparse.ArgumentParser()
ap.add_argument("--icon", default=os.path.join(ROOT, "resources", "icons", "smw.ico"))
ap.add_argument("--bundler", default=os.path.join(os.environ.get("RXDK_ROOT", "C:/ProgramData/RXDK"), "tools", "bundler.exe"))
args = ap.parse_args()


def make(size, out):
    icon = Image.open(args.icon)
    if hasattr(icon, "ico"):
        #(the icon's largest picture)
        icon = icon.ico.getimage(max(icon.ico.sizes()))
    img = icon.convert("RGBA").resize((size, size), Image.NEAREST)
    with tempfile.TemporaryDirectory() as td:
        img.save(os.path.join(td, "src.tga"))
        with open(os.path.join(td, "i.rdf"), "w") as f:
            f.write("out_header i.h\nout_packedresource out.xpr\nout_error i.err\n"
                    "Texture img\n{\n Source src.tga\n Format D3DFMT_DXT1\n"
                    " Width %d\n Height %d\n Levels 1\n}\n" % (size, size))
        r = subprocess.run([args.bundler, "i.rdf"], cwd=td, capture_output=True, text=True)
        if r.returncode != 0 or not os.path.exists(os.path.join(td, "out.xpr")):
            raise SystemExit("bundler failed: " + (r.stderr or r.stdout))
        shutil.copyfile(os.path.join(td, "out.xpr"), out)
    print("wrote", os.path.relpath(out, ROOT))


make(128, os.path.join(HERE, "smw-titleimage.xbx"))
make(64, os.path.join(HERE, "smw-saveimage.xbx"))
