# Downloading classic Mac software with macfetch

Run [macfetch.py](../tools/macfetch/macfetch.py) from the repository root
with Python 3. It uses the standard library. Choose a starting point based
on what you already have.

| Goal | Command |
|---|---|
| Install one product already in the project | Follow [Provisioning](Provisioning.md). A bake fetches its own pinned media on demand. |
| Browse interactively | `python3 tools/macfetch/macfetch.py tui` |
| Find a file and download it once | `search`, then `info` and `get` |
| Make a repeatable download | `pin` the file in a manifest, then `provision` that manifest |
| Verify original magazine CDs and write library records | `python3 provisioning/cds.py` (add `--fetch` to download missing media and covers) |

## Find a file

```bash
M=tools/macfetch/macfetch.py
python3 "$M" search hypercard 2.4
python3 "$M" info 1
python3 "$M" get 1
```

Replace `1` with the result you want. The first search builds a local
filename index from the Garden mirrors, Internet Archive and Info-Mac.
Later searches use the cache. Run `python3 "$M" update` to refresh it.
The cache lives under `${XDG_CACHE_HOME:-$HOME/.cache}/macfetch`.

For titles and descriptions, search the Macintosh Garden website directly.

```bash
python3 "$M" garden codewarrior pro 4
python3 "$M" page 1
python3 "$M" info 3
```

Here `1` selects a title and `3` selects a file on that page. Each search
or page replaces the saved results, shared across shells. Check the file
before using its number with `get` or `pin`. Use `page --refresh 1` while
the title results are current to bypass a cached page.

## Pin and verify one file

A manifest records the expected bytes and where to find them. This example
uses a private working directory and the same Internet Archive identifier
as the project's CodeWarrior Pro 4 Tools CD. Provisioning downloads about
670 MB if the ISO is absent.

```bash
M=tools/macfetch/macfetch.py
work=$(mktemp -d)
python3 "$M" pin --ia cwpro4/CW4MACTOOLS.ISO --dir dev -m "$work/media.json"
python3 "$M" provision "$work/media.json" -o "$work/files"
python3 "$M" provision "$work/media.json" -o "$work/files"
```

The second run should report `ok` for `dev/CW4MACTOOLS.ISO`. An existing
manifest needs no search index. You can also pin a file result by number,
use `--url URL` (downloads to compute the digest), or use `--file PATH`
to hash local media. A local pin records no source path and copies no
bytes. Place the original at the expected destination yourself.

### Where the bytes go

- The storage root is `${MACEMU_STORAGE:-$HOME/storage}`.
- `provision` chooses `-o`, then the manifest's `out`, then `downloads`.
  Relative values resolve under the storage root. For a directory in your
  checkout, use an absolute path such as `"$PWD/media"`. The separate
  `get -o` command takes a filesystem path directly.
- Each entry appends `dir` and then `as` (or `name` if there is no `as`).
  [The project manifest](../provisioning/media.json) sets `out` to `.`.
  A bake looks up `Apple Legacy Recovery.iso` by its original `name`, but
  reads it from `images/apple-legacy-recovery.iso` under the storage root.

To add a product, review the pin in a scratch manifest first. Then pin
the selected file with `-m provisioning/media.json --dir downloads/dev`
(or the appropriate category). Check the diff. Reusing a destination
replaces its pin. Reference the original `name` in the
[bake recipe](Provisioning.md#bakepy).

### Reading a provisioning run

`python3 tools/macfetch/macfetch.py provision provisioning/media.json`
processes **the entire catalogue**, including large CDs and local-only
items. Use it to populate or audit a full collection. It can download
and replace files during the audit.

| Result | Meaning |
|---|---|
| `ok` | Existing size and MD5 match, along with SHA-256 when pinned. |
| `fetched` | A source supplied matching bytes. The verified `.part` file replaced the destination. |
| `MISSING` | No download source is recorded. Check the printed path and digest of your local copy. |
| `FAILED` | The pin lacks size or MD5, or every source failed. Inspect the preceding errors and verify the release before changing a pin. |

Any missing or failed entry makes the command exit 1. Fix the affected
inputs and rerun the same command. Matching files are reused.
