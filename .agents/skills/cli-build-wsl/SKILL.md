---
name: cli-build-wsl
description: "Builds and tests lux's Linux presets in WSL from a Windows host. Use when asked for a Linux, GCC or Clang build, or a WSL build, on Windows."
---

# Linux build in WSL

## 1. Ask for the preset

Ask the user for the toolchain (`gcc`, the default, or `clang`) and the build type (`debug`, the default, or
`release`). The preset is `linux-<toolchain>-<build-type>-dev`. Sanitizer and coverage builds have base presets
only; for those, follow the `cli-build` skill's step 1 and pass the Boost path from the matching `-dev` preset.

## 2. Run WSL commands from a script file

`wsl -- <command>` runs the command through the distro's login shell, which expands `$VARS` and strips quotes
before `bash -c` sees them, whatever quoting PowerShell used. Write each batch of Linux commands to a `.sh` file and
run that file:

```powershell
wsl -d <distro> -- bash /mnt/c/<path-to>/build.sh
```

- `<distro>` is the Ubuntu entry of `wsl --list --verbose` (normally `Ubuntu-24.04`).
- Windows paths map to `/mnt/<drive>/...` with a lowercase drive letter: `C:\dev\x` -> `/mnt/c/dev/x`.
- From the Bash tool (Git Bash), prefix the call with `MSYS_NO_PATHCONV=1` so the `/mnt/c/...` path reaches WSL
  unchanged.

## 3. Preflight

Run this in a script. If anything is missing, stop and point the user to [REFERENCE.md](REFERENCE.md), which
covers the setup:

```bash
command -v ninja g++-14 clang++-19
test -x /usr/local/bin/cmake && echo "cmake: OK" || echo "cmake: MISSING"
ls /usr/local/gcc_sdk/boost_1.89.0/lib /usr/local/clang_sdk/boost_1.89.0/lib | grep -E "lib:|process|url"
```

These paths come from the `linux-*-dev` presets in `CMakeUserPresets.json` (`cmakeExecutable`,
`CMAKE_PREFIX_PATH`).

## 4. Configure, build, test

Build the Windows checkout through `/mnt/c`, with the WSL configuration as it is, in the same script:

```bash
cd /mnt/c/<path-to-repo>
cmake --preset <preset>
cmake --build build/<preset>
ctest --test-dir build/<preset> --output-on-failure -j8
```

- The `-dev` presets keep CPM's dependency sources in `~/cpm_cache` on the Linux filesystem; the build tree stays
  in `build/<preset>` on `/mnt/c`. A clean build deletes `build/<preset>` only.
- A clean `linux-gcc-debug-dev` build takes about 2 minutes.
- To filter tests, use the `cli-run-unit-tests` skill's commands inside the script.

Done when the build exits 0 (warnings are errors) and ctest reports 100% of tests passed.

## Troubleshooting

| Symptom | Cause | Fix |
|---|---|---|
| `CMakeCache.txt directory ... is different` | The build directory was created from another checkout path, or by the Windows build | Delete `build/<preset>` and configure again |
| A variable in the command came out empty | The command went through `wsl -- bash -c` instead of a script file | Use a script file (step 2) |
| `bash: C:/Program Files/Git/mnt/c/...: No such file or directory` | Git Bash rewrote the `/mnt/c` path | Prefix the call with `MSYS_NO_PATHCONV=1` |
| Missing `cmake` at `/usr/local/bin/cmake`, compiler or Boost | WSL environment not set up | Point the user to [REFERENCE.md](REFERENCE.md) |
| Permission denied on files in the build directory | NTFS permissions seen through WSL | `chmod -R 755 build/<preset>` |
