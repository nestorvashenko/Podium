# Root filesystem preparation recipe (Swift → C++17)

This directory now also contains the portable port of the root-filesystem
*preparation recipe* (the part of `Podium/Firmware/RootFilesystem/` above the
already-ported volume reader/writer, UDIF/decmpfs/code-signature code).

| Swift | C++ | Status |
| --- | --- | --- |
| `RootFilesystemBuilder.swift` | `root_filesystem_builder.h/.cpp` | Ported: catalog editing (add/remove/replace files, folders, symlinks), decmpfs-aware reads, plist edits, journal files, transactional write through `HFSPlusVolumeWriter`. |
| `RootFilesystemRecipe` (in the same Swift file) | `root_filesystem_builder.h/.cpp` | Ported: version 13, 64 MB free-space reserve, every file removal, fstab, backboardd/keybagd plist edits, keybag bootstrap, syncd daemon, first-boot preference files, hactivation patch, first-bootstrap state, UIKit artwork tiling and uncompressed boot-read list. |
| `UIKitArtwork.swift` | `uikit_artwork.h/.cpp` | Ported: parses the little-endian artwork header, repeats the named image out to a screen-sized tile, moves the pixels to a 16-byte-aligned tail and rewrites the descriptor. |
| `RootFilesystemPreparer.swift` | `root_filesystem_preparer.h/.cpp` | Ported: version markers, `is_prepared`, IPSW manifest build check, streaming `encrcdsa` decryption, UDIF → HFS+ build, `.partial`/`.ready`/`.replacing` staging and crash recovery, persistent `user.hfs` copy. `Phase::{extracting,building}` are exposed as `Phase` and `phase_name()` with the same strings. |
| `PropertyListSerialization` (binary writes) | `binary_plist.h/.cpp` | New minimal bplist00 writer used for edited/new plists. Reads go through `cpp/platform/plist.h`. |
| `EmulatorCore.boot` (resource loading + prep) | `cpp/app/boot_pipeline.cpp` | `prepare_boot()` now loads the four bundled resources with `platform::find_resource`, calls `RootFilesystemPreparer::prepare`, then extracts the kernelcache and device tree. The old "not ported yet" failure is gone. |

`RootFilesystemPreparer::prepare()` returns
`Application Support/VirtualDevices/iPod4,1/10B500/user.hfs`, creating both
that durable user image and the version-marked `<ipsw>.rootfs.hfs` system
image when needed. Progress callbacks use the Swift phase strings
`"extracting"` and `"building"`; `boot_pipeline.cpp` maps them to UI labels
and overall fractions.

## Verification

All new/modified files pass:

```
g++ -std=c++17 -Wall -Wextra -fsyntax-only \
  -Icpp -Icpp/shared -Icpp/platform -Icpp/emulator -Icpp/firmware \
  -Icpp/firmware/boot -Icpp/firmware/rootfs -Icpp/app \
  cpp/firmware/rootfs/*.cpp cpp/app/boot_pipeline.cpp
```

`cpp/tests/test_rootfs_preparer.cpp` is an assert-based suite (no IPSW
required) covering binary-plist round trips, the recipe file-list parser,
phase names, builder add/remove/plist-edit operations, UIKit artwork tiling,
and a builder → writer → volume-reader round trip. It links the same sources
as `test_hfsplus.cpp` plus the new files (`-lz -lcrypto`).

## Simplified relative to Swift

* **Plist serialization:** `editPropertyList` preserves the original format in
  Swift; the C++ port always writes **binary** plists. All plist values the
  shared reader supports (bool, integer, real, string, data, array, dict) are
  preserved; binary dates are decoded by that reader as integers and are
  therefore written back as integers. The plists the recipe edits use only
  strings/bools/arrays/dicts.
* **Decryption streaming:** Swift feeds ZIP entry chunks straight into the
  decryptor. Here the compressed root filesystem entry is first streamed to a
  temporary file (with `ZipArchiveReader::stream_to_file`), then fed to the
  decryptor in 1 MB chunks. This avoids holding a whole DMG in memory but
  costs one extra temporary file.
* **File copy:** `clonefile()` (APFS fast copy) is replaced by
  `std::filesystem::copy_file`; the header is validated before and after, as
  in Swift.
* **Glob matching:** `removeChildren` implements `*`/`?` wildcards, which is
  all the recipe uses; full `fnmatch(3)` bracket expressions are not ported.
* **Transactional internals:** the `.replacing` rollback, version-marker
  staging and `.ready`/`.partial` recovery follow the Swift algorithm, but
  the C++ use of `std::filesystem::rename` is POSIX-style (rename over an
  existing path is avoided explicitly by moving the old file aside first).

## Still missing / out of scope

* `addGuestFiles`, `installDebianPackages`, `installIPAs`, `migrateUserImage`
  and the `erasing` / `fromOlderRecipe` variants of `prepareUserImage` (the
  `DebianPackageInstaller.swift`, `IPAInstaller.swift` and
  `PersistentGuestStorage.swift` side of the app) are not ported here.
* No end-to-end run against a real 10B500 IPSW is possible from this repo:
  there is no IPSW fixture checked in, so the decrypt → UDIF → recipe →
  writer path is verified only by the low-level synthetic tests and by
  following the Swift logic step by step.
* The shared plist reader cannot decode short UTF-16 binary strings
  (`bplist` kind `0x6` with fewer than two units) correctly; the writer emits
  valid UTF-16 for iOS, but a local round trip of such a string in an edited
  plist would be lossy. The reference plists the recipe edits are ASCII.
* Out-of-line extended attributes remain unsupported by the writer (as
  documented in `README_rootfs.md`); the recipe rejects them explicitly.
