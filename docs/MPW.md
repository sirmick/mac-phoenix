# MPW on Executor

`tools/mpw/mpw` runs Apple's Macintosh Programmer's Workshop (MPW 3.4.2 from
E.T.O. #22: SC, SCpp, Link, Rez, Asm, Make and the 68k libraries, Open
Transport glue included) inside a headless Executor session, so 68k Mac
code builds from the host's command line. Guest test programs (MPW tools
that drive a Toolbox subsystem and print what they find) are built this way.

## Compile and run a C program

Run these commands from the repository root on Linux. For an interactive
CodeWarrior desktop, use the [development disks](Provisioning.md#the-system-and-development-disks).
The CLI uses a separate headless guest. It needs a [build](Install.md) of
`build/mac-phoenix` with Executor and BridgeAgent, Python 3 and GNU
`cp` with `--reflink=auto`. Running Executor with prepared disks needs no ROM.

| What you have | Next step |
|---|---|
| `mpw.img` and `tests-7.5.5.img` in `${MACEMU_STORAGE:-$HOME/storage}/images` | Go straight to the test or the example below. |
| Installed snapshots in `baked/` | Run `tools/mpw/mpw setup` to build those two images. |
| Only installer media | Start with [provisioning](Provisioning.md). Setup invokes the image builder and expects the snapshots to exist. See [disk dependencies](#disk-dependencies). |

For a single automated check, run
[`bash tests/test_mpw_toolchain.sh`](../tests/test_mpw_toolchain.sh).
It starts a private session, compiles, runs, checks errors, rebuilds and
cleans up. Expect `=== 0 failed ===`. Exit 77 means a prerequisite was
missing and the test skipped.

To try the same cycle interactively, use the default Apple toolchain.

```bash
mpw=tools/mpw/mpw
host="${MPW_STATE:-$HOME/.cache/mac-phoenix/mpw}/host"
"$mpw" build tests/guest/mpw-hello
mkdir -p "$host/run"
cp tests/guest/mpw-hello/build/hello.bin "$host/run/"
"$mpw" run -C "$host/run" 'hello.bin a "b c"'
```

```text
hello from MPW [a] [b c]
file round trip ok
```

[hello.c](../tests/guest/mpw-hello/hello.c) prints its arguments, writes
`hello.out` and reads it back. Look in `$host/run` for that file. The
copy exercises both directions of the MacBinary conversion. `run -C`
requires a path inside the session's Host volume.

```bash
"$mpw" run -C "$host/run" 'hello.bin fail' || echo "exit $?"  # exit 7
"$mpw" status
"$mpw" stop
```

### Adapt the example

Copy [hello.c](../tests/guest/mpw-hello/hello.c) and
[build.mpw](../tests/guest/mpw-hello/build.mpw) into a uniquely named
project directory. Edit the host sources, run `tools/mpw/mpw build DIR`
and copy the new product into the run directory each time. Projects with
the same final directory name share a guest mirror.

- `SC` compiles the C source. `Link -t MPST` makes an MPW command.
  When renaming it, change both the linker's `-o` and `# products:`.
  The latter names the guest file. The wrapper adds `.bin` on export.
- For a Finder application, follow [the suite build](../tests/guest/suite/build.mpw)
  and [fat applications](#fat-applications). Launch the application through
  Finder or the bridge. The `run` command above executes MPW commands.
- When a build fails, check the host file and line reported by the CLI.
  For startup failures inspect `emulator.log` in the session directory.
  Stop and restart the session after rebuilding the source disks.

### Disk dependencies

[mpw.img](../provisioning/images/mpw.json) uses MPW 3.4.2, the ASLM SDK
and MPW-GM's newer interfaces. [mpw-cw.img](../provisioning/images/mpw-cw.json)
uses CodeWarrior Pro 4 and ToolServer 3.4.1 with the same SDK and newer
interfaces. Both use [tests-7.5.5.img](../provisioning/images/tests-7.5.5.json)
by default. Recreating the ASLM and MPW 3.4.2 snapshots needs local
`eto/eto22.toast` under the storage root ([media pin](MacFetch.md)).
The CodeWarrior compiler itself comes from the public Tools CD.
`tools/mpw/mpw setup --toast PATH` is a separate legacy route that makes
the Apple MPW disk directly from the CD. Supply the System disk separately.

### Build only the compiler prerequisites

If you already have the disks, skip this section. Starting after the
[7.6.1 walkthrough](Provisioning.md#build-mac-os-761), the following
additional bakes supply the default service. These follow the dependencies
in [bases.json](../provisioning/bases.json). The build layers are assembled
automatically when a bake uses them.

Even the 68k compiler disk includes MPW-GM's headers. That bake runs on
`tools-8.6`, which includes CarbonLib from a 9.0.4 bake. To recreate those
snapshots, provide a PowerPC ROM at `roms/g3.rom` under the storage root
and check the [media manifest](../provisioning/media.json) for the 8.6
and 9.0.4 CDs as well as E.T.O. #22.

```bash
# Run in a subshell so the first failure stops the sequence.
(
  set -e
  for recipe in os-7.5.5 open-transport-1.1.2 network-dhcp-7.5.5 \
      macperl-5.2.0r4-68k frontier-5.0.1 mpw-3.4.2 aslm-sdk-2.0 \
      os-8.6 stuffit-expander-6.0.1 os-9.0.4 carbonlib-1.6 mpw-gm
  do
    python3 provisioning/bake.py "$recipe"
  done
  tools/mpw/mpw setup
)
```

For CodeWarrior, add its compiler and ToolServer snapshots before setup.

```bash
python3 provisioning/bake.py codewarrior-pro-4
python3 provisioning/bake.py toolserver-3.4.1
tools/mpw/mpw --toolchain cw setup
tools/mpw/mpw --toolchain cw build tests/guest/suite -o /tmp/cw
tools/mpw/mpw --toolchain cw stop
```

## How it works

* **The session.** `mpw start` (or the first command that needs it) boots
  Executor (`--headless-http`, port 18390) on a copy of `tests-7.5.5.img`
  (`mpw-service-7.5.5.img`, so the original image is never mounted
  read-write; made again when the source is newer) with a scratch copy of
  the MPW disk (`~/storage/images/mpw.img`, volume "MPW") and a private Host
  volume (`~/.cache/mac-phoenix/mpw/host`). It is ready when BridgeAgent
  has said hello and ToolServer answers, about 7 s. It stays up until
  `mpw stop`. `mpw start --core mame-68k` and `--emu=FLAG` (repeatable,
  e.g. `--emu=--no-executor-ot`) pass on to the emulator, which is
  `build/mac-phoenix` unless `MACPHOENIX_BINARY` names another.
* **Commands.** ToolServer is MPW's headless command server. A command is
  written to a script file in `Host:.mpw:`; a wrapper sent to ToolServer as
  a 'misc'/'dosc' Apple Event (BridgeAgent, `POST /api/exec`) runs it as a
  sub-script (its `Exit` ends only itself) with its output to a file, then
  echoes `{Status}`. Through the bridge trap (docs/CommandBridge.md) that
  is one request, answered when the script is done, however long it takes.
  Commands are serialized with a lock.
* **Projects.** `mpw build DIR` mirrors DIR into `Host:<name>:` (text files
  UTF-8 → MacRoman and LF → CR, by extension; others as they are; unchanged
  files untouched so Make sees the right dates), runs `build.mpw` there with
  `{Exit}` 1, or `Make -f MakeFile` and its output. Products named on a
  `# products: NAME ...` line come back as MacBinary in `DIR/build/` (or
  `-o OUTDIR`).
* **Messages.** MPW's `File "x.c"; line 12 #Error: ...` lines are repeated as
  `DIR/x.c:12: Error: ...` for editors.
* **Files in the Host volume.** A plain host file is a TEXT file; `NAME.bin`
  in MacBinary is the Mac file it holds (both forks, its type and creator),
  so a built tool copied back in runs as `NAME.bin`. A file the guest gives
  a resource fork or a type is kept as `NAME` plus `%NAME` (AppleDouble).

## Things to know

* **The Apple Shared Library Manager SDK** (ASLM 2.0, E.T.O. #22's
  Past&Future:Archive; the `aslm-sdk-2.0` snapshot) is on both MPW disks and
  on dev-tools-system-7: `LibraryManager.h`, `LibraryManagerClasses.h`,
  `LibraryManagerUtilities.h`, `MPWSharedLibs.h` in `{CIncludes}` (the Pascal
  and Rez ones in `{PInterfaces}`, `{RIncludes}`), the SC glue
  (`LibraryManager.o`, `.n.o`, debug builds, `MPWLibs.cl.o`...) in
  `{Libraries}`, `LibraryManagerPPC.o` in `{PPCLibraries}`, LibraryBuilder,
  BuildSharedLibrary and the other ASLM tools in `MPW:Tools`; the whole SDK
  (Developer's Guide, 2.0 Supplement, examples, debugging tools) under
  `{MPW}:Interfaces&Libraries:ASLM 2.0:`. Read a header from the host with
  `mpw run 'Catenate "{CIncludes}LibraryManager.h"'`.

* **`-model far`** for anything linked with Apple's OT glue (32-bit
  references), on both SC and Link.
* **Library order:** `Stubs.o` last, if at all (`IntEnv.o` covers it).
* **One session per state directory.** Tests run their own (`MPW_STATE`,
  `MPW_PORT`, `MPW_SYSTEM`); see `tests/test_mpw_toolchain.sh`. `MPW_OS=7.6.1`
  runs the session on `tests-7.6.1.img` instead of 7.5.5's (`ot_executor_761`).
  `MPW_OWNER_PID` (the tests set their own PID) stops the session once that
  process is gone, so a test ctest kills at its timeout leaves no emulator
  holding its port.
* `emulator.log` in the state directory has Executor's output; a CPU crash
  ends the command with an error rather than a timeout.
* **MPW C swaps `'\r'` and `'\n'`** (`'\n'` is 13): compare key codes and
  bytes from elsewhere by number.

## Fat applications

MPW 3.4.2's PowerPC compiler and linker (`MrC`, `PPCLink`) are fat tools,
so they run in the 68k session too, and one build makes an application
with both kinds of code (`tests/guest/suite/build.mpw`, MacPhoenixSuite):

1. `SC` + `Link -t APPL` (`MacRuntime.o IntEnv.o StdCLib.o Interface.o`)
   make the 68k application, `NAME.68k`.
2. `MrC` + `PPCLink` (`InterfaceLib StdCLib` from `{SharedLibraries}`,
   `StdCRuntime.o PPCCRuntime.o`) write the PowerPC fragment into the data
   fork of `NAME`.
3. `Rez -a` adds to `NAME`: `include "NAME.68k";` (its CODE and the rest),
   a `'cfrg' (0)` entry (`kPowerPC, kFullLib, ..., kIsApp, kOnDiskFlat,
   kZeroOffset, kWholeFork`; this `CodeFragmentTypes.r` wants the entry
   without `regularEntry`) and a `SIZE`.

A 68k Mac runs the CODE resources, a Power Mac the fragment. Both need
`QDGlobals qd;` defined by the application.

## Mac OS 9's interfaces

Both MPW disks carry Universal Interfaces 3.3.2 too, in
`MPW:Interfaces&Libraries:Universal Interfaces 3.3.2` (MPW-GM's, Dec 2000:
the `mpw-gm` snapshot, public media; `provisioning/images/mpw.json`,
`mpw-cw.json`). They have what the disk's own (E.T.O. #22's, 1996) lack:
Mac OS 8.5–9's calls, the HFS Plus ones among them (`FSRef`,
`FSCreateFileUnicode`, `FSOpenFork`...; 68k glue through `_HFSDispatch`,
InterfaceLib stubs for PowerPC). A line `# interfaces: 3.3.2` in
`build.mpw` (or `mpw build|run --interfaces 3.3.2`) points `{CIncludes}`,
`{RIncludes}`, `{PInterfaces}`, `{Libraries}`, `{CLibraries}`,
`{PPCLibraries}`, `{SharedLibraries}` & co. there for that build; the tools
stay MPW 3.4.2's (MPW-GM's own are PowerPC-only). SC has no `long long`:
the `SInt64` arguments are structs (`tests/guest/hfsplus/MakeLongNames.c`).

## CodeWarrior

`--toolchain cw` (or `MPW_TOOLCHAIN=cw`) runs CodeWarrior Pro 4's MPW:
ToolServer 3.4.1, Metrowerks' compilers and linkers as MPW tools (`MWC68K`,
`MWCPPC`, `MWLink68K`, `MWLinkPPC`; `MWPascal68K`/`PPC` are PowerPC-only and
don't run in the 68k session) and Apple's `Link`, `PPCLink`, `Rez` and the
rest. The compiler tools come from the CodeWarrior Pro 4 Tools CD. See
[disk dependencies](#disk-dependencies) for the additional SDK and System.

* **The disk** (`provisioning/images/mpw-cw.json`, built by `mpw --toolchain
  cw setup`): the CD's `CodeWarrior MPW` folder (MPW and
  Interfaces&Libraries, as on the E.T.O. disk) plus what Metrowerks'
  compilers link with, which the IDE install keeps outside it: MSL C
  (headers and libraries) and MacOS Support's libraries, under
  Interfaces&Libraries; and ToolServer.
* **The session** is its own (`~/.cache/mac-phoenix/mpw-cw`, port 18391,
  System copy `mpw-cw-service-7.5.5.img`).
  Commands go to ToolServer 3.4.1, as with Apple's toolchain: the CD's
  installer doesn't install it, but its `Apple Development Tools` folder has
  it (`ToolServer 3.4.1.sit`, the `toolserver-3.4.1` snapshot), and the disk
  has it in the MPW folder. It is launched by path (the System disk has
  Apple's ToolServer too, same creator), and BridgeAgent sends to the
  running process.
* **Variables** set before every command (ToolServer's `StartupTS` sets
  only Apple's): `{HeadersAndLibs}`; `{MWCIncludes}` (the compilers'
  default include folder) is Apple's `{CIncludes}`; `{MSLCommonIncludes}`,
  `{MSLMacIncludes}`, `{MSLLibraries}`, `{MWMacOS68K}`, `{MWRuntime68K}`,
  `{MWRuntimePPC}` name the Metrowerks folders.
* **A project** can have its own `build.cw.mpw`, used instead of
  `build.mpw` with this toolchain. MacPhoenixSuite's
  (`tests/guest/suite/build.cw.mpw`) makes the same fat application:
  `MWC68K -model far` + `MWLink68K` with `MacOS.lib`, `MSL Runtime68K.Lib`,
  `MSL C.68K Fa(4i_8d).Lib`, `MSL SIOUX.68K.Lib`, MathLib68K; `MWCPPC` +
  `MWLinkPPC` (which writes the `cfrg` itself) with InterfaceLib,
  AppleScriptLib, MathLib and the PPC MSL; `Rez` adds the 68k CODE and DATA
  (`include "NAME.68k" not 'cfrg';`) and the SIZE. Its build passes the
  guest suite on the 68k, Executor and PowerPC machines. It also makes
  `MacPhoenixSuiteCFM68K`, the 68k code as a CFM-68K application:
  `MWC68K -model CFMflatdf`, `MWLink68K -xm application -model CFMflatdf`
  with MacOS Common's InterfaceLib and AppleScriptLib stubs (its MathLib is
  PowerPC-only: `MathLibCFM68K (4i_8d).Lib` instead), `MSL
  AppRuntimeCFM68K.Lib`, the CFM-68K MSL C and SIOUX
  (docs/executor/CFM68K.md).

Apple's MPW builds CFM-68K too (tests/guest/clib/build.mpw, CLibTest68K):
`SC -model cfmflat`, then `ILink -model cfmflat` with `NuMacRuntime.o`
and the fat stubs (`{SharedLibraries}StdCLib` has `NuStdCLib` and
`NuIntEnv`). `-xm e` makes a segmented application (code in `'rseg'`),
which Executor doesn't load; linking a library (`-xm s -main %__MAIN`),
`MakeFlat` and an application `'cfrg'` make a flat one, and the segmented
link's `CODE` 0 and 6 (the CFM launch stub) let a 68k Mac with the
Enabler start it.

Things to know: Metrowerks' objects aren't Apple's (`Link` can't read
them, `MWLink68K` brings its own runtime module and wants MSL's); quoted
includes need `-i "`` `Directory` ``"` (the compilers don't search the
current folder); `'\n'` is 13 here too (`-mapcr`, the default).

## Executor fixes it needed

* HFS: a second access path to a fork that is already open shares its
  length and extents (`hfs/hfsFile.cpp`). MPW command substitution
  (`` `Exists ...` ``) writes `MPW.Pipe` through one path and reads it back
  through another; without this, Startup set no `{Commands}`.
* Host volume: closing or flushing a written path stamps the modification
  date (`file/localvolume/localvolume.cpp`). Link zeroes its output's date
  while it works ("assumed to be bad") and relies on the close.
* Host volume: listing a folder after the host deleted a file in it walked
  a vector it was erasing from and aborted the emulator
  (`file/localvolume/simplecnidmapper.cpp`).

## Test

`ctest -R mpw_toolchain_executor`: startup, run, build, the tool, a compile
error, a rebuild after host-side deletes. Skips without the MPW disk.

`ctest -R guest_builds_current`: the committed guest programs
(MacPhoenixSuite, OTTest, BridgeDemo, NotifyTest) are their sources'
builds (built again and compared by `tests/lib/macbinary_same.py`, which
leaves out a PEF's timestamp and the resource map's scratch), and projects
with a `build.cw.mpw` build with CodeWarrior when its disk is there.
