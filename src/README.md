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
| `video/CGATEXT.INC` | CGA11, CGA16 | `CGA_ROWS` and the row geometry |
| `video/INT10CMD.INC`, `INT10SND.INC`, `INT10TSR.INC` | INT10V, INT10K | `E_VECTOR` |
| `video/SCROLWIN.INC` | CGA, EGA, HGA, VGA | |
| `video/SCROLRNG.INC` | EGA, HGA, VGA | `E_ROW` |
| `video/SCROLPLN.INC` | EGA, VGA | `E_LINES` |
| `video/VIDTSR.INC` | EGA, HGA, VGA | `D_LEN0` |
| `printer/KINSOKU.INC`, `PAGESET.INC` | PRNT, PRTH | |

An `IF` in these files marks a difference that the original modules had. Keep it
unless a test shows that both adapters or modules want the same code. Example:
`S_Q` preserves CX in INT10V but leaves its result there in INT10K, so only
INT10V copies the value before dividing the tempo.

## Before changing legacy code

- `K_*` labels often name an opcode or operand that is patched at run time
  (`K_DY`, `K_VJXP`, `K_HZ`). `D_TXKG` is patched as well. Do not
  let the assembler choose another encoding there.
- Fixed offsets such as `[0F4H]`, `[100H]` and `[10DH]` are read by other
  modules and by applications.
- A pure refactoring must leave the COM file identical. Copy `build/*.COM`
  first, rebuild, and compare with `cmp`. Change behavior in a separate commit
  that has a test.

## VESA.COM

| File | Responsibility |
| --- | --- |
| `vesa_mode.c` | Decode VBE mode records; also compiled into SETUP and host tests |
| `vesa_init.c` | Installation; discarded with the INIT class |
| `vesa_console.c` | BIOS data area, cursor, deferred painting, scrolling, mode and surface changes |
| `vesa_int10.c` | INT 10h dispatch, one function per BIOS service |
| `vesa_status.c` | Input-method status row (AH=14h) |
| `vesa_state.c` | VBE 4F04h save and restore |
| `vesa_font.c`, `vesa_raster.c`, `vesa_mouse.c` | Glyph cache, strip renderer, mouse pointer |
| `vesa.asm`, `vesa_*.asm` | Interrupt entry, bank and linear access, font moves |

`vesa.h` is the interface with assembly. `vesa_console.h` is private to the C
files. Code used after installation, including the mode decoder that
`SetTextRows` calls, must stay out of the INIT class.
