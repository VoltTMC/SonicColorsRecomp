# Game UI art at runtime

The new options menu draws the game's own UI art, read from the player's disc when the game
runs. Nothing copyrighted ships with the recomp. This page describes the file formats, from the
CPK down to sprite rectangles, as found in **SNCP8P** (Sonic Colours, PAL). The loader is
`runtime/ui/game_ui_assets.{h,cpp}` (parsing and decoding, no GPU) and
`runtime/ui/game_ui_assets_gpu.{h,cpp}` (ImGui textures for D3D11 and Vulkan).

## Where the files are

All UI archives are inside `files/sonic2010_0.cpk`. Nothing in the game's own disc layer helps
here: the game reads the CPK through its own CRI code, so the loader opens the installed
`<data>/files/sonic2010_0.cpk` itself (`Disc_DataDir()`). A music mod's patched CPK only changes
audio, so the loader ignores it.

| Menu | CPK path | U8 members |
|---|---|---|
| Title → Options | `ui/ui_option_<l>.arc` | `arc/ui_option.gncp`, `arc/ui_option.tls` |
| Pause | `ui/ui_game_<l>.arc` | `arc/ui_pause.gncp`, `arc/ui_pause.tls` (also `ui_gameplay_*`, `ui_lockon_cursor`, …) |
| Button prompts, loading | `ui/ui_resident_<l>.arc` | `arc/ui_btn_guide.*`, `arc/ui_loading.*` |

`<l>` is the language: `e` English, `f` French, `g` German, `i` Italian, `j` Japanese, `s`
Spanish (`GameUi_LanguageSuffix` maps `Config::language` to it). The text images, such as "SOUND" and
"OFF / ON", are in the language's archive. The frame and icon art is the same in every
language.

## CRI CPK

- Offset 0: a `CPK ` chunk (16-byte header), then an `@UTF` table at 0x10 with one row:
  `TocOffset` = 0x800, `ContentOffset` = 0x2C000, `Files` = 3180, `Align` = 0x800, plus `GtocOffset`
  (load groups). No `ItocOffset` or `EtocOffset`.
- `TOC ` chunk at `TocOffset`: an `@UTF` table with the columns `DirName`, `FileName`, `FileSize`,
  `ExtractSize`, `FileOffset`, `ID`, `UserString`.
- A file starts at `FileOffset + min(TocOffset, ContentOffset)`, that is, `FileOffset + 0x800`.
- **The TOC repeats files.** Most files are stored several times, once per load group (for
  example, 18 rows for `ui/ui_ch_result_e.arc`), and there are 1795 unique paths. All copies are
  identical, so the loader keeps the first one. This is also why CriCodecs cannot rebuild this CPK
  (see `tools/music_asset_pkg/cpk_patch.py`).
- `@UTF` table layout (big-endian, offsets after the 8-byte `@UTF`+size): rows, strings and data
  offsets, table name, column count (u16), row length (u16), row count. Each column is a flags
  byte (storage `0x10` zero / `0x30` constant / `0x50` per row; type `0` u8 … `7` s64, `8` float, `0xA` string,
  `0xB` data) followed by a name offset. These tables are not scrambled. The loader still
  handles the standard XOR scramble (`0x655F`, `×0x4115`).

### CRILAYLA

A member is compressed when `FileSize < ExtractSize`; the data then starts with `CRILAYLA`.
- +8: body size, little-endian (u32). +12: offset of the raw header, little-endian (u32).
- The first 0x100 bytes of the output are stored raw at `0x10 + headerOffset`. The rest is an
  LZ stream that is read **backwards**, bit by bit from the byte before that raw block, and
  written from the end of the output towards the start.
- Each token starts with a flag bit. A 0 flag means a literal: the next 8 bits are one byte. A 1
  flag means a back-reference: a 13-bit distance (+3) and a length of 3 + a variable-length code
  that reads 2, 3, 5 and 8 bits, then further 8-bit groups while they read 255.
- Output size = `0x100 + body size` = `ExtractSize`. Example: `ui_option_e.arc` is 124 324 bytes
  in the CPK and 465 632 bytes once decompressed.

## U8 archive (`.arc`)

This is the standard Nintendo U8 format. The magic is `55 AA 38 2D`, followed by the root-node
offset (0x20), the header size and the data offset. Each node is 12 bytes: the type (0 = file,
1 = directory), a 24-bit name offset, then the data offset and size. A directory node stores
its parent index and one-past-its-last-node instead of data offset and size. Each archive has
one directory, `arc/`.

## TPL textures (`.tls`)

Standard GX TPL: magic `00 20 AF 30`, image count, offset of a table of (image header, palette
header). Image header: height (u16), width (u16), GX format (u32), data offset (u32), then
wrap / filter / LOD fields. Decoding goes through `GXTex_Decode` in `runtime/gx/texture_decode.cpp`,
the renderer's own decoder; there is no new decoder.

`ui_option.tls` has 13 textures:

| # | Size | Format | What |
|---|---|---|---|
| 0 | 312×192 | IA4 | bitmap font: punctuation, digits, A–Z, a–z |
| 1 | 256×73 | CMPR | blue gradient band |
| 2 | 64×32 | IA4 | cloud puff |
| 3 | 256×256 | CMPR | star field (background tile) |
| 4 | 256×64 | IA8 | milky-way strip |
| 5 | 512×128 | CMPR | milky-way band |
| 6 | 96×84 | IA4 | **frame pieces**: 9-slice corners and edges, cursor arrow, blocks, scan line |
| 7 | 160×52 | IA4 | **page icons**: round icon, wrench, Mii, speaker, film, lock |
| 8 | 32×32 | IA4 | halftone dot pattern |
| 9 | 168×288 | IA4 | **row labels**: OPTIONS, SOUND, TEXT, NAVIGATOR, SUPER SONIC, OFF/ON, MOVIE, 1P/2P … |
| 10 | 80×184 | IA4 | language names (にほんご, English, Français, …) and digits |
| 11 | 64×64 | CMPR | soft round glow |
| 12 | 100×48 | IA4 | "Japanese / English" (voice choice) |

`ui_pause.tls`: 240×140 IA4, 80×96 IA8 (window frame pieces), 128×96 IA8 (background).

## CSD project (`.gncp`)

The `.gncp` file is the Wii build of Sonic Team's CSD format: the same layout as the X360/PC
`.xncp` (see XNCPLib), but big-endian, with `NGIF` in place of `NXIF`.

- `NGIF` header: magic, chunk size (little-endian), chunk count, offset of the first chunk
  (0x20), size of the chunk data, offset and size of the `NOF0` pointer table.
- `nCPJ` chunk at 0x20. **All offsets below count from the start of this chunk** (file offset 0x20).
  - +0x10: root-node offset. +0x14: project-name offset ("Root" for these files).
- **Node** (0x18 bytes): scene count, scene-table offset (u32 per scene), scene-ID-table offset
  ({name offset, scene index}, sorted by name), child-node count, child-node offset (nodes
  stored inline), child-ID-table offset. `ui_option` and `ui_pause` have no child nodes.
- **Scene**:

  | Off | |
  |---|---|
  | 0x00 | version (3) |
  | 0x04 | Z index (float) |
  | 0x08 | frame rate (30.0) |
  | 0x14 / 0x18 | texture count / sizes (2 floats each, as fractions of 640×480: 0.4875 × 640 = 312) |
  | 0x1C / 0x20 | sub-image count / list |
  | 0x24 / 0x28 | cast-group count / list |
  | 0x2C / 0x30 | cast count / cast dictionary |
  | 0x34 / 0x38 / 0x3C | animation count / key-frame data / animation dictionary |
  | 0x40 | aspect ratio (1.3333) |
  | 0x44 / 0x48 | animation frame data / cast table |

- **Sub-image** (0x14 bytes): texture index (u32), then u0, v0, u1, v1 (floats, 0..1).
- **Cast group** (0x10 bytes): cast count, cast-offset table, unknown, hierarchy offset. The
  hierarchy has one entry of 8 bytes per cast, `{first child, next sibling}` (-1 means none), and
  cast 0 is the root.
- **Cast dictionary** (0xC bytes per entry): name offset, group index, cast index. Names repeat
  within a scene (for example, there are three `cb` casts in `option_frame`, one per layer).
- **Cast** (0x74 bytes):

  | Off | |
  |---|---|
  | 0x04 | type: 0 null (a grouping node), 1 sprite, 2 font text |
  | 0x08 | enabled |
  | 0x0C–0x2B | quad corners TL, BL, TR, BR (x, y), fractions of 640×480, around the cast's origin |
  | 0x30 | CastInfo offset (the default pose) |
  | 0x38 | flags: **0x400 mirror X, 0x800 mirror Y** (the right and bottom 9-slice pieces reuse the left / top UVs) |
  | 0x3C / 0x40 | pattern count / list of sub-image indices (s32; -1 means an empty slot) |
  | 0x44 / 0x48 | font characters / font name (type 2) |
  | 0x50 / 0x54 | width / height in pixels (640×480 layout) |

- **CastInfo**: +0 hide flag, +4 / +8 translation (fractions of 640×480, relative to the parent),
  +0xC rotation (degrees), +0x10 / +0x14 scale, +0x18 pattern index (float, an index into the
  cast's pattern list, -1 = none, which means a plain colour quad), +0x1C colour (RGBA, R in the high
  byte), +0x20…+0x2C gradient colours TL, BL, TR, BR.

Children inherit their parent's transform. For example, in `option_frame` the corners `lt` … `rb`
sit at ±5 px under the 10×10 `cm` centre, which is scaled 48×25, so the default frame is
480×250 with 19 px corners.

Animations (the key-frame data at scene +0x38) are **not parsed**. The menu animates in its own
code.

### Scenes and casts in `ui_option.gncp`

The names the plan calls "casts" (`option_frame`, `option_icon_cursor`, `option_text_0..3`) are
**scenes**. There is no `option_text_3`; the file has eight scenes in all. The parts inside the scenes are casts:

| Scene | Casts of interest (sprite, size, texture) |
|---|---|
| `option` | full-screen background: `bg_0`…`bg_7` (star tiles, tex 3), `bg_t_l` / `bg_b_l` bands (tex 1), `molkyway_*` (tex 4 / 5), `cloud_*` (tex 2), `img_arrow_1..3` (14×20 cursor arrow), `word_result` |
| `option_frame` | 9-slice window frame, three layers: `lt ct rt / lm cm rm / lb cb rb` (19 px corners, tex 6), `scanline`, `line_1..4` |
| `option_icon` | `icon_1..4` (48×48 round icon), `icon_img` (the four page glyphs: 22×31, 23×35, 29×18, 34×32; tex 7) |
| `option_icon_cursor` | `icon_brilliance` (selection sparkle) |
| `option_text_0` | a settings row: `bg_l` / `bg_c` / `bg_r` (row background; `bg_c` is a colour quad), `cursor_l1/l2/r1/r2` (arrows), `block_0..4` and `block_brilliance` (the row bullets and their glow), `word_*` labels (168×24) and `choice_*` values (80×24) from tex 9 / 10 / 12 |
| `option_text_0b` | a shorter row set with only `word_jimaku` (subtitles) and `word_onsei` (voice) |
| `option_text_1` | the movie row: `word_movie`, `word_no`, and `num`, a font cast (the digits) |
| `option_text_2` | the profile rows: `word_name` ("Change Name"), `word_mii` ("Change Mii or Icon") |

The full list, with positions, parents and UVs for every cast in both archives, is written by
the test to `casts.txt` (see below).

### `ui_pause.gncp`

Scenes `cursor`, `hint`, `pause`. `pause` is a window frame in two layers. Most of its casts are
unnamed (`Cast_02xx`); the named ones are `mat_*`, `vc*`, `sx_*` and `line`. They use tex 1, and
`bg` uses tex 2. The menu words (`word_1..3`) are hidden 1 px casts: the game draws the text
itself.

## API

```cpp
// GPU-free (game_ui_assets.h)
GameUiCpk cpk;  cpk.Open(".../files/sonic2010_0.cpk");
GameUiPack pack;  GameUi_LoadPack(cpk, "ui/ui_option_e.arc", pack);
GameUiSprite s;  pack.Sprite("ui_option", "option_frame", "lt", s);   // texture, UVs, 19x19
pack.Find("ui_option")->csd.Find("option_frame")->casts;                // everything else

// In the game (game_ui_assets_gpu.h): language and disc path filled in, textures for the
// overlay's renderer
GameUiDrawSprite d;
if (GameUiAssets_Sprite("ui_option", "ui_option", "option_frame", "lt", d))
    ImGui::GetForegroundDrawList()->AddImage(d.texture, p, p + d.size * scale, d.uv0, d.uv1);
```

- `GameUiAssets_Pack` loads and caches one archive. A failed load is logged once and not retried.
- The D3D11 backend needs `GameUiAssets_SetD3D11Device(device)` next to `UiImage_SetDevice` in
  `Overlay_Init`. The Vulkan backend needs nothing: it is used when ImGui's renderer is
  `imgui_impl_vulkan`. A texture is uploaded on its first use, with a one-off submit on the
  graphics queue, so preload the textures while the menu opens.
- Call `GameUiAssets_ReleaseGpu()` before the ImGui renderer shuts down (`Overlay_Shutdown`).
- Nothing in the game calls these yet (phase 4 wires them in).

## Test

```bash
./scripts/cmake.sh --build --preset linux-clang --target scr_game_ui_assets_test
out/scr_game_ui_assets_test [path/to/sonic2010_0.cpk] [out dir]
```

The test always checks a synthetic U8 archive and an IA8 TPL. When `game/SNCP8P/files/sonic2010_0.cpk`
exists, it also loads `ui_option_e.arc` and `ui_game_e.arc`, checks the scenes and casts the menu
needs (including the 19×19 IA4 frame corner and the mirrored `rb`), and writes the following to
`build/linux-clang/game_ui_assets_test/`:
- `ui_option/`, `ui_game/`: every texture as a PNG, plus `casts.txt`;
- `sprites/`: the menu's sprites, cropped as drawn (mirroring applied).

Loading both archives takes about 30 ms.
