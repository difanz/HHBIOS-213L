# VESA console rendering

`VESA.COM` is a 16-bit real-mode TSR. Text lives in B800 and the BIOS data
area. Pixels follow it, as they do on a text adapter.

## When it paints

BIOS text output (`INT 10h` AH=06h, 07h, 09h, 0Ah, 0Eh and 13h) stores to B800
and the BDA and returns. The call paints only
if no paint ended in the current BIOS tick, so a typed character appears at
once and a burst does not repaint per character. Otherwise the timer hook
paints on its next tick. After a slow paint the foreground gets at least as
many ticks as the paint used.

`AH=02h` draws the caret at once, but only the first time in a tick. The timer
places it after that.

These calls paint first when output is pending: AH=0Ch, 0Dh, 15h, 4Fh and the
capture calls `AX=1408h`, `140Fh`, `1412h`, `1414h`. `AX=1500h` is the explicit
synchronizer for tests and tools.

A full-width scroll moves B800 at once and only records the region and row
count for the pixels. Further scrolls of the same region and direction add to
that count. The next paint moves pixels and shadow once, then draws the cells
that still differ. `qa/spec/test_vesa_deferred.py` compares random output with
one full repaint of the final text.

## How it paints

Every cell, on every backend, goes through `raster_packed_cell`. It ORs the
glyph's packed rows into a 1-bpp strip in conventional memory. The strip is
flushed when the next cell is not adjacent, its colors differ, the strip is
full, or anything else draws. A blank cell joins a strip of any ink color.

- Planar (`raster_store`): planes whose ink and paper bits agree take the
  set/reset color. The others take the strip or its complement, so a color
  pair needs one or two passes. Whole bytes are `REP MOVSD` and are never
  read back. Only the partial bytes at the two ends load the latches.
- Direct color (`raster_expand`, `linear_row`): a table of 16 nibbles (15/16
  bpp) or 4 bit pairs (32 bpp) for the current color pair expands one
  scanline, which is copied through the 64 KiB window in real mode.
- A flat 4 GB data segment is entered only for video-to-video scroll copies,
  and for all drawing in a mode that has no window. A chunk is at most 4096
  bytes, with interrupts off for that chunk only. With CR0.PE already set
  (EMM386, JEMM) the window serves everything. There is no 32-bit code, VCPI
  or DPMI client.

## Cost

`qa/harness/conbench.c`, DOSBox-X, `cycles=30000`, `core=normal`, `HH20.FNT`.
Microseconds per operation, before and after the strip renderer and deferred
painting:

| Operation | 102h planar before | after | 114h 16 bpp before | after |
| --- | ---: | ---: | ---: | ---: |
| Teletype character | 335 | 31 | 2882 | 34 |
| Scroll one row (AH=06h) | 8037 | 61 | 21035 | 62 |
| DOS line of output | 31891 | 2130 | 230685 | 1791 |
| Changed cell + `AX=1500h` | 4514 | 886 | 10630 | 1584 |
| `AX=1500h`, nothing changed | 4394 | 646 | 9692 | 1157 |
| Move caret | 112 | 12 | 113 | 12 |
| Full ASCII page + `AX=1500h` | 104357 | 41193 | 230685 | 89877 |
| Full Chinese page + `AX=1500h` | 164775 | 98865 | 288356 | 149082 |

For teletype, scrolling, DOS output and the caret, the table shows the time the
caller waits. Their pixels are painted later, at most once per tick. DOSBox-X models neither ISA nor PCI video wait states;
real cards were not measured.

## Size

| | Before | After |
| --- | ---: | ---: |
| File | 65015 | 62005 |
| Resident, direct color (`resident_end`) | 52487 | 49359 |
| Resident, banked text (`image_end`) | 60688 | 57552 |
| Free below the COM limit | 9 | 3019 |

## Limits

- A glyph that is not cached is fetched with an XMS or EMS move, also when the
  timer paints. XMS block moves need not be reentrant (Jemm before 5.70 was
  not), so `hook_xms` counts the calls in progress and `RefreshConsole` waits
  for a tick outside them. If another program hooked the driver later and is
  still there, VESA.COM refuses to unload. With the font in EMS there is no
  such guard: hooking INT 67h would hide the `EMMXXXX0` name that programs look
  for at its segment.
- `READ5.COM` also calls XMS from the timer when VGA, EGA or HGA refreshes text
  written to B800. That path has no guard.
- Output followed by `CLI`/`HLT` with no further tick may stay unpainted
  after its first character.
