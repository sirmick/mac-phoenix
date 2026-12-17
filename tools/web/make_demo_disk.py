#!/usr/bin/env python3
"""Build a private, bootable Executor demo from three verified showcase archives."""
import argparse
import hashlib
import io
import json
import math
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "provisioning"))
from populate_disk import build_macbinary, handle_stuffit, parse_appledouble
from make_boot_disk import Writer
from aliases import HfsVolume

SOURCES = {
    "gnu-chess-mac-40-src.sit": "75c840d2d7dacf62713d28b9bab59c55603214cac1109eb3f6eb17a360f1bb0a",
    "gnugo-2.6.tar.gz": "75dbedf7f379d3e3d7ae2abc8a19e03f4a8ca632282817e298e7465e2e0d3c7d",
}
NIH = "nih-image162_fat.hqx"
NIH_HASH = "838e418fcee7e06b5ac781a211027c9e3c165b87a97fcd5f02bee1becb6f06f2"
PACKAGES = [
    ("gnu-chess-mac-40.sit", "Games", "Chess",
     "209d790cd7a930f35df2b856e34eb93df5167944ea1fdd8a50157cd74e9a0919"),
    ("gnu-go-05.hqx", "Games", "Go",
     "650bfddebb912ff746a3ce63f2fab33f962c858ced3daa0bfab1725b06c293af"),
]


def launcher(work):
    prefix = Path(os.environ.get("RETRO68", Path.home() / "opt/retro68/build-ppc/toolchain")).resolve()
    env = dict(os.environ, PATH=str(prefix / "bin") + os.pathsep + os.environ["PATH"])
    mv = work / "mv"
    subprocess.run(["ruby", "make-multiverse.rb", "-G", "CIncludes", "-o", mv],
                   cwd=ROOT / "executor/core/multiversal", env=env, check=True)
    subprocess.run(["cmake", "-S", ROOT / "executor/demo", "-B", work / "build",
                    f"-DCMAKE_TOOLCHAIN_FILE={prefix}/m68k-apple-macos/cmake/retro68.toolchain.cmake",
                    f"-DMV_OUT={mv}"], check=True, env=env)
    subprocess.run(["cmake", "--build", work / "build"], check=True, env=env)
    return (work / "build/Browser.bin").read_bytes()


def orbit():
    """Grayscale interference pattern for experimenting with NIH Image."""
    from PIL import Image
    image = Image.new("L", (320, 240))
    image.putdata([round(127 + 60 * math.cos(math.hypot(x - 114, y - 120) / 4)
                         + 60 * math.cos(math.hypot(x - 206, y - 120) / 4))
                   for y in range(240) for x in range(320)])
    data = io.BytesIO()
    image.save(data, format="TIFF", compression="raw")
    return data.getvalue()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("--archives", type=Path, default=Path.home() / "storage/public/showcase")
    parser.add_argument("--sources", type=Path, help="game source archives (default: same as --archives)")
    parser.add_argument("--launcher", type=Path, help="use a prebuilt Browser.bin")
    args = parser.parse_args()
    sources = args.sources or args.archives
    inputs = {args.archives / name: sha for name, _, _, sha in PACKAGES}
    inputs[args.archives / NIH] = NIH_HASH
    inputs.update({sources / name: sha for name, sha in SOURCES.items()})
    for path, sha in inputs.items():
        if not path.is_file() or hashlib.sha256(path.read_bytes()).hexdigest() != sha:
            parser.error(f"{path}: missing or wrong digest, see executor/demo/README.md")
    record_path = Path(str(args.out) + ".json")
    if args.out.exists() or record_path.exists():
        parser.error("choose a new output image to preserve existing disks and their saves")
    args.out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.out.parent) as scratch:
        work = Path(scratch).resolve()
        desk = args.launcher.read_bytes() if args.launcher else launcher(work)
        image = work / "demo.img"
        w = Writer(image)
        try:
            w.format(16 << 20, "MacPhoenix")
            for folder in [b"System Folder", b"System Folder:Preferences", b"Applications", b"Applications:Image",
                           b"Games", b"Documents", b"Sources"]:
                w.mkdir(folder)
            res = ROOT / "executor/core/res"
            for item, path in [("System", b"System Folder:System"), ("Printer", b"System Folder:Printer"),
                               ("Browser", b"System Folder:Files")]:
                fork, info = parse_appledouble((res / (item + ".ad")).read_bytes())
                w.put(path, build_macbinary(path.split(b":")[-1], info[:4], info[4:8], (res / item).read_bytes(),
                                            fork, finder_flags=int.from_bytes(info[8:10], "big")), work)
            w.put(b"System Folder:Browser", desk, work)
            w.put(b"System Folder:godata.sav", build_macbinary(b"godata.sav", b"TEXT", b"GOGO",
                  (res / "godata.sav").read_bytes(), b""), work)
            w.put(b"Documents:My Note", build_macbinary(b"My Note", b"TEXT", b"GOGO",
                  b"Welcome to MacPhoenix!\r\rTry typing here, then save and reload the tab.\r"
                  b"Your note lives on this disk in Documents.\r\r", b""), work)

            # Only the NIH application, excluding the third-party example plug-in.
            subprocess.run(["unar", "-q", "-o", work, args.archives / NIH], check=True)
            app = work / "NIH Image 1.62 f" / "NIH Image 1.62"
            rs, info = parse_appledouble(app.with_name(app.name + ".rsrc").read_bytes())
            w.put(b"Applications:Image:NIH Image 1.62",
                  build_macbinary(b"NIH Image 1.62", info[:4], info[4:8], app.read_bytes(), rs,
                                  finder_flags=int.from_bytes(info[8:10], "big")), work)
            w.put(b"Applications:Image:Orbit.tif",
                  build_macbinary(b"Orbit.tif", b"TIFF", b"Imag", orbit(), b""), work)
            for name in SOURCES:
                w.put(b"Sources:" + name.encode(), build_macbinary(name.encode(), b"BINA", b"????",
                      (sources / name).read_bytes(), b""), work)
            for name, src in [("Executor license", "executor/COPYING"),
                              ("MacPhoenix license", "executor/LICENSE-CONTRIBUTIONS"),
                              ("desk.c", "executor/demo/desk.c")]:
                data = (ROOT / src).read_bytes().replace(b"\n", b"\r")
                w.put(b"Sources:" + name.encode(), build_macbinary(name.encode(), b"TEXT", b"????", data, b""), work)
            w.bless(b"System Folder")
        finally:
            w.close()
            shutil.rmtree(w.home)
        os.environ["HOME"] = str(work)  # isolate hfsutils' current volume
        for archive, folder, prefix, _ in PACKAGES:
            if not handle_stuffit(str(args.archives / archive), str(image), folder, prefix):
                raise RuntimeError(archive)
        v = HfsVolume(image)
        with v.f:
            files = {v.path_of(f["parent"], f["name"]).split(":", 1)[1]: (fid, f)
                     for fid, f in v.files.items()}
            for name in ("System Folder:Browser", "System Folder:Files", "Applications:Image:NIH Image 1.62",
                         "Games:Chess:GnuChessMac 4.0 ƒ:GnuChessMac 4.0", "Games:Go:GnuGo MacPack:MacGnuGo"):
                fid, rec = files[name]
                if rec["type"] != b"APPL" or not v.resource_fork(rec, fid):
                    raise RuntimeError(f"missing application resource fork: {name}")
            for name, sha in SOURCES.items():
                fid, rec = files["Sources:" + name]
                if hashlib.sha256(v.data_fork(rec, fid)).hexdigest() != sha:
                    raise RuntimeError(f"incomplete source archive: {name}")
            for name in ("Games:Chess:GnuChessMac 4.0 ƒ:COPYING", "Games:Go:GnuGo MacPack:COPYING",
                         "Games:Go:GnuGo MacPack:README_code"):
                if name not in files:
                    raise RuntimeError(f"missing notice: {name}")
        image.replace(args.out)
    record = dict(title="MacPhoenix Demo", system="Executor", systems=["Executor"], tags=["system", "68k"],
                  note="Executor System, Note Pad, NIH Image, GNU Chess and GNU Go. Private test build.")
    record_path.write_text(json.dumps(record, indent=2) + "\n")
    print(f"Built {args.out} ({len(files)} files)")


if __name__ == "__main__":
    main()
