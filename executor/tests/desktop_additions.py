"""Direct HFS additions on disposable copies of the curated library.

Pass executor-desktop, a library with enlarged boot images, and an output
directory. Keep screenshots and logs. Use the disk records for OS selection.
"""
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


binary, library, output = map(Path, sys.argv[1:])
output.mkdir(parents=True, exist_ok=True)
work = Path(tempfile.mkdtemp(dir=output)).resolve()
print("Captures", work, flush=True)
disks = ["boot-7.6.1", "boot-8.6", "productivity", "creative", "creative-8"]
before = {}


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


for disk in disks:
    img = library / (disk + ".img")
    if not img.is_file():
        sys.exit(77)
    for src in (img, img.with_suffix(".img.json")):
        shutil.copyfile(src, work / src.name)
    before[work / img.name] = digest(img)


def boot(os_version, machine, step, disks, launch=None, conflict=False):
    folder = work / machine
    folder.mkdir(exist_ok=True)
    log = folder / (step + ".log")
    args = [binary, "--direct-system", "--system", work / f"boot-{os_version}.img",
            "--data", folder / "data", "--request", "volumes", "--size", "800x600", "--scale", "1",
            "--screenshot", folder / (step + ".png"), "--screenshot-delay", "3", "--quit"]
    if os_version == "8.6":
        args.append("--ppc")
    for disk in disks:
        args += ["--disk", work / (disk + ".img")]
    # This seed has an empty data fork. A user edit must survive reinstall.
    marker = "Macintosh HD:System Folder:Preferences:Embedding Preferences"
    op = {"insert": "touch", "repeat": "verify-touch", "return": "verify-touch"}.get(step)
    if op:
        args += ["--request", f"{op} {marker}"]
    if launch:
        args += ["--request", "launch " + launch]
    with log.open("wb") as out:
        proc = subprocess.run(args, env=dict(os.environ, QT_QPA_PLATFORM="offscreen"),
                              stdout=out, stderr=subprocess.STDOUT, timeout=60)
    text = log.read_text(errors="replace")
    if conflict:
        if proc.returncode != 1 or "[additions] conflicting" not in text or "installed," in text:
            raise RuntimeError(log)
    elif (proc.returncode or "Finder is in its event loop" not in text
          or 'request volumes: ["Macintosh HD"' not in text
          or (op and f"request {op} {marker}: 0" not in text)
          or (launch and f"request launch {launch}: 0" not in text)):
        raise RuntimeError(log)
    print(machine, step, next(line for line in text.splitlines() if line.startswith("[additions]")), flush=True)
    return text


for version in ("7.6.1", "8.6"):
    for step in ("insert", "repeat", "remove", "return"):
        present = step != "remove"
        launch = "Productivity:Microsoft Works 4.0b ƒ:Microsoft Works 4.0" if step == "return" else None
        text = boot(version, version, step, ["productivity"] if present else [], launch)
        count = 168 if step == "insert" else 0
        if f"[additions] {count} installed," not in text or ("Microsoft OLE Extension: INIT" in text) != present:
            raise RuntimeError((version, step))
        if step in ("remove", "return"):
            action = "enabled" if present else "disabled"
            if f"Microsoft OLE Extension: {action}\n" not in text:
                raise RuntimeError((version, step, action))

text = boot("7.6.1", "creative", "photoshop", ["creative"], "Creative:Adobe Photoshop 4.0 ƒ:Adobe Photoshop® 4.0")
if "[additions] 217 installed," not in text:
    raise RuntimeError("Creative additions")

for pair in (["productivity", "creative-8"], ["creative-8", "productivity"]):
    boot("8.6", "conflict", pair[0], pair, conflict=True)

for path, original in before.items():
    if digest(path) != original:
        raise RuntimeError(f"base changed: {path}")
