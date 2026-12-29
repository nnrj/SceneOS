# Application packages and side-by-side runtimes

Start from the repository with `.\run.ps1` and a mounted data disk. Run these
commands inside SceneOS Terminal. Ordinary media contain two unit converter
packages. Installation and execution are explicit.

```sh
pkg check /share/units1.spk
pkg install /share/units1.spk
pkg run units 1 mi km
pkg install /share/units2.spk
pkg run units 68 f c | cat
pkg versions units
pkg deps units
pkg rollback units
pkg run units=2 100 c f
pkg list
pkg use units 2
```

Release 1 uses a four-argument interface in `scene-units@1` with m, km, mi,
ft, kg and lb. Release 2 uses a structure in `scene-units@2` and adds c, f
and k. Expect 1.609344, 20 and 212. After rollback the one-off invocation of
release 2 leaves `units 1` in `pkg list`. Use `pkg use` for persistent changes.
Duplicate releases fail installation. Inspect installed releases via
`pkg versions` and actual sources via `pkg deps NAME[=VERSION]`. Usage errors
return 2, link and store errors 126. Normal application return passes through.
The converter uses calc's range and six-decimal rounding for general calculations.

## Packaging and import

Build on the host in the repository. These commands pack a different identity
for the converter and require a new output file.

```powershell
python tools/scenectl.py build
python tools/package.py distance 1 build/dev/bin/units1.elf build/dev/distance.spk --lib scene-units@1=build/dev/bin/scene-units@1.elf --bind scene-c@1=system
.\run.ps1 --package build/dev/distance.spk
```

In Terminal run `pkg check /share/input.spk`. After checking its source, run
`pkg install /share/input.spk` and `pkg run distance 1000 m km` for 1.
The host adds the package to the read-only archive without changing an existing
data disk. `scenectl.py image --package FILE` also supports import. Packages can
come from `/data`. Regular FAT files have no direct execution permission.

- Inputs must follow the [startup contract](../api/runtime-linking.md).
  Repeat `--lib NAME=FILE` and `--store NAME=FILE` for the logical private lib
  directory and private side-by-side store. Pin an identity and tier via
  `--bind NAME=lib|store|user|system`. A missing pin fails without fallback.
- Build a runtime separately with
  `python tools/package.py scene-units@1 1 build/dev/bin/scene-units@1.elf build/dev/runtime.spk --library`.
  User runtimes are installed separately per SONAME. Package release numbers
  are independent of the ABI major.
- `pkg check` and installation handle dependencies, relocations, protection
  and entry validation without calling constructors. CRC32 detects corruption.
  There is no publisher authentication, application sandbox or system ACL.
  Only run trusted software. Apps have ordinary file and IPC access and can
  change other data on this single-user volume. Installation stays offline.
  System PIEs always resolve against the boot archive.

## Transactions and acceptance

Records form a contiguous hexadecimal sequence beginning at
`/data/Packages/NAME/00000001.SPK`. Stable [filesystem](../api/storage.md)
reads exclude writers. Run and dependency queries observe the store directory
and each consulted history before reading, then validate them after loading.
The store observation covers missing optional dependencies. Redirects elsewhere
do not invalidate the snapshot. Installation, switching and rollback keep their
volume-wide revision checks. Only the private staging file receives writes before
a single PUBLISH activates a complete package or a selection of an old one.
Failure discards the stage by descriptor. An interruption can leave an
unpublished `/data/????????.PKG` or an empty directory. Neither activates a
release. Remount and inspect `pkg list` after an ambiguous final flush.
History retains up to 1024 records per identity. Manually damaging or
removing records can prevent loading.

`python tools/scenectl.py smoke --packages --cpus 4 --ahci-disk --timeout 75`
uses real commands on isolated `packages-test.raw`. Filling a pipe pauses
`pkg deps` just after reading a user library. Creating and deleting a file
outside the store allows the query to finish. Rewriting the same first byte
in that library must reject the query with exit 126. Check installation,
validation, switches, rollback, damaged or incomplete upgrades, conflicts
and coexistence. The host checks both FATs, the directory tree and exact
contents of each package and selection. It simulates interruption after the
new destination entry reaches disk with a two-sector undo record. Reboot must
restore the original selection, run both programs and roll back to a user
runtime. Recheck cluster reachability, journal cleanup, process and file
reclamation. Exercise ordinary commands via `--console` or `--headless`.
Physical power loss and devices ignoring flushes remain untested.
