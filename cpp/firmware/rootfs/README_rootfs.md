# Portable root-filesystem code (Swift → C++17)

This directory contains the portable port of the Swift files under
`Podium/Firmware/RootFilesystem/`. Each source carries a `// was X.swift`
comment. Everything lives in `podium::firmware` (with `decmpfs` in
`podium::firmware::decmpfs`).

| Swift | C++ | Status |
| --- | --- | --- |
| `HFSPlusVolume.swift` | `hfsplus_volume.h/.cpp` | Ported: header, byte helpers, forks, extents overflow, B-tree traversal, catalog/attribute records, path lookup, file-backed and caller-supplied byte sources. |
| `HFSPlusVolumeWriter.swift` | `hfsplus_writer.h/.cpp` | Ported: bottom-up B-tree builder, layout/bitmap allocation, header rewriting, journal info block, streaming fork writes, progress callback. |
| `UDIFDiskImage.swift` | `udif_disk_image.h/.cpp` | Ported: `koly` trailer + plist `blkx`/`mish` parsing, raw/zlib/zero chunks with a small LRU cache, `encrcdsa` v2 streaming decryptor (OpenSSL EVP + HMAC). |
| `Decmpfs.swift` | `decmpfs.h/.cpp` | Ported: types 1 (inline), 3 (one zlib stream), 4 (64 KiB block table in the resource fork), plus `0xFF` stored blocks. |
| `CodeDirectory.swift` | `code_directory.h/.cpp` | Ported: thin 32-bit Mach-O `LC_CODE_SIGNATURE`, slot-0 CodeDirectory SHA-1 page hash recomputation using OpenSSL. |

Foundation `Data`/`URL` became `std::vector<uint8_t>`/`std::filesystem::path`.
`Compression.framework` became zlib (`inflateInit2(..., -MAX_WBITS)`, skipping
the 2-byte zlib header, exactly as the Swift `COMPRESSION_ZLIB` calls did).
CryptoKit/CommonCrypto became OpenSSL (`SHA1`, `HMAC(EVP_sha1(), ...)`,
`EVP_aes_128_cbc()` with padding disabled). There are no Apple frameworks and
no `main()` or UI code in these files.

`cpp/tests/test_hfsplus.cpp` is a standalone assert-based suite. It builds a
minimal in-memory HFSX volume (header, allocation bitmap, extents/catalog/
attributes B-trees, two files), checks catalog/path lookups and fork reads,
round-trips a volume through `HFSPlusVolumeWriter`, exercises the B-tree
packing logic, decmpfs types 1/3/4, code page hashes, a synthetic UDIF image
(raw/zero/zlib chunks) and the encrypted-image decryptor. Verified locally with:

```
g++ -std=c++17 -Icpp/shared -Icpp/platform -Icpp/firmware/rootfs \
    cpp/tests/test_hfsplus.cpp cpp/firmware/rootfs/*.cpp \
    cpp/shared/podium_shared.cpp cpp/platform/plist.cpp -lz -lcrypto
```

## Gaps / limitations

* **Build integration:** `CMakeLists.txt` is owned by the integrator. These
  sources need C++17 (for `std::optional`/`std::filesystem`), the include
  dirs `cpp/shared`, `cpp/platform`, `cpp/firmware/rootfs`, and must link
  `zlib` and OpenSSL `Crypto`. `UDIFDiskImage.cpp` uses
  `cpp/platform/plist.cpp` (`parse_plist`).
* **B-tree map nodes:** `BTreeBuilder` refuses trees larger than a header
  node's 248-byte map can describe (`map_capacity`), matching the Swift
  implementation, which did not implement map nodes. The writer also refuses
  to build index nodes when the source B-tree uses fixed-size keys.
  In practice the source trees use variable index keys and are small enough.
* **Extents overflow on write:** the rebuilt extents B-tree is always empty
  because the writer packs every fork contiguously. Over-eight-extent files
  are read correctly from the source; their overflow records are not copied.
* **`encrcdsa` data offset:** `EncryptedDiskImageDecryptor` keeps the Swift
  stream semantics: `dataOffset` is the number of fed bytes skipped before
  decrypting (normally ≥ 72, i.e. past the header). An image declaring
  `dataOffset == 0` would feed header bytes into the cipher; this mirrors the
  original code rather than guessing a different format rule.
* **decmpfs:** only compression types 1, 3 and 4 (plus stored `0xFF` blocks)
  are implemented. Type 2 and compressed/encrypted variants throw
  `HFSPlusError::Unsupported`. `decompress()` is a standalone helper; it is
  not automatically invoked by fork reads — callers must detect compressed
  catalog records and the `com.apple.decmpfs` attribute themselves.
* **Code signatures:** only slot 0 of a thin 32-bit Mach-O with SHA-1 page
  hashes is handled. Fat binaries, SHA-256, CodeDirectory special slots,
  CMS/signature blob re-signing and entitlement changes are out of scope.
* **Catalog semantics:** hard links (`hlnk`) and symbolic links are detected
  on records but not resolved; there is no path → file-content convenience
  API beyond `catalog_record_at_path()` and `read_whole_fork()`.
* **Error model:** Swift traps on out-of-bounds byte access; the C++ helpers
  throw `std::out_of_range`. All format errors surface as `FriendlyError`
  subclasses (`HFSPlusError`, `DiskImageError`, `CodeDirectoryError`,
  `EncryptedDiskImageError`) with a `kind()` and developer detail.
* Higher-level orchestration (`RootFilesystemBuilder.swift`,
  `RootFilesystemPreparer.swift`, package/IPA installers, UIKit artwork) is
  intentionally not covered here; those belong to the other porting tasks.
