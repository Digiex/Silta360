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

Silta360 implements the room protocol of [xenia-edge](https://github.com/has207/xenia-edge) independently; it
contains no xenia code.

The website's `site/fonts` holds a part of [Noto Sans](https://github.com/notofonts/latin-greek-cyrillic), under the
[SIL Open Font License 1.1](site/fonts/OFL.txt).
