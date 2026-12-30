# Image licenses

## Country flags (`flags.png`)

Rendered from Noto Color Emoji, Copyright © The Noto Project Authors  
License: [SIL Open Font License 1.1 (OFL-1.1)](https://scripts.sil.org/OFL)

A 26x26 sprite sheet of every flag the font ships, indexed by region code
(row = first letter, column = second). Regenerate with
`tools/gen_flag_sheet.py`. Bundled because Windows' Segoe UI Emoji has no
flag glyphs, and so that a country reads the same on every platform.

## Brand mark, PSX pads and memory card

`brand_mark.tga`, and `pad_analog.tga`, `pad_digital.tga` and `memcard.tga` in
`assets/consoles/psx/img/`, are original drawings. `tools/gen_launcher_art.py`
builds them from plain shapes and reads no image. They show no console logo.
