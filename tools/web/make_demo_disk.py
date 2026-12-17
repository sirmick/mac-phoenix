#!/usr/bin/env python3
"""Build a private, bootable Executor demo from verified showcase archives."""
import argparse
import hashlib
import io
import json
import math
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import wave

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "provisioning"))
from populate_disk import build_macbinary, handle_stuffit, parse_appledouble
from make_boot_disk import Writer, tidy
from make_disk import revolume_alias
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

SHOWCASE = [
    ("bbedit_lite_4.1.sit", "Applications", "BBEdit",
     "1ac9619126955a9f57cddbb8eb455a3054cbdf5428f2efdb68cd39094e70846a"),
    ("MathPad_2.5.2.bin", "Applications", "MathPad",
     "5267ef34ff650901aa1eca2c66d5974b07d7b2f3577a91c10c9aaab07b090367"),
    ("SoundApp_Fat.sit_.hqx", "Applications", "SoundApp",
     "304ffbb8aee19c07913bd4466b9eb73b68b55932fd7630617ec2a88bc52447f4"),
    ("Disinfectant371.bin", "Applications", "Utilities",
     "0f1f6ae3b7debe4dd4fb0484221ca1117da2e4ed1b0f49c7e65948752d276e5d"),
    ("scarab_of_ra.sit", "Games", "Scarab",
     "36795015faef9b07315fff5d4ad2c07e1008b1808dfa0d364d007d432ee8782e"),
    ("bolo-0997.hqx", "Games", "Bolo",
     "809e73afe53ba0600b54e42553d50bc830f88eb499186374cf1299dc47278d88"),
    ("Moria.SIT", "Games", "Moria",
     "6eeef9805750029be54c85a05db0ff3486d190092a15dcc4148caf2a411390a1"),
    ("Continuum.sit", "Games", "Continuum",
     "b0e548e67dc749da02872d9c06a961f23e3bc4a134c9aa1a1615f06711bdd333"),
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


def chimes():
    """A short original PCM sample for SoundApp, mono at 22.05 kHz."""
    rate = 22050
    notes = (523.25, 659.25, 783.99, 987.77, 1046.50)
    samples = bytearray(4 * rate)
    for i in range(len(samples)):
        value = 0
        for n, hz in enumerate(notes):
            t = i / rate - n * 0.38
            if t > 0:
                value += math.sin(math.tau * hz * t) * min(1, t * 120) * math.exp(-3 * t)
        samples[i] = 128 + round(70 * value)
    data = io.BytesIO()
    with wave.open(data, "wb") as sound:
        sound.setparams((1, 1, rate, 0, "NONE", "not compressed"))
        sound.writeframes(samples)
    return data.getvalue()


def arrange_finder(image):
    """Put the launcher at the upper left, away from disk icons."""
    vol = tidy.disk_audit.Volume(str(image))
    writer = tidy.CatalogWriter(vol)
    try:
        tidy.arrange(vol, writer, (640, 480))
        for node in vol.nodes.values():
            if node.name == "Start Here" and vol.nodes[node.parent].name == "Desktop Folder":
                writer.write(node, tidy.FILE_FLAGS, struct.pack(">H", node.flags | tidy.INITED))
                writer.write(node, tidy.FILE_LOCATION, struct.pack(">hh", 40, 40))
    finally:
        writer.close()
        vol.hfs.f.close()
        vol.f.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("--archives", type=Path, default=Path.home() / "storage/public/showcase")
    parser.add_argument("--sources", type=Path, help="game source archives (default: same as --archives)")
    parser.add_argument("--launcher", type=Path, help="use a prebuilt Browser.bin")
    parser.add_argument("--showcase", action="store_true",
                        help="also include the free and shareware collection for private evaluation")
    parser.add_argument("--finder", type=Path, metavar="SYSTEM7_5_3.img",
                        help="use a local System 7.5.3 image for a private Finder showcase")
    args = parser.parse_args()
    if args.finder:
        args.showcase = True
    packages = PACKAGES + SHOWCASE if args.showcase else PACKAGES
    sources = args.sources or args.archives
    inputs = {args.archives / name: sha for name, _, _, sha in packages}
    inputs[args.archives / NIH] = NIH_HASH
    if args.finder:
        # Pin the known source layout. Only the System cut and SimpleText
        # belong here. In particular the extra HyperCard package stays out.
        inputs[args.finder] = "7a70976e590d464c3476c0b40500ae589f77604a26b1c8bd310cd4922233ec87"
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
            if args.finder:
                subprocess.run([sys.executable, ROOT / "tools/web/make_boot_disk.py", args.finder, image,
                                "--label", "MacPhoenix", "--reserve-mib", "32"], check=True)
                w.run("hmount", str(image))
                # The cut keeps the original Control Panels alias. Point it
                # at the new volume label before the first desktop rebuild.
                path = b"System Folder:Apple Menu Items:Control Panels"
                alias = work / "panels.bin"
                w.run("hcopy", "-m", b":" + path, str(alias))
                updated = revolume_alias(alias.read_bytes(), b"System7_5_3", b"MacPhoenix")
                if not updated:
                    raise RuntimeError("unexpected Control Panels alias")
                w.put(path, updated, work)
                w.put(b"Desktop Folder:Start Here", desk, work)
            else:
                w.format((32 if args.showcase else 16) << 20, "MacPhoenix")
                w.mkdir(b"System Folder")
                w.mkdir(b"System Folder:Preferences")
                res = ROOT / "executor/core/res"
                for item, path in [("System", b"System Folder:System"), ("Printer", b"System Folder:Printer"),
                                   ("Browser", b"System Folder:Files")]:
                    fork, info = parse_appledouble((res / (item + ".ad")).read_bytes())
                    w.put(path, build_macbinary(path.split(b":")[-1], info[:4], info[4:8], (res / item).read_bytes(),
                                                fork, finder_flags=int.from_bytes(info[8:10], "big")), work)
                w.put(b"System Folder:Browser", desk, work)
                w.put(b"System Folder:godata.sav", build_macbinary(b"godata.sav", b"TEXT", b"GOGO",
                      (res / "godata.sav").read_bytes(), b""), work)
            for folder in [b"Applications", b"Applications:Image", b"Games", b"Documents", b"Sources"]:
                w.mkdir(folder)
            w.put(b"Documents:My Note", build_macbinary(b"My Note", b"TEXT", b"ttxt" if args.finder else b"GOGO",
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
            if args.showcase:
                guide = (ROOT / "executor/demo/Showcase.txt").read_text()
                if args.finder:
                    guide = "Double-click Start Here to open MacPhoenix Desk.\n\n" + guide
                    guide = guide.replace("Files - Executor's original Browser.", "SimpleText - Write a document.")
                    guide = guide.split("The MacPhoenix desk")[0] + "This private disk uses Apple System 7.5.3 and Finder.\n"
                guide = guide.replace("\n", "\r").encode("mac_roman")
                w.put(b"Documents:Read Me", build_macbinary(b"Read Me", b"TEXT", b"R*ch", guide, b""), work)
            w.bless(b"System Folder")
        finally:
            w.close()
            shutil.rmtree(w.home)
        os.environ["HOME"] = str(work)  # isolate hfsutils' current volume
        for archive, folder, prefix, _ in packages:
            if not handle_stuffit(str(args.archives / archive), str(image), folder, prefix):
                raise RuntimeError(archive)
        if args.showcase:
            # SoundApp starts its Play dialog in the application folder.
            w = Writer(image)
            try:
                w.run("hmount", str(image))
                if args.finder:
                    # Host metadata from the original archives, visible in Finder.
                    w.run("hdel", ":Games:Continuum:Continuum:.DS_Store", ":Games:Moria:Moria 1.1.1:.DS_Store")
                w.put(b"Applications:SoundApp:SoundApp Fat:Chimes.wav",
                      build_macbinary(b"Chimes.wav", b"WAVE", b"SCPL", chimes(), b""), work)
            finally:
                w.close()
                shutil.rmtree(w.home)
        if args.finder:
            arrange_finder(image)
        v = HfsVolume(image)
        with v.f:
            files = {v.path_of(f["parent"], f["name"]).split(":", 1)[1]: (fid, f)
                     for fid, f in v.files.items()}
            required = ["Applications:Image:NIH Image 1.62", "Games:Chess:GnuChessMac 4.0 ƒ:GnuChessMac 4.0",
                        "Games:Go:GnuGo MacPack:MacGnuGo"]
            if args.finder:
                if files["System Folder:Finder"][1]["type"] != b"FNDR" or any("HyperCard" in p for p in files):
                    raise RuntimeError("unexpected System 7.5.3 cut")
                required.extend(["Desktop Folder:Start Here", "SimpleText"])
            else:
                required.extend(["System Folder:Browser", "System Folder:Files"])
            if args.showcase:
                required.extend([
                    "Applications:BBEdit:BBEdit Lite 4.1:BBEdit Lite 4.1",
                    "Applications:MathPad:MathPad 2.5:MathPad",
                    "Applications:SoundApp:SoundApp Fat:SoundApp Fat",
                    "Applications:Utilities:Disinfectant",
                    "Games:Scarab:Scarab of RA 1.4:Scarab of RA 1.4",
                    "Games:Bolo:Bolo:Bolo 0.99.7",
                    "Games:Moria:Moria 1.1.1:Moria",
                    "Games:Continuum:Continuum:Continuum",
                ])
            for name in required:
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
            if args.showcase:
                for name in ("Applications:BBEdit:BBEdit Lite 4.1:About BBEdit Lite",
                             "Applications:SoundApp:SoundApp Fat:SoundApp Read Me",
                             "Applications:SoundApp:SoundApp Fat:Chimes.wav",
                             "Applications:MathPad:MathPad 2.5:README", "Games:Moria:Moria 1.1.1:Read Me",
                             "Games:Bolo:Bolo:README FIRST", "Documents:Read Me"):
                    if name not in files:
                        raise RuntimeError(f"missing showcase document: {name}")
        image.replace(args.out)
    record = dict(title="MacPhoenix Demo", system="Executor", systems=["Executor"], tags=["system", "68k"],
                  note="Executor System, Note Pad, NIH Image, GNU Chess and GNU Go. Private test build.")
    if args.showcase:
        record.update(title="MacPhoenix Showcase", note="Freeware and shareware for private evaluation. "
                      "See Documents > Read Me for credits and registration terms.")
    if args.finder:
        record.update(title="MacPhoenix Showcase with Finder", system="7.5.3", systems=["7.5.3"],
                      note="Private System 7.5.3 test disk. Double-click Start Here. See Read Me for trial terms.")
    record_path.write_text(json.dumps(record, indent=2) + "\n")
    print(f"Built {args.out} ({len(files)} files)")


if __name__ == "__main__":
    main()
