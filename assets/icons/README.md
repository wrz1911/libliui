# Icon assets

These SVGs are a generic subset extracted from Lyren's `assets/icons/` at commit
`f1760fbb8da774f95e0cb39ff081160d7a2abad6`.

Lyren icon assets are licensed under the ISC License, Copyright (c) 2026 Lyren
Contributors; see [`LICENSE`](LICENSE) and
[`../../licenses/lyren-icons-ISC.txt`](../../licenses/lyren-icons-ISC.txt).
The Lyren application icon, service/platform logos, and music/lyrics transport
icons are not included here. Applications can register their own SVG icons at
runtime with `libliui_core_register_icon` and draw them with
`libliui_core_canvas_draw_icon`; register before an icon is first rasterized
because the glyph/icon atlas caches rendered sizes.
