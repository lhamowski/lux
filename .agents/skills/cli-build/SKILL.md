---
name: cli-build
description: "Configures, builds and tests lux from the CLI on Windows (MSVC) and Linux. Use before the first build in a session, or when a build fails on the environment, the compiler or a preset."
---

# CLI build

## 1. Pick the preset

Presets are named `<platform>-<toolchain>-<build-type>[-dev]`; `cmake --list-presets` shows the ones valid on
this host. Use the `-dev` variant and the `debug` build type unless the user asks otherwise. The `-dev` presets
live in the gitignored `CMakeUserPresets.json` and add the local Boost path and CPM cache; they exist for `debug`
and `release` only.

- **Windows**: `windows-msvc-<build-type>-dev`. Activate the MSVC environment first (step 2).
- **Linux**: `linux-gcc-<build-type>-dev` or `linux-clang-<build-type>-dev`. From a Windows host, use the
  `cli-build-wsl` skill instead.
- **Other build types** (`coverage`, `asan`, `tsan`, `ubsan`, `msan`) have base presets only: pass Boost
  yourself with `-DCMAKE_PREFIX_PATH=<boost_1.89 root>`, taking the path from the matching `-dev` preset.

## 2. Windows: activate the MSVC environment

Start every PowerShell tool call that runs `cmake`, `ctest` or `cl.exe` with this block. The environment lives
only in that call's session, so the next call needs the block again:

```powershell
$vsPath = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
Import-Module (Join-Path $vsPath "Common7\Tools\Microsoft.VisualStudio.DevShell.dll")
Enter-VsDevShell -VsInstallPath $vsPath -SkipAutomaticLocation -DevCmdArguments "-arch=x64 -host_arch=x64 -vcvars_ver=14.4" | Out-Null
```

- `-vcvars_ver=14.4` pins the v143 toolset (MSVC 14.4x, `cl` 19.4x) to match CI, which builds with Visual
  Studio 2022. Without it the installed Visual Studio 18 uses its own default compiler (`cl` 19.5x).
- The block prints `'vswhere.exe' is not recognized`; the line is harmless and the environment is active.
- CMake caches the compiler at configure time: a build directory configured with another compiler keeps it until
  you delete the directory.

## 3. Configure, build, test

```bash
cmake --preset <preset>
cmake --build build/<preset>
ctest --test-dir build/<preset> --output-on-failure -j8
```

Targets: `lux`, `lux-io`, `lux-crypto` (static libraries), `lux-test` (tests) and `process-test-helper`, which
the process tests launch. Build the default target, or name both test targets
(`--target lux-test process-test-helper`). To filter or debug tests, use the `cli-run-unit-tests` skill.

A clean build compiles BoringSSL and takes several minutes; later builds are incremental.

Done when the build exits 0 (warnings are errors on every compiler) and ctest reports 100% of tests passed.

## Troubleshooting

| Symptom | Cause | Fix |
|---|---|---|
| `cl.exe` or `ninja` not found, missing system headers, `LNK1104: cannot open file 'MSVCRTD.lib'` | MSVC environment not active in this call | Run the step 2 block in the same call |
| `cl.exe` reports version 19.50 or newer | Environment activated without `-vcvars_ver=14.4` | Run the step 2 block unchanged; delete `build/<preset>` if it was configured with that compiler |
| `Enter-VsDevShell` is not recognized, or `$vsPath` is empty | No Visual Studio install with the C++ x64 tools | Report it to the user: the VC++ x64 build tools are missing |
| `CMakeCache.txt directory ... is different`, or `ninja: error: rebuilding 'build.ninja'` | The build directory was created from another checkout path | Delete `build/<preset>` and configure again |
| `Could NOT find Boost` | `CMAKE_PREFIX_PATH` not set | Use a `-dev` preset, or pass `-DCMAKE_PREFIX_PATH=<boost-root>` |
| Process tests fail with the helper missing | `process-test-helper` not built | Build the default target, or add `--target process-test-helper` |
