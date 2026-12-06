# WSL environment setup

How to set up WSL on a Windows host for building lux's `linux-*-dev` presets.

## 1. WSL2 with Ubuntu 24.04

```powershell
# From an elevated PowerShell
wsl --install -d Ubuntu-24.04
```

## 2. Build tools (inside WSL)

```bash
sudo apt update && sudo apt install -y \
    build-essential \
    gcc-14 g++-14 \
    clang-19 \
    ninja-build \
    python3
```

lux needs CMake 3.30 or newer; Ubuntu 24.04 ships 3.28. Install a current CMake from Kitware:

```bash
sudo apt remove -y cmake
sudo apt install -y gpg wget
wget -O - https://apt.kitware.com/keys/kitware-archive-keyring.asc 2>/dev/null \
    | gpg --dearmor - | sudo tee /usr/share/keyrings/kitware-archive-keyring.gpg >/dev/null
echo 'deb [signed-by=/usr/share/keyrings/kitware-archive-keyring.gpg] https://apt.kitware.com/ubuntu/ noble main' \
    | sudo tee /etc/apt/sources.list.d/kitware.list >/dev/null
sudo apt update && sudo apt install -y cmake
```

The `-dev` presets expect `cmakeExecutable` at `/usr/local/bin/cmake`:

```bash
sudo ln -sf "$(which cmake)" /usr/local/bin/cmake
```

## 3. Boost 1.89.0

lux links Boost statically and needs `url` and `process` (which pulls in `filesystem`). Ubuntu 24.04 ships Boost
1.83, so build it from source, once per toolchain, into the prefix its `-dev` preset names.

```bash
cd /tmp
wget https://archives.boost.io/release/1.89.0/source/boost_1_89_0.tar.gz
tar xzf boost_1_89_0.tar.gz
cd boost_1_89_0
```

GCC, into `/usr/local/gcc_sdk/boost_1.89.0`:

```bash
./bootstrap.sh --prefix=/usr/local/gcc_sdk/boost_1.89.0 --with-libraries=filesystem,url,process
sudo ./b2 toolset=gcc-14 variant=release link=static threading=multi runtime-link=shared \
    cxxflags="-std=c++23" -j$(nproc) install
```

Clang, into `/usr/local/clang_sdk/boost_1.89.0`:

```bash
./b2 --clean
./bootstrap.sh --prefix=/usr/local/clang_sdk/boost_1.89.0 --with-libraries=filesystem,url,process
sudo ./b2 toolset=clang variant=release link=static threading=multi runtime-link=shared \
    cxxflags="-std=c++23 -stdlib=libstdc++" -j$(nproc) install
```

## 4. Verify

```bash
cmake --version                     # >= 3.30
g++-14 --version && clang++-19 --version
test -x /usr/local/bin/cmake && echo "OK: cmake symlink" || echo "MISSING: cmake symlink"
ls /usr/local/gcc_sdk/boost_1.89.0/lib/libboost_{process,url}.a
ls /usr/local/clang_sdk/boost_1.89.0/lib/libboost_{process,url}.a
```

## Troubleshooting

| Problem | Cause | Fix |
|---|---|---|
| `b2: command not found` | Bootstrap not run | Run `./bootstrap.sh` first |
| `Could NOT find Boost ... process` during configure | Boost built without `process` | Rebuild with `--with-libraries=filesystem,url,process` |
| `Could NOT find Boost` | Install prefix differs from the preset | Match `CMAKE_PREFIX_PATH` in `CMakeUserPresets.json` |
| Permission errors on `/usr/local/` | Install needs root | Run `b2 ... install` with `sudo` |
