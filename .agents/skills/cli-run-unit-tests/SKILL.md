---
name: cli-run-unit-tests
description: "Runs, filters and lists lux's Catch2 unit tests from the CLI. Use when asked to run the tests, run one test or tag, or debug a failing test."
---

# Run unit tests

All tests live in one Catch2 binary, `lux-test`, built with the project (`cli-build` skill; on Windows, run these
commands after its MSVC environment block). It sits in `build/<preset>/test/` next to `process-test-helper`.

**Run the binary from `build/<preset>/test/`.** The process tests launch `process-test-helper` by relative path,
so from any other working directory every `[io][proc]` test fails. CTest already uses that directory.

```powershell
Push-Location build\<preset>\test; .\lux-test.exe "[io][proc]"; Pop-Location
```

```bash
(cd build/<preset>/test && ./lux-test "[io][proc]")
```

## Test names

`LUX_TEST_CASE("tcp_socket", "returns error when sending data while disconnected", "[io][net][tcp]")` registers
the test `tcp_socket.returns error when sending data while disconnected`: component, a dot, then the behaviour.
CTest uses the same names.

Tags follow the module path, then narrow: `[io][net][tcp]`, `[io][net][tcp][ssl]`, `[io][net][http][server]`,
`[io][time]`, `[io][proc]`, `[crypto][key]`, `[utils][buffer_reader]`. `lux-test --list-tags` shows them all.

## Commands

`<binary>` is `lux-test` run from `build/<preset>/test/` (`.\lux-test.exe` in PowerShell).

| Goal | Command |
|---|---|
| All tests | `ctest --test-dir build/<preset> --output-on-failure -j8` |
| One component, by name | `ctest --test-dir build/<preset> --output-on-failure -R "^tcp_socket\."` |
| One tag (several tags in one string must all match) | `<binary> "[io][proc]"`, `<binary> "[io][net][tcp]"` |
| One test case | `<binary> "tcp_socket.returns error when sending data while disconnected"` |
| List tests or tags | `<binary> --list-tests`, `<binary> --list-tags`, `ctest --test-dir build/<preset> -N` |

Network and timer tests use real sockets on `127.0.0.1` and real delays; the reconnect tests take several
seconds each.

Done when the requested tests ran. For each failure, report the test name, the failing assertion with its
expanded values, and its `file:line`.
