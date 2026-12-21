# WolvenKit texture conversion on Linux

Linux backend for DirectXTexNet 1.0.3 (the version WolvenKit ships), so the Linux WolvenKit CLI can convert textures
(xbm/mlmask -> png/tga/dds export, png/tga/tiff/bmp/jpg/dds -> xbm import).

- `native/`: `libDirectXTexNetNative.so` = DirectXTex (static) + a C ABI shim + a WIC stand-in (libpng, libjpeg-turbo,
  libtiff, own BMP). Build: `native/build_deps.sh <work> <prefix>`, then CMake with `-DDXTEX_DIR=<DirectXTex clone>`.
- `managed/DirectXTexNetImpl.Linux/`: managed `DirectXTexNetImpl.dll` that WolvenKit's DirectXTexNet loads by itself from
  `<app>/lib/`; the .so sits beside it.
- `patches/0010-textures-on-linux.patch`: WolvenKit changes (Windows-only guards -> `Texconv.IsAvailable`, inkatlas guard,
  no Direct3D device outside Windows so BC6H/BC7 compress on the CPU). Made on tag 10.0.0-beta.1.
- `tests/`: smoke test (C#) and an independent check (Pillow + texture2ddecoder).
- `compare/`: synthetic textures, a case runner for any WolvenKit CLI, and a Linux-vs-Windows comparison.
- CI (`.github/workflows/build-and-compare.yml`): old-glibc build, tests, Linux CLI from the clean tag + 0010, official
  Windows CLI on the same synthetic cases, comparison report in the run summary. Synthetic textures only, never game files.

## Licence
The code in this repository is MIT (see `LICENSE`). The built library statically contains third-party code, and the CI build
ships `libgomp.so.1` next to it: see `THIRD-PARTY-NOTICES.md`.
