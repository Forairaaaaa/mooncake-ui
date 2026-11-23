# Studio example assets

The Studio examples embed raster glyphs and alpha masks derived from the upstream assets below.

## Inter Tight

- Upstream release: Inter Tight 3.004, from the [Google Fonts repository](https://github.com/google/fonts/tree/main/ofl/intertight) ([variable TTF](https://raw.githubusercontent.com/google/fonts/main/ofl/intertight/InterTight%5Bwght%5D.ttf) and [OFL notice](https://raw.githubusercontent.com/google/fonts/main/ofl/intertight/OFL.txt)).
- Source TTF SHA-256: `b81b73dcb64df3c230cabade7df6c5773bf863233f24c9ee51087519f1f88b6f`.
- `studio_fonts.h` contains 4-bit coverage for ASCII 32–126 and U+00B0, U+00B1, U+2013, U+2026. Pillow 11.3.0 uses its BASIC layout engine at 11 px and 14 px with weight 400, and at 18 px with weight 500. The `rasterize_font` and `generate` functions in `tools/asset_baker/bake_font.py` pack the glyphs and metrics.
- `media_ttf.h` embeds a TrueType subset from the same source. FontTools 4.60.2 instantiates weight 480 and retains ASCII, U+00B0, U+00B7, U+00BD, U+00E9 and U+FFFD with pair kerning. The subset is used by `l1_media_showcase` and `test_ttf`.
- License: SIL Open Font License 1.1.

```text
Copyright 2022 The Inter Project Authors (https://github.com/rsms/inter-tight)

This Font Software is licensed under the SIL Open Font License, Version 1.1.
This license is copied below, and is also available with a FAQ at:
https://scripts.sil.org/OFL


-----------------------------------------------------------
SIL OPEN FONT LICENSE Version 1.1 - 26 February 2007
-----------------------------------------------------------

PREAMBLE
The goals of the Open Font License (OFL) are to stimulate worldwide
development of collaborative font projects, to support the font creation
efforts of academic and linguistic communities, and to provide a free and
open framework in which fonts may be shared and improved in partnership
with others.

The OFL allows the licensed fonts to be used, studied, modified and
redistributed freely as long as they are not sold by themselves. The
fonts, including any derivative works, can be bundled, embedded,
redistributed and/or sold with any software provided that any reserved
names are not used by derivative works. The fonts and derivatives,
however, cannot be released under any other type of license. The
requirement for fonts to remain under this license does not apply
to any document created using the fonts or their derivatives.

DEFINITIONS
"Font Software" refers to the set of files released by the Copyright
Holder(s) under this license and clearly marked as such. This may
include source files, build scripts and documentation.

"Reserved Font Name" refers to any names specified as such after the
copyright statement(s).

"Original Version" refers to the collection of Font Software components as
distributed by the Copyright Holder(s).

"Modified Version" refers to any derivative made by adding to, deleting,
or substituting -- in part or in whole -- any of the components of the
Original Version, by changing formats or by porting the Font Software to a
new environment.

"Author" refers to any designer, engineer, programmer, technical
writer or other person who contributed to the Font Software.

PERMISSION & CONDITIONS
Permission is hereby granted, free of charge, to any person obtaining
a copy of the Font Software, to use, study, copy, merge, embed, modify,
redistribute, and sell modified and unmodified copies of the Font
Software, subject to the following conditions:

1) Neither the Font Software nor any of its individual components,
in Original or Modified Versions, may be sold by itself.

2) Original or Modified Versions of the Font Software may be bundled,
redistributed and/or sold with any software, provided that each copy
contains the above copyright notice and this license. These can be
included either as stand-alone text files, human-readable headers or
in the appropriate machine-readable metadata fields within text or
binary files as long as those fields can be easily viewed by the user.

3) No Modified Version of the Font Software may use the Reserved Font
Name(s) unless explicit written permission is granted by the corresponding
Copyright Holder. This restriction only applies to the primary font name as
presented to the users.

4) The name(s) of the Copyright Holder(s) or the Author(s) of the Font
Software shall not be used to promote, endorse or advertise any
Modified Version, except to acknowledge the contribution(s) of the
Copyright Holder(s) and the Author(s) or with their explicit written
permission.

5) The Font Software, modified or unmodified, in part or in whole,
must be distributed entirely under this license, and must not be
distributed under any other license. The requirement for fonts to
remain under this license does not apply to any document created
using the Font Software.

TERMINATION
This license becomes null and void if any of the above conditions are
not met.

DISCLAIMER
THE FONT SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO ANY WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT
OF COPYRIGHT, PATENT, TRADEMARK, OR OTHER RIGHT. IN NO EVENT SHALL THE
COPYRIGHT HOLDER BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
INCLUDING ANY GENERAL, SPECIAL, INDIRECT, INCIDENTAL, OR CONSEQUENTIAL
DAMAGES, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
FROM, OUT OF THE USE OR INABILITY TO USE THE FONT SOFTWARE OR FROM
OTHER DEALINGS IN THE FONT SOFTWARE.

```

## Tabler Icons

- Upstream release: [Tabler Icons v3.51.0](https://github.com/tabler/tabler-icons/releases/tag/v3.51.0) ([filled SVG sources](https://github.com/tabler/tabler-icons/tree/v3.51.0/icons/filled) and [MIT license](https://github.com/tabler/tabler-icons/blob/v3.51.0/LICENSE)).
- Source archive SHA-256: `9a8b3c0f9bac58c1fb3ccc7dd69f75772b897227a75d93f2dcfa55392a051594`.
- `studio_icons.h` contains the filled SVG assets listed below. [resvg 0.50.0](https://github.com/linebender/resvg/releases/tag/v0.50.0) rasterizes each unmodified SVG at 96×96. Pillow 11.3.0 downsamples the alpha channel to 16×16 with Lanczos. The `write_header` function in `tools/asset_baker/bake_icon.py` packs the 4-bit coverage.

| Header symbol | Upstream SVG |
|---|---|
| `kStudioTuneIcon` | `adjustments-horizontal.svg` |
| `kStudioSpeakerIcon` | `device-speaker.svg` |
| `kStudioSpeedIcon` | `gauge.svg` |
| `kStudioHeadphonesIcon` | `headphones.svg` |
| `kStudioGraphicEqIcon` | `chart-area-line.svg` |
| `kStudioAnalyticsIcon` | `chart-pie.svg` |

```text
MIT License

Copyright (c) 2020-2026 Paweł Kuna

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## L1 showcase assets

- The showcase reuses the embedded Inter Tight TTF described above. Its `showcase_ttf.h`
  embeds a second subset from the same source and license. FontTools 4.60.2 instantiates weight
  650 and retains the scene lettering and the degree sign.
- The vector outlines, half-tone tile, and procedural paper grain are original repository assets
  covered by the repository’s MIT license.
