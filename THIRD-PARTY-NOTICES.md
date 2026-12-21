# Third-party notices

`libDirectXTexNetNative.so` statically links the following projects (versions pinned in `native/build_deps.sh` and the CI
workflow). Their licence texts are in each project's source at the pinned version.

| Project | Version | Licence |
|---|---|---|
| DirectXTex (Microsoft) | commit 95231b6 | MIT |
| DirectXMath (Microsoft), headers | jun2026 | MIT |
| DirectX-Headers (Microsoft), headers | v1.618.2 | MIT |
| `sal.h` from dotnet/runtime | v8.0.1 | MIT |
| zlib | 1.3.1 | zlib licence |
| libpng | 1.6.47 | PNG Reference Library License v2 (libpng licence) |
| libjpeg-turbo | 3.1.0 | IJG licence + Modified (3-clause) BSD licence |
| libtiff | 4.7.0 | libtiff licence (BSD-like) |
| GCC C++ runtime (libstdc++, libgcc), linked statically | from the build compiler | GPLv3 with the GCC Runtime Library Exception 3.1 |

The CI build ships `libgomp.so.1` (GNU OpenMP runtime, part of GCC) next to the library. It is licensed under GPLv3 with the
GCC Runtime Library Exception 3.1; its source is part of GCC (https://gcc.gnu.org/). The build on a desktop distribution uses the
system's `libgomp.so.1` instead.

`managed/DirectXTexNetImpl.Linux/ref/DirectXTexNet.dll` is DirectXTexNet 1.0.3 (https://github.com/deng0/DirectXTexNet, MIT),
the managed API assembly WolvenKit ships. It is kept here only to compile against.

## Patches and the passthrough tools
- `patches/*.patch` modify WolvenKit (https://github.com/WolvenKit/WolvenKit, GPL-3.0). The patches carry lines of WolvenKit's
  own source as diff context, and a WolvenKit built with them is covered by WolvenKit's GPL-3.0.
- `patches/0011-keep-precompressed-dds.patch` (`BcBlockFlip.cs`) contains the BC7 partition and anchor tables copied from
  DirectXTex `BC6HBC7.cpp` (Copyright (c) Microsoft Corporation, MIT licence; the same values as the BC7 format specification).
- `passthrough/tools/wk-fast-texture-import.py` runs, but does not include or ship, bc7enc_rdo
  (https://github.com/richgel999/bc7enc_rdo, commit b943862: MIT or public domain (Unlicense), at your choice; its optional
  `bc7e.ispc` is Apache-2.0 and is not used by the build described here).
- The tests download and use, without shipping, etcpak (Python package, MIT; it wraps the etcpak library, BSD-3-Clause), texture2ddecoder (MIT), NumPy and Pillow.
