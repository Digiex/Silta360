# Third-party software

Silta360 itself is under [LICENSE.md](LICENSE.md). Except for the website's font (see the end), this repository holds
none of the software below; a build links it in, and a release must carry each licence text.

| Software | Where it ends up | License |
|---|---|---|
| [Mbed TLS](https://github.com/Mbed-TLS/mbedtls) | `silta360.xex`, `silta.exe` | Apache License 2.0 |
| [libjuice](https://github.com/paullouisageneau/libjuice) | `silta360.xex`, `silta.exe` | MPL 2.0 |
| [secp256k1](https://github.com/bitcoin-core/secp256k1) | `silta360.xex`, `silta.exe` | MIT |
| [xsdk](https://github.com/xenosworks/xsdk) | `silta360.xex`, `default.xex` | MIT |
| [GCC](https://gcc.gnu.org)'s runtime libraries | all | GPL 3 with the GCC Runtime Library Exception |
| [newlib](https://sourceware.org/newlib/) | `default.xex` | BSD-style licenses |
| [mingw-w64](https://www.mingw-w64.org) runtime | `silta.exe` | its own permissive licenses |

`src/roots.h` holds three root certificates taken from [Mozilla's root certificates](https://curl.se/docs/caextract.html)
(MPL 2.0, <https://www.mozilla.org/MPL/2.0/>).

## In the packages

A release's packages ([tools/package.py](tools/package.py)) carry the licence texts in a `licenses` folder: those of
the table above in both, and in the app's package also those of what an app made with the
[Xbox 360 ADK](https://github.com/Digiex/Xbox360ADK) holds. The app is one file: the assemblies the table names
are inside its `default.xex`.

| Software | Where it is in the app's package | License |
|---|---|---|
| [.NET 10 runtime and libraries](https://github.com/dotnet/runtime), as built by [dotnet-runtime-xenon](https://github.com/Digiex/dotnet-runtime-xenon) | `default.xex`, `System.*.dll`, `Microsoft.*.dll` | MIT; its third-party notices |
| [Xbox 360 ADK](https://github.com/Digiex/Xbox360ADK) | `default.xex`, `Adk360.*.dll` | PolyForm Noncommercial 1.0.0 with its App Permission |
| [Avalonia](https://github.com/AvaloniaUI/Avalonia), [MicroCom](https://github.com/kekekeks/MicroCom) | `Avalonia*.dll`, `MicroCom.Runtime.dll` | MIT |
| [Inter](https://github.com/rsms/inter) | `Avalonia.Fonts.Inter.dll` | SIL Open Font License 1.1 |
| [SkiaSharp and HarfBuzzSharp](https://github.com/mono/SkiaSharp) | `SkiaSharp.dll`, `HarfBuzzSharp.dll` | MIT |
| [Skia](https://skia.org) with FreeType, HarfBuzz, libpng, zlib, libjpeg-turbo, libwebp and Wuffs | `default.xex` | BSD 3-Clause and their own licenses |
| [vulkan4xenon](https://github.com/xenosworks/vulkan4xenon) | `default.xex` | MIT |
| [OpenSSL](https://www.openssl.org), [zlib-ng](https://github.com/zlib-ng/zlib-ng), [Brotli](https://github.com/google/brotli) | `default.xex` | Apache License 2.0; zlib License; MIT |
| [Noto Sans CJK](https://github.com/notofonts/noto-cjk) (SC, TC, JP and KR), cut to the characters used | `Fonts\NotoSans*-Avalonia.ttf` | SIL Open Font License 1.1 (`Fonts\NotoSansSC-OFL.txt`, `NotoSansTC-OFL.txt`) |
| [Mozilla's root certificates](https://curl.se/docs/caextract.html), as extracted by curl | `ssl\cert.pem` | MPL 2.0 (the text is `licenses\libjuice.txt`) |

The texts of Avalonia's, MicroCom's and Inter's licences are in this repository's `licenses` folder; the others
are taken from the kit's release and from the checkouts and packages the build uses.

Silta360 implements the room protocol of [xenia-edge](https://github.com/has207/xenia-edge) independently; it
contains no xenia code.

The website's `site/fonts` holds a part of [Noto Sans](https://github.com/notofonts/latin-greek-cyrillic), under the
[SIL Open Font License 1.1](site/fonts/OFL.txt).
