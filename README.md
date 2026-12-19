# Podium

Podium is an iPod touch (4th generation) emulator. The original app was an
iOS-only Swift application; this repository now also contains a portable C++
rewrite with a cross-platform SDL2 frontend.

| Device               | iOS Version |
| -------------------- | ----------- |
| iPod Touch (4th Gen) | iOS 6.1.6   |

## Portable C++ build

```sh
cmake -S . -B build -DBUILD_TESTS=ON -DBUILD_FRONTEND=ON
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/podium --ipsw /path/to/iPod4,1_6.1.6_10B500_Restore.ipsw
```

Requires CMake ≥ 3.16, a C++17 compiler, OpenSSL and zlib. libcurl enables
firmware downloads; SDL2 and SDL2_ttf enable the graphical frontend (without
them the core library and tests still build). The emulator itself is
interpreter-first, so it can run on x86 PCs as well as Apple Silicon.

See [PORTING.md](PORTING.md) for the Swift → C++ map and the remaining gaps.
The Swift/Xcode sources are kept as a reference until the C++ port reaches
parity; they are not part of the CMake build.

## Enabling JIT on the original iOS build

| iOS Version        | Method                                                   |
| ------------------ | -------------------------------------------------------- |
| iOS 17.4+          | StikDebug                                                |
| iOS 17.4 and below | 🚫 No currently supported method for JIT; may still work |
