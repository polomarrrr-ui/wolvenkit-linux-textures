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
ships `libgomp.so.1` next to it: see `THIRD-PARTY-NOTICES.md`. The files in `patches/` change WolvenKit, which is GPL-3.0:
a WolvenKit built with them is GPL-3.0 as a whole.

## DDS passthrough (patch 0011) and the fast import wrapper
- `patches/0011-keep-precompressed-dds.patch` (on top of 0010): two new import options, both off by default:
  `KeepCompressedDds` (env `XbmImportArgs__KeepCompressedDds=true`): a .dds already block-compressed in the format the import
  settings ask for is written into the xbm as it is, mipmaps included, instead of being decoded and compressed again.
  The vertical flip that import does is made on the blocks: lossless for BC1-BC5; BC7 lossless except blocks whose partition
  shape has no flipped twin (re-encoded, a handful per texture); BC6H needs `DdsIsFlipped=true` (source flipped before
  compressing). Anything that doesn't fit (other format, no mipmaps or a partial mip chain while Generate mipMaps is on,
  premultiply asked and the DDS isn't marked premultiplied, height not a multiple of 4) goes through the normal import, with a
  log line saying why. With `DdsIsFlipped=true` that normal import doesn't flip the DDS either.
- `passthrough/tools/wk-fast-texture-import.py`: image -> xbm. Converts, flips and makes mipmaps like WolvenKit (DirectXTex),
  compresses BC7 with bc7enc_rdo (about 100x faster than DirectXTex on the CPU, similar or better quality), BC1-BC5/BC6H with
  DirectXTex, and imports with the two options on. The xbm reaches the output folder only when WolvenKit kept the blocks.
- `passthrough/tests/`: block-flip fuzz test against texture2ddecoder, end-to-end tests (`test_passthrough.py`), wrapper vs
  WolvenKit's own import (`compare_wrapper.py`), `ddsmake` (DirectXTex helper), BC7 shape-table check (`parttab.py`).
  CI jobs `passthrough-linux` and `passthrough-windows` run them. Synthetic textures only.
