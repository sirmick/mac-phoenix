"""Compare native sideload and direct boot using fresh web-library HFS images."""
import hashlib
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def check(ok, message):
    if not ok:
        raise RuntimeError(message)


binary, library, output = map(Path, sys.argv[1:])
output.mkdir(parents=True, exist_ok=True)
root = Path(tempfile.mkdtemp(dir=output)).resolve()
print("Captures", root, "binary SHA256", sha(binary), flush=True)


def boot(version, mode, restart=False):
    d = root / (version + "-" + mode)
    image = d / "boot.img"
    tag = "restart" if restart else "finder"
    direct = mode == "direct"
    if not restart:
        d.mkdir()
        shutil.copyfile(library / ("boot-" + version + ".img"), image)
    before = sha(image)
    args = [binary, "--data", d / "data", "--system", image, "--size", "800x600",
            "--scale", "1", "--ram", "128", "--depth", "8" if version == "7.6.1" else "32",
            "--screenshot", d / (tag + ".png"), "--screenshot-delay", "3", "--quit",
            "--timeout", "40", "--request", "volumes", "--request", "boot-info"]
    if version == "8.6":
        args += ["--ppc"]
    if direct:
        args += ["--direct-system"]
        op = "verify-touch" if restart else "touch"
        marker = op + " Macintosh HD:System Folder:Preferences:storage-test"
        args += ["--request", marker]
    print(version, mode, tag, before, flush=True)
    log = d / (tag + ".log")
    with log.open("wb") as out:
        subprocess.run(args, stdout=out, stderr=subprocess.STDOUT, timeout=55, check=True,
                       env=dict(os.environ, QT_QPA_PLATFORM="offscreen", EXECUTOR_BOOT_TRACE="1"))
    text = log.read_bytes().decode("latin1")
    check(sha(image) == before, "base changed")
    check("Finder is in its event loop" in text and "app Finder)" in text, log)
    volumes = '["Macintosh HD"]' if direct else '["executor","Macintosh HD"]'
    check("request volumes: " + volumes in text, log)
    info = re.search(r'request boot-info: "folder=(\d+) ([-\d ]+)"', text)
    check(info, log)
    if direct:
        check(not list((d / "data").rglob("System Folder")), "host System extraction")
        blessed = struct.unpack_from(">I", image.read_bytes(), 1024 + 92)[0]
        check(int(info[1]) == blessed, "BootDrive differs from HFS blessing")
        check("1 volumes flushed" in text, log)
        if restart:
            check(re.search(r"version [1-9]\d*, [1-9]\d* blocks", text), "empty overlay")
        check("request " + marker + ": 0" in text, log)
    lines = text.split("\n")
    maps = [s for s in lines if s.startswith(("[boot] stage", "[boot] map", "[boot] packs", "[boot] trap",
                                              "[Executor] extension ", "[Executor] components:"))]
    check(sum(s.startswith("[boot] stage") for s in maps) == 3, "missing startup stage")
    check(any(s.startswith("[boot] trap ") for s in maps), "no extension trap changes traced")
    resources = {s for s in lines if s.startswith("[boot] system ")}
    check(any(" builtin " in s for s in resources), "no substitutions traced")
    return info[2], maps, resources


def keys(rows):
    return {tuple(s.split()[2:4]) for s in rows}


for version in ("7.6.1", "8.6"):
    if not (library / ("boot-" + version + ".img")).is_file():
        sys.exit(77)
    gestalt, maps, loads = boot(version, "reference")
    other, sequence, actual = boot(version, "direct")
    check(gestalt == other and maps == sequence, "startup sequence or Gestalt differs")
    # Finder can open a hidden window for the extra executor volume.
    # Compare every observed payload for each common key, independent of load order.
    common = keys(loads) & keys(actual)
    print("Gestalt", gestalt, "shared resources", len(common), "delta", sorted(loads ^ actual))
    check(not (keys(loads ^ actual) & common), "resource origin, size or bytes differ")
    allowed = {"[boot] system 43444546 0 builtin 10 37864f5b"} if version == "7.6.1" else set()
    check((loads ^ actual) <= allowed, "unexpected resource delta")
    boot(version, "direct", restart=True)


def reject(image, data, reason):
    before = sha(image)
    r = subprocess.run([binary, "--direct-system", "--data", data, "--system", image,
                        "--timeout", "10"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       env=dict(os.environ, QT_QPA_PLATFORM="offscreen"), timeout=15)
    check(r.returncode in (1, 2) and reason in r.stdout, r.stdout[-500:])
    check(sha(image) == before, "wrote to rejected image")
    print("Rejected", reason.decode())


# Mutate only fresh test fixtures. Keep the working restart captures intact.
bad = root / "unblessed.img"
shutil.copyfile(library / "boot-7.6.1.img", bad)
with bad.open("r+b") as f:
    f.seek(1024 + 92)
    f.write(bytes(4))
reject(bad, root / "unblessed", b"no mounted blessed volume")
direct = root / "7.6.1-direct"
broken = root / "broken"
overlay, = (direct / "data/direct-system/overlays").glob("*.overlay")
target = broken / "direct-system/overlays" / overlay.name
target.parent.mkdir(parents=True)
target.write_bytes(b"bad overlay")
reject(direct / "boot.img", broken, b"not an overlay of format 1")
