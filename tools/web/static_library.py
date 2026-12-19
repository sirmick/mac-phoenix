#!/usr/bin/env python3
"""Copy explicitly selected raw images into a static site and write library.json.

    tools/web/static_library.py SITE BOOT.img [SOFTWARE.img ...]

Use a private directory. Each image must have its make_library.py .json
record. Only include material you intend to serve. Existing image directories
are retained, so old bookmarks can continue to resolve their exact bases.
"""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
from urllib.parse import quote


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("site", type=Path)
    parser.add_argument("images", type=Path, nargs="+")
    args = parser.parse_args()
    if len(set(p.name for p in args.images)) != len(args.images):
        parser.error("each disk must have a distinct filename")
    library = []
    for image in args.images:
        record = json.loads(Path(str(image) + ".json").read_text())
        with image.open("rb") as f:
            digest = hashlib.file_digest(f, "sha256").hexdigest()
        dest = args.site / "disks" / digest / image.name
        dest.parent.mkdir(parents=True, exist_ok=True)
        if not dest.exists():
            tmp = dest.with_suffix(dest.suffix + ".part")
            shutil.copyfile(image, tmp)
            tmp.replace(dest)
        with dest.open("rb") as f:
            if hashlib.file_digest(f, "sha256").hexdigest() != digest:
                raise ValueError(f"{dest}: wrong bytes for content ID")
        entry = {k: record[k] for k in ("title", "note", "tags", "items", "systems") if k in record}
        library.append(dict(entry, sha256=digest, size=dest.stat().st_size,
                            url=quote(dest.relative_to(args.site).as_posix())))
    catalog = args.site / "library.json"
    tmp = catalog.with_suffix(".json.part")
    tmp.write_text(json.dumps(library, ensure_ascii=False, indent=1) + "\n", encoding="utf-8")
    tmp.replace(catalog)
    print(f"{catalog}: {len(library)} disks")


if __name__ == "__main__":
    main()
