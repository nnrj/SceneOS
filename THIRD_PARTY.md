# Third-party components

SceneOS source code is distributed under the MIT License unless a file or
directory states otherwise.

| Component | Purpose | License | Distribution |
| --- | --- | --- | --- |
| Limine protocol header | Boot protocol declarations | 0BSD | Vendored in `third_party/limine/` with provenance and checksum |
| Limine bootloader | BIOS/UEFI bootloader and host utility | BSD-2-Clause | Downloaded on demand to ignored `.scene-sdk/` |
| Scene Bitmap | Fixed-cell BMP glyphs and widths | [SIL OFL 1.1](third_party/text/font.txt) | Converted from GNU Unifont 16.0.04 |
| Unihan 16.0.0 | Mandarin readings and ranking | [Unicode License v3](third_party/text/unicode.txt) | Converted into a syllable index |

Build tools such as CMake, Ninja, LLVM, NASM, QEMU, and xorriso are
not part of SceneOS and are not redistributed by this repository.

## Desktop text data

The repository and boot archive contain the converted resources together with
both notices. The MIT license for the conversion tool does not cover these data.
Normal builds verify hashes offline. To reproduce the assets with
`python tools/text_assets.py --rebuild`, place the following inputs in
`.scene-sdk/downloads/`. The tool checks all four SHA-256 values before conversion
and compares all five outputs with the committed digests before writing.

- [unifont-16.0.04.hex.gz](https://unifoundry.com/pub/unifont/unifont-16.0.04/font-builds/unifont-16.0.04.hex.gz)
  supplies bitmap rows for `plane.bin` and cell counts for `width.bin`.
- [unifont-16.0.04.tar.gz](https://unifoundry.com/pub/unifont/unifont-16.0.04/unifont-16.0.04.tar.gz)
  supplies the attribution and OFL text in `font.txt`.
- Save [Unihan.zip](https://www.unicode.org/Public/zipped/16.0.0/Unihan.zip) as
  `Unihan-16.0.0.zip`. The index `pinyin.bin` uses kMandarin, kHanyuPinlu and
  kHanyuPinyin from Unihan_Readings.txt. See [Unicode UAX #38](https://www.unicode.org/reports/tr38/).
- Save the [Unicode license](https://www.unicode.org/license.txt) as
  `Unicode-License.txt`. The packaged copy is `unicode.txt`.
