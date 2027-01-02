# Source layout and editing rules

| Path | Contents |
| --- | --- |
| `common/` | Code shared by several resident modules: `UMB.INC` (DOS UMB allocation), video transaction and exit helpers, the mixed-text classifier `ZJXP.INC`, and C routines |
| `video/*.ASM` | One display driver per file |
| `video/vesa/` | `VESA.COM`: C policy and rendering, assembly entry points |
| `font/`, `input/`, `printer/`, `commands/`, `setup/` | See the main README |

## Text encoding

| Files | Encoding | Line ends |
| --- | --- | --- |
| Uppercase `.ASM`, `.INC` | Strict GB2312, no GBK extension | CRLF, no `^Z` at the end |
| Lowercase sources | ASCII; UTF-8 in `setup/` | LF |

- `make check` runs `tools/check-encoding.py`, which reports the file and line of
  a violation. It rejects a file saved as UTF-8 and half of a Chinese character.
- `.gitattributes` keeps Git from converting the GB2312 files. To read their
  diffs as UTF-8, run this once per clone:
  `git config diff.gb2312.textconv "iconv -f GB2312 -t UTF-8"`
- Write CP437 codes in hex, such as `0B3H`, in operands and in comments. A
  comment may add the GB2312 frame character or a name (`双竖`). A raw CP437 byte
  is half of a Chinese character to an editor. Keep counts and sizes decimal:
  `160` in `HZPOS.INC` is the bytes in one text row, not a character.
- The build converts `setup/*.c` and `docs/README.DOS` to GB2312, so they may
  use only characters that GB2312 has.
- C code tests double-byte ranges with `common/gb2312.h`. The assembly modules
  compare with `0A0H` in some places and `0A1H` in others. Do not unify these:
  `0A0H` is also the display alias of the half block `0DFH`.

## Shared parts of the legacy modules

| Include | Used by | Set by the including file |
| --- | --- | --- |
| `common/UMB.INC` | 14 TSRs | `D_UMB`, `D_UMB0`, `D_NCFP`, `D_LEN` |
| `video/CGATEXT.INC` | CGA11, CGA16 | `CGA_ROWS` |
| `video/INT10CMD.INC`, `INT10SND.INC`, `INT10TSR.INC` | INT10V, INT10K | `E_VECTOR` |
| `video/SCROLWIN.INC` | CGA, EGA, HGA, VGA | |
| `video/SCROLRNG.INC` | EGA, HGA, VGA | `E_ROW` |
| `video/SCROLPLN.INC` | EGA, VGA | `E_LINES` |
| `video/SCROLDEF.INC` | EGA, VGA, HGA | `SC_DEFER`, `SC_STRIP` |
| `video/GLYPHPLN.INC` | EGA, VGA | `E_LINES` |
| `video/VIDTSR.INC` | EGA, HGA, VGA | `D_LEN0` |
| `printer/KINSOKU.INC`, `PAGESET.INC` | PRNT, PRTH | |
| `printer/COLUMN.INC` | PRNT, PRTH | `S_PUTDOT`, `D_020D`, `D_0210`, `D_0230` |

An `IF` in these files marks a difference that the original modules had. Keep it
unless a test shows that both adapters or modules want the same code. Example:
`S_Q` preserves CX in INT10V but leaves its result there in INT10K, so only
INT10V copies the value before dividing the tempo.

## Printing

`COLUMN.INC` settles the background, reverse video and light printing once per
column, and doubles a column by nibbles. PRNT sends its bytes through
`S_PUTDOT`. The command in front of the graphics asks INT 17h for the status
(AH=2). Each graphics byte then relies on the status that the previous AH=0
returned, and asks again only after an error, so a byte costs one BIOS call.
`K_AL` in `S_PUTDOT` is patched for printers with the lowest pin first and for
the P1351, which takes six dots in a byte.

READ24/32/40 render a band row by row (`font/bitmap.c`). Only glyphs that are
printed on their side go dot by dot.

## Refresh of directly written text

Every `D_ZJXP` ticks `INT8.INC` compares B800 with the shadow page and calls
`S_XR` on a difference. `ZJXP.INC` then keeps three marks so that it only does
the work a change needs. VESA.COM has its own timer path and painter and uses
the first two; EGA, VGA and HGA also use the third (`XR_MAP`):

| Mark | Meaning | Reset by |
| --- | --- | --- |
| `D_ROWD` | Rows whose text changed. A row is classified again if it or a neighbor has a mark. A row the classifier wrote to stays marked for the next refresh | Each refresh |
| `D_XRFAR` | A directory branch or a half-block panel depends on rows further away, so all rows are classified. This is a precaution: today the rail between them is converted first, which marks the rows anyway | Each refresh |
| `D_XRMAP` | How each cell was last painted: single, lead, trail or unknown. A cell with the same words and the same state is not painted | `D_XRALL` |

`S_XRTOUCH` sets `D_XRALL` for every INT 10h function that can change text or
pixels. A new function that paints must be in its masks. A new rule in
`frame.c` that looks past the neighboring rows must set `D_XRFAR` in
`frame.inc`, and any byte that can get a nonzero answer from `TextIsFrame` must
pass the test at the top of `S_CORNER`. `qa/spec/test_legacy_refresh.py`
compares this with a machine that has all marks set before every tick, and
`qa/spec/test_vesa_rows.py` does the same for VESA.COM.

A single frame byte can only join a neighbor that is already an alias, which is
at most `0A0H`. `S_QTZF` tests the four neighbors for that first, because most
frame-range bytes in Chinese text are halves of Hanzi.

Three shortcuts keep the classifier away from cells it has no rule for:

- `S_CORNER` looks for the bar beside a corner, or the corner beside a bar,
  before it calls `TextIsFrame`. It reads the table `TextCorners` of `frame.c`
  and knows its flag values.
- The row loop in `S_XR` skips a lone byte with no alias beside it and no bar
  above or below.
- `S_SXSM` scans only columns with a vertical bar in or next to a changed row.
  A conversion can change the answer of the next column, and marks its rows for
  the next refresh.

`qa/spec/test_frame_shortcuts.py` compares them with the full work. Extend the
shortcuts together with the rules.

A scroll in VESA.COM moves text and shadow together, so a comparison cannot
find the rows at the edges of the block. `MarkScroll` marks them.

EGA, VGA and HGA also merge scrolls (`SCROLDEF.INC`). The first scroll after a quiet
refresh period moves the pixels at once. Until the next refresh, further ones
move the B800 text and count lines in `D_SCN`; the refresh moves the pixels once
and paints what differs. While `D_SCN` is not zero, the shadow page describes the
pixels and not the text, so:

- read text from B800, as AH=08h does, not from `D_XPQ`;
- a new INT 10h function that paints, or that gives access to pixels or to the
  shadow, must not be exempt in `S_SCSYNC`;
- output directly followed by `CLI`/`HLT` can stay unpainted, as with VESA.COM.
  Setting AH=14h AL=0Dh BH=1 refreshes on every tick instead of every second one.

`S_SCSYNC` runs a whole refresh, because the text written since the scroll is not
painted either. EGA and HGA draw the prompt line over a text row and save the
pixels below it, so every AH=14h call syncs there. VGA has its own scan lines for
the prompt (`SC_STRIP`).

Moving the CRTC start address would avoid the copy. It is not used:

- AH=14h AL=06h gives programs the pixel segment, and they address it from the
  first text row. A moving start breaks that on all three adapters;
- VGA: the screen shares its 64 KB with the text pages. The 14 rows of room
  before it are text pages 1 to 5;
- EGA: 4 rows of room between the screen and text page 0;
- HGA: the 8 KB banks can wrap, but 25 rows are 8000 of 8192 bytes, so a scan
  line can cross the end of a bank and each drawing loop must handle it.

It would save about 32 KB of 37 KB of bus traffic for one line in a refresh, 20 KB
of 42 KB for ten, and nothing for a full page.

## Painting cells

On EGA and VGA each port write is a bus access, and a cell used to take 12.
`GLYPHPLN.INC` sets the colors up once for:

- a run of one repeated character, up to the end of the row (`S_ZMCHARS`);
- both halves of a Hanzi in one color, written as words from the font buffer
  (`S_ZMPAIR`);
- successive cells of one color in a refresh. `S_XR` sets `D_ZMKEEP`, and
  `S_ZMEND` turns set/reset off at the end. Code that `S_XR` calls between the
  two must not write to display memory itself.

HGA and CGA have no color registers. They also write a Hanzi in one color as
words, and test for inverse and XOR once per glyph instead of once per row.

CGA11 and CGA16 show 10 or 15 of the 25 rows, and all of their display code is
C, in `video/cga_text.c`. `CGATEXT.INC` only holds the interrupt entry and the
installer. `INT_10` pushes the registers in the order of `VideoRegisters`, and
`CgaService` changes them there. A cursor outside the window moves it. Rows that
come into view, also by scrolling, are drawn from the recorded text by
`ShowRow`. Keep these points when editing it:

- Rows, columns and counts are `u16`. With `u8` the compiler widens every
  operand, which made the module 400 bytes larger.
- Loops over words of video memory are `#pragma aux` instructions.
- `build-module.sh` compiles it with `-g=DGROUP`. Without that, the jump table
  of a `switch` is read from the wrong address.

Policy belongs in C, as in `frame.c`. The row loops that write glyphs stay in
assembly: `wcc -0` needs two far pointers there and reloads ES twice per scan
line, 10 instructions against 5.

## Before changing legacy code

- `K_*` labels often name an opcode or operand that is patched at run time
  (`K_DY`, `K_VJXP`, `K_HZ`). `D_TXKG` is patched as well. Do not
  let the assembler choose another encoding there.
- Fixed offsets such as `[0F4H]`, `[100H]` and `[10DH]` are read by other
  modules and by applications.
- A pure refactoring must leave the COM file identical. Copy `build/*.COM`
  first, rebuild, and compare with `cmp`. Change behavior in a separate commit
  that has a test.

## Font readers

- READ0 and READ1 keep the last disk sector (16 characters) and read the disk
  again only for another sector or font. READ1 returns the glyph in the first
  32 bytes of that buffer, so character 0 of a sector is always read.
- READ4 saves, maps and restores the page frame for each glyph. EMS 4.0
  functions 57h (move) and 4Fh (partial map) were 5% and 25% slower in JEMMEX.
- READSL draws outlines in `D_BUF1`, two bits to a dot, and `CHANGE_TO_DOT`
  fills them a word at a time. `HORITOVERT` turns rows into printer columns in
  blocks of 8x8 dots.

## VESA.COM

| File | Responsibility |
| --- | --- |
| `vesa_mode.c` | Decode VBE mode records; also compiled into SETUP and host tests |
| `vesa_init.c` | Installation; discarded with the INIT class |
| `vesa_console.c` | BIOS data area, cursor, deferred painting, scrolling, mode and surface changes |
| `vesa_direct.c` | Direct-color strips; resident only in direct-color modes |
| `vesa_pan.c` | Scrolling by display start, choice of the text bank |
| `vesa_int10.c` | INT 10h dispatch, one function per BIOS service |
| `vesa_status.c` | Input-method status row (AH=14h) |
| `vesa_state.c` | VBE 4F04h save and restore |
| `vesa_font.c`, `vesa_raster.c`, `vesa_mouse.c` | Glyph cache, strip renderer, mouse pointer |
| `vesa.asm`, `vesa_*.asm` | Interrupt entry, bank and linear access, font moves |

`vesa.h` is the interface with assembly. `vesa_console.h` is private to the C
files. Code used after installation, including the mode decoder that
`SetTextRows` calls, must stay out of the INIT class.
