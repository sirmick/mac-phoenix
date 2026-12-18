"""Inventory the final HFS disk after alias removal. One package per software disk."""
import argparse
import hashlib
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "provisioning"))
from aliases import HfsVolume  # noqa: E402
from make_disk import ADDITIONS, STARTUP_KEPT  # noqa: E402


def activation_for(path):
    root, _, name = path.partition(":")
    if root.casefold() == "preferences":
        return "seed"
    if root.casefold() == "fonts":
        return "font"
    if root.casefold() == "extensions" and name.encode("mac_roman").lower() in STARTUP_KEPT:
        return "startup"
    return "support"


def manifest(image, package, systems):
    volume = HfsVolume(image)
    files = []
    try:
        prefix = volume.name + ":" + ADDITIONS.decode("mac_roman") + ":"
        for fid, rec in volume.files.items():
            source = volume.path_of(rec["parent"], rec["name"])
            if not source.startswith(prefix):
                continue
            path = source[len(prefix):]
            activation = activation_for(path)
            entry = dict(path=path, activation=activation, restart=activation in ("font", "startup"),
                         finder=(rec["type"] + rec["creator"]).hex(), flags=rec["flags"])
            for name, read in (("data", volume.data_fork), ("resource", volume.resource_fork)):
                data = read(rec, fid)
                if len(data) != rec["data" if name == "data" else "rsrc"][1]:
                    raise ValueError(f"{image}: truncated {name} fork of {path}")
                entry[name] = dict(size=len(data), sha256=hashlib.sha256(data).hexdigest())
            files.append(entry)
    finally:
        volume.f.close()
    # CPU availability and fat binary preference are independent. The current
    # snapshots have no per-package preference constraint.
    return dict(version=1, package=package, systems=systems, requires=[], cpu="any",
                preference="any", files=sorted(files, key=lambda f: f["path"]))


def write_manifest(image, record, directory):
    result = manifest(image, image.stem, record["systems"])
    directory.mkdir(parents=True, exist_ok=True)
    dest = directory / (image.name + ".additions.json")
    dest.write_text(json.dumps(result, ensure_ascii=False, indent=1) + "\n", encoding="utf-8")
    print(f"{dest}: {len(result['files'])} files")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, help="output directory for the manifest files")
    parser.add_argument("images", type=Path, nargs="+", help="application images with library records")
    args = parser.parse_args()
    for path in args.images:
        record = json.loads(Path(str(path) + ".json").read_text())
        if "system" not in record:
            write_manifest(path, record, args.directory)
