"""Read-only preflight for a fresh Executor HFS boot image and disk manifests."""
import argparse
import json
import struct
from collections import defaultdict
from pathlib import Path

from additions_manifest import HfsVolume, activation_for
from make_boot_disk import DROP, DROP_CREATORS, POLICY, SYSTEM_SUBFOLDER_DROP, policy_names
from make_disk import NOT_ADDED, NOT_FOR_EXECUTOR, STARTUP_FOLDERS, STARTUP_TYPES
from rsrc import parse_resource_fork


EXCLUDED_ROOTS = {s.lower() for s in STARTUP_FOLDERS | NOT_ADDED | SYSTEM_SUBFOLDER_DROP}
EXCLUDED_NAMES = {s.lower() for s in NOT_FOR_EXECUTOR} | {s.encode("mac_roman").lower() for s in DROP}


def boot_info(image):
    """Read the blessing, System version and allocation geometry from the actual disk."""
    v = HfsVolume(image)
    with v.f:
        blessed, = struct.unpack(">I", v._read(1024 + 92, 4))
        if not blessed or blessed not in v.dirs:
            raise ValueError("no blessed System Folder")
        prefix = v.path_of(*v.dirs[blessed]) + ":"
        existing = set()
        version = None
        for fid, rec in v.files.items():
            path = v.path_of(rec["parent"], rec["name"])
            if path.startswith(prefix):
                existing.add(path[len(prefix):].casefold())
            if rec["parent"] == blessed and rec["name"] == b"System":
                resources = parse_resource_fork(v.resource_fork(rec, fid))
                vers = resources.get(("vers", 1), (None, b""))[1]
                version = {b"\x07\x61": "7.6.1", b"\x08\x60": "8.6"}.get(vers[:2])
        if not version:
            raise ValueError("expected a curated 7.6.1 or 8.6 System")
        free, = struct.unpack(">H", v._read(1024 + 34, 2))
        return version, existing, v.block, free * v.block


def check_entry(entry, allowed, denied):
    path = entry["path"]
    parts = path.encode("mac_roman").split(b":")
    name = parts[-1]
    if any(not part or len(part) > 31 for part in parts):
        raise ValueError(f"invalid HFS destination {path!r}")
    if (parts[0].lower() in EXCLUDED_ROOTS or name in denied
            or any(part.lower() in EXCLUDED_NAMES for part in parts)):
        raise ValueError(f"excluded destination {path}")
    finder = bytes.fromhex(entry["finder"])
    if len(finder) != 8:
        raise ValueError(f"invalid Finder type or creator for {path}")
    activation = activation_for(path)
    if entry["activation"] != activation or entry["restart"] != (activation in ("font", "startup")):
        raise ValueError(f"wrong activation class for {path}")
    if finder[4:] in DROP_CREATORS:
        raise ValueError(f"excluded creator for {path}")
    if activation == "startup":
        if name not in allowed or finder[:4] != b"INIT":
            raise ValueError(f"unapproved startup file {path}")
    elif finder[:4] in STARTUP_TYPES:
        raise ValueError(f"unapproved startup file {path}")
    for fork in ("data", "resource"):
        record = entry[fork]
        if record["size"] < 0 or len(bytes.fromhex(record["sha256"])) != 32:
            raise ValueError(f"invalid {fork} fork for {path}")


def resolve(manifests, boot, cpu, preference, disabled=()):
    """Resolve supplied disks as a set. No install order or latest-timestamp wins."""
    system, existing, block, free = boot
    if cpu == "68k" and (system == "8.6" or preference == "ppc"):
        raise ValueError("PowerPC required by the selected System or preference")
    version = 0x0761 if system == "7.6.1" else 0x0860
    allowed = policy_names(POLICY, version)
    denied = policy_names(POLICY, version, denied=True)
    packages = {}
    for m in manifests:
        key = m["package"]
        if m["version"] != 1 or not key or key in packages:
            raise ValueError(f"unsupported or duplicate manifest for {key}")
        packages[key] = m
    unknown = set(disabled) - packages.keys()
    if unknown:
        raise ValueError(f"unknown disabled packages {sorted(unknown)}")
    selected = sorted(packages.keys() - set(disabled))
    by_path = defaultdict(list)
    for key in selected:
        m = packages[key]
        if (system not in m["systems"] or m["cpu"] not in ("any", cpu)
                or m["preference"] not in ("any", preference)):
            raise ValueError(f"{key} incompatible with {system}, {cpu}, {preference} preference")
        missing = set(m["requires"]) - set(selected)
        if missing:
            raise ValueError(f"{key} requires {sorted(missing)}")
        seen = set()
        for entry in m["files"]:
            check_entry(entry, allowed, denied)
            dest = entry["path"].casefold()
            if dest in seen:
                raise ValueError(f"duplicate destination in {key}: {dest}")
            seen.add(dest)
            by_path[dest].append((key, entry))

    files, conflicts, preserved = [], [], []
    needed = 0
    for dest, choices in sorted(by_path.items()):
        first = choices[0][1]
        path = first["path"]
        if dest in existing:
            preserved.append(path)
            continue
        # Include type, creator and flags. Two matching forks alone do not
        # imply the Finder will open the same application.
        if any({**entry, "path": path} != first for _, entry in choices[1:]):
            conflicts.append(dict(path=path, candidates=[key for key, _ in choices]))
            continue
        files.append(dict(first, owners=[key for key, _ in choices]))
        for fork in ("data", "resource"):
            needed += -(-first[fork]["size"] // block) * block
    return dict(system=system, cpu=cpu, preference=preference, packages=selected,
                files=files, preserved=preserved, conflicts=conflicts,
                free_bytes=free, minimum_fork_bytes=needed, shortfall=max(0, needed - free))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("boot", type=Path)
    parser.add_argument("manifests", type=Path, nargs="*")
    parser.add_argument("--cpu", choices=["68k", "ppc"])
    parser.add_argument("--prefer", choices=["68k", "ppc"])
    parser.add_argument("--disable", action="append", default=[], metavar="PACKAGE")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args()
    try:
        boot = boot_info(args.boot)
        cpu = args.cpu or ("ppc" if boot[0] == "8.6" else "68k")
        plan = resolve([json.loads(p.read_text(encoding="utf-8")) for p in args.manifests],
                       boot, cpu, args.prefer or cpu, args.disable)
    except (ValueError, KeyError, OSError, TypeError) as exc:
        parser.error(str(exc))
    if args.json:
        print(json.dumps(plan, ensure_ascii=False, indent=1))
    else:
        print(f"{plan['system']} {cpu}: {len(plan['files'])} files, {len(plan['preserved'])} preserved, "
              f"{len(plan['conflicts'])} conflicts")
        print(f"Resolved forks need at least {plan['minimum_fork_bytes']:,} bytes, "
              f"{plan['free_bytes']:,} free (excludes catalog growth and receipt)")
        for conflict in plan["conflicts"]:
            print(f"  {conflict['path']}: {', '.join(conflict['candidates'])}")
    return int(bool(plan["conflicts"] or plan["shortfall"]))


if __name__ == "__main__":
    raise SystemExit(main())
