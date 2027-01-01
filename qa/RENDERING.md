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

## Scrolling by display start

Copying the picture reads video memory, which is far slower than writing it,
and in V86 mode the copy also has to move the 64 KiB window back and forth.
`vesa_pan.c` avoids it when all text rows scroll up: VBE 4F07h moves the
display start down by the scrolled lines, the status row is copied below the
text, and only the new rows are painted. One ordinary copy returns the picture
to line zero when the spare memory ends.

- Every raster primitive adds `pan_line` when it forms an address. Viewport,
  shadow, mouse and capture offsets stay relative to the visible screen.
- The B800 text bank moves behind the spare memory: 32 blocks of 64 KiB for
  direct color, and up to 512 KiB per plane in total for planar modes.
  `probe_text_bank` fills B800 there, clears everything below it and compares.
  If no spare size passes, or 4F07h fails, the usual bank and the copy are used.
- 4F07h is called after painting, with BL=00h (no wait for retrace).
- The picture goes home before any VBE call from 04h up, and before a 4F02h that
  preserves memory. In planar modes `AX=1406h`, which hands out the pixel
  segment, also turns panning off until the next mode set.
- Scrolling down and scrolling part of the rows still copy.

`qa/spec/test_vesa_pan.py` compares video memory at the BIOS-reported start,
the capture, the picture after it went home, and a full repaint.

## How it paints

Every cell, on every backend, goes through `raster_packed_cell`. It ORs the
glyph's packed rows into a 1-bpp strip in conventional memory. The strip is
flushed when the next cell is not adjacent, its colors differ, the strip is
full, or anything else draws. `S_XSZF` extends an open strip by a
blank itself, without `raster_packed_cell`. A blank cell joins a strip of any ink color. A
Hanzi of one color and up to 12 pixels per half is ORed in one pass
(`raster_pair`).

- Planar (`raster_store`): planes whose ink and paper bits agree take the
  set/reset color. The others take the strip or its complement, so a color
  pair needs one or two passes. Whole bytes are `REP MOVSD` and are never
  read back. Only the partial bytes at the two ends load the latches.
- Direct color, 15/16 bpp (`raster_expand16`): a table of 16 nibbles for the
  current color pair expands the strip straight into the 64 KiB window. A row
  without ink is one `REP STOSD`. Only a scanline that crosses the window, or
  that is repeated for a larger pixel scale, passes through `line_pixels`.
- Direct color, 32 bpp (`raster_expand`, `linear_row`): a table of 4 bit pairs
  expands one scanline, which is then copied through the window.
- A flat 4 GB data segment is entered only for video-to-video scroll copies,
  and for all drawing in a mode that has no window. A chunk is at most 4096
  bytes, with interrupts off for that chunk only. With CR0.PE already set
  (EMM386, JEMM) the window serves everything, and the mode is set without
  the linear flag.
- A copy through the window carries up to 1280 bytes between two bank switches.

## 32-bit instructions, but no 32-bit mode

The loops use 32-bit registers, addressing and string moves from 16-bit code,
which a 386 allows in real and in V86 mode. Protected mode was measured as an
alternative and is not used:

- It would only save the bank switches. A full 114h page needs 44, at
  0.35 us through `WinFuncPtr`, or 1.6 us through INT 10h in V86 mode, against
  70 ms for the page. Pixels are computed by the same instructions either way.
- Under an EMS manager it needs a VCPI client with its own page tables, GDT,
  IDT and stack, entered from the timer interrupt with interrupts off.
- A DPMI client belongs to one program. A resident driver cannot rely on one.

DOSBox-X charges the same for the window and the linear map. A real card may
combine writes to only one of them; that was not measured.

## Cost

`qa/harness/conbench.c`, DOSBox-X, `cycles=30000`, `core=normal`, `HH20.FNT`.
Microseconds per operation, before and after the strip renderer and deferred
painting:

| Operation | 102h planar before | after | 114h 16 bpp before | after |
| --- | ---: | ---: | ---: | ---: |
| Teletype character | 335 | 30 | 2882 | 26 |
| Scroll one row (AH=06h) | 8037 | 61 | 21035 | 62 |
| DOS line of output | 31891 | 1953 | 230685 | 1288 |
| Changed cell + `AX=1500h` | 4514 | 886 | 10630 | 1382 |
| `AX=1500h`, nothing changed | 4394 | 647 | 9692 | 1052 |
| Move caret | 112 | 12 | 113 | 12 |
| Full ASCII page + `AX=1500h` | 104357 | 41193 | 230685 | 69571 |
| Full Chinese page + `AX=1500h` | 164775 | 61790 | 288356 | 89877 |

For teletype, scrolling, DOS output and the caret, the table shows the time the
caller waits. Their pixels are painted later, at most once per tick. DOSBox-X models neither ISA nor PCI video wait states;
real cards were not measured.

One full-width scroll with 70 new characters, painted (`SCROLLED_LINE`), before
and after display-start scrolling. V86 is JEMMEX 5.86 loaded in DOSBox-X:

| Mode | Copy | Display start |
| --- | ---: | ---: |
| 114h, V86 | 94870 | 6591 |
| 114h, real mode | 16207 | 5884 |
| 102h, V86 | 4894 | 4002 |
| 102h, real mode | 4894 | 4002 |

## Size

| | Before | After |
| --- | ---: | ---: |
| File | 65015 | 60959 |
| Resident, planar | 60688 | 54720 |
| Resident, direct color | 60688 | 59968 |
| Free in the segment | 9 | 2783 |

`/25` saves another 8192 bytes. [What each mode keeps](VESA-MEMORY.md#what-each-mode-keeps)
explains the difference.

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
