# Third-party components

SceneOS source code is distributed under the MIT License unless a file or
directory states otherwise.

| Component | Purpose | License | Distribution |
| --- | --- | --- | --- |
| Limine protocol header | Boot protocol declarations | 0BSD | Vendored in `third_party/limine/` with provenance and checksum |
| Limine bootloader | BIOS/UEFI bootloader and host utility | BSD-2-Clause | Downloaded on demand to ignored `.scene-sdk/` |
| Scene Cell Latin | Fixed-cell Latin, Greek and Cyrillic outlines | [Bitstream Vera license and public domain changes](third_party/text/outline.txt) | Converted subset of DejaVu Sans Mono 2.35 |
| Scene Cell CJK | Fixed-cell Han, kana and punctuation outlines | [SIL OFL 1.1](third_party/text/outline.txt) | Converted subset of Noto Sans SC 2.004 |
| Scene Bitmap | Fixed-cell BMP and supplementary glyphs and widths | [SIL OFL 1.1](third_party/text/font.txt) | Converted from GNU Unifont 16.0.04 |
| Android PinyinIME | Offline Chinese phrases | [Apache-2.0](third_party/text/words.txt) | Converted from AOSP rawdict |
| Unihan 16.0.0 | Mandarin readings and ranking | [Unicode License v3](third_party/text/unicode.txt) | Converted into a syllable index |
| Unicode Character Database 16.0.0 | Grapheme boundaries, NFC, direction, shaping and conformance tests | [Unicode License v3](third_party/text/unicode.txt) | Compiled properties and test vectors |
| Unicode CaseFolding 16.0.0 | VFAT filename lookup | [Unicode License v3](third_party/text/unicode.txt) | Compiled from `third_party/text/casefold.h` into the kernel |

Build tools such as CMake, Ninja, LLVM, NASM, QEMU, and xorriso are
not part of SceneOS and are not redistributed by this repository.

## Desktop outlines

`third_party/text/outline.bin` and its notices in `outline.txt` ship under
`/share/fonts/`. The resource contains two renamed subsets in a shared
quadratic outline container. The notices identify each source and license.
The Latin subset uses single-cell slots. The CJK subset uses double-cell
slots and the 440 weight instance. Ordinary builds check both SHA-256 hashes
and require neither Python font packages nor installed fonts.

For an offline rebuild with fontTools 4.54.1, run
`python tools/outline_font.py --mono PATH_TO_MONO --sans PATH_TO_SANS`.
Use the unmodified `DejaVuSansMono.ttf` from Matplotlib's
`mpl-data/fonts/ttf/` and the variable `NotoSansSC-VF.ttf` version
`2.04;241114210130;non-release`. The script checks the exact input digests
(`MONO` and `SANS`) and both outputs before writing. It also reads
`width.bin` and the OFL text from `font.txt`. With no arguments the two font
inputs are read from `.scene-sdk/downloads/`. Original font files are not
part of the repository.

## Bitmap, Unicode and input data

The repository and boot archive contain the converted resources together with
three notices. The MIT license for the conversion tool does not cover these data.
Normal builds verify hashes offline. To reproduce the assets with
`python tools/text_assets.py --rebuild`, place the following inputs in
`.scene-sdk/downloads/`. The tool checks the eight input SHA-256 digests before their respective conversions
and checks all fourteen outputs against the committed digests before writing.

- [unifont-16.0.04.hex.gz](https://unifoundry.com/pub/unifont/unifont-16.0.04/font-builds/unifont-16.0.04.hex.gz)
  supplies bitmap rows for `plane.bin` and cell counts for `width.bin`.
- [unifont-16.0.04.tar.gz](https://unifoundry.com/pub/unifont/unifont-16.0.04/unifont-16.0.04.tar.gz)
  supplies the attribution and OFL text in `font.txt`. For `upper.bin` use
  `font/plane01/plane01.hex`, `font/plane02/zh-plane02.hex` and
  `font/plane03/zh-plane03.hex` from the same release. These are printing
  glyphs from [GNU Unifont](https://unifoundry.com/unifont/index.html).
  `tools/desktop_check.py` includes four corresponding reference glyphs
  under the same [OFL terms](third_party/text/font.txt).
- Save [Unihan.zip](https://www.unicode.org/Public/zipped/16.0.0/Unihan.zip) as
  `Unihan-16.0.0.zip`. The index `pinyin.bin` uses kMandarin, kHanyuPinlu and
  kHanyuPinyin from Unihan_Readings.txt. See [Unicode UAX #38](https://www.unicode.org/reports/tr38/).
- For `words.bin` and `words.txt`, download the Android Open Source Project
  PinyinIME [dictionary](https://android.googlesource.com/platform/packages/inputmethods/PinyinIME/+/49aebad1c1cfbbcaa9288ffed5161e79e57c3679/jni/data/rawdict_utf16_65105_freq.txt?format=TEXT)
  and [NOTICE](https://android.googlesource.com/platform/packages/inputmethods/PinyinIME/+/49aebad1c1cfbbcaa9288ffed5161e79e57c3679/NOTICE?format=TEXT).
  Base64-decode the responses into `PinyinIME-rawdict_utf16_65105_freq.txt`
  (keep UTF-16) and `PinyinIME-NOTICE`. The converter retains multi-character
  entries, changes lue/nue to lve/nve and sorts by spelling, descending
  decimal frequency and code point order.
- Save [UCD.zip](https://www.unicode.org/Public/zipped/16.0.0/UCD.zip) as
  `UCD-16.0.0.zip`. `tools/unicode_tables.py` builds `unicode.h` from
  GraphemeBreakProperty, DerivedCoreProperties, emoji-data, UnicodeData and
  DerivedNormalizationProps. It packs GraphemeBreakTest and NormalizationTest
  into `conform.bin`. The same archive supplies DerivedBidiClass, BidiBrackets,
  BidiMirroring, DerivedJoiningType and UnicodeData for `direction.h` and
  `joining.h`. `tools/direction_tables.py` packs both BidiTest and
  BidiCharacterTest into `direction.bin`. Both test files are included only
  with `smoke --programs` under the [Unicode terms](third_party/text/unicode.txt).
- Save [CaseFolding.txt](https://www.unicode.org/Public/16.0.0/ucd/CaseFolding.txt)
  as `CaseFolding-16.0.0.txt`. The converter compresses the C and S mappings
  into 210 ranges, expands and compares all 1484 pairs. The binary kernel
  uses this table without relying on host Unicode data at build time.
- Save the [Unicode license](https://www.unicode.org/license.txt) as
  `Unicode-License.txt`. The packaged copy is `unicode.txt`.
