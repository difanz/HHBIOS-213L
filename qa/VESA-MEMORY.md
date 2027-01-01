# VESA.COM memory and manager rules

Painting and its measurements are in `qa/RENDERING.md`. Dispatch between the
window and the linear map is in
[Direct-color dispatch](VBE-RULES.md#direct-color-dispatch).

The file stays a COM: the hot path is one near segment, and `S_UMB` copies a
raw prefix with no fixups. `INIT_TEXT`, the
C part of installation, shares its memory with `text_transfer`: it is done
before the first paint writes there. `INSTALL_TEXT`, the assembly part, runs
after that paint and lies past `image_end`; its stack is above the image.
`tools/build-vesa.sh` fails if the parts overlap or the stack has less than
1536 bytes.

## What each mode keeps

The image is ordered: common code and data up to `core_end`, the direct-color
code and buffers (`DIRECT_TEXT`) up to `resident_end`, and the 8192-byte
`text_transfer` up to `image_end`. Install picks the stop, and points
`transfer` at the text buffer:

| Bytes with PSP | Direct-color code | Text buffer | Resident | `/25` |
| --- | --- | --- | ---: | ---: |
| Planar | dropped | over `DIRECT_TEXT` | 54720 | 46523 |
| 15/16/32 bpp | kept | after it | 59968 | 51765 |

Without banked text, the default needs no buffer either and is the `/25` size.

- A planar install clears `direct_resident`. After that no surface decodes as
  direct color, including one in a saved video state. A direct install keeps
  the planar code, because 43/50 rows may fall back to modes 104h and 106h.
- `/25` refuses every grid above 25 rows, so the second half of the text shadow
  is free. It is 4000 bytes, exactly one 80x25 snapshot, and `transfer` points
  there. `font_sync` compares downloaded glyphs 64 at a time to fit.
- Code called from the planar path must not go into `DIRECT_TEXT`, and
  `vesa_direct.c` must not define data: the compiler would place it in the BSS.

## VESA.COM requires an EMS manager

VESA is the console for a machine that already has an expanded-memory
manager. The manager is how the TSR gets a UMB. The font file already
lives in XMS or EMS. The glyph arena stays in the prefix, as the next
section describes. The manager is not a paint host. There is still no
VCPI client and no DPMI client.

`emm_ready` runs in the install stub, after the font driver is found
and before `initialize` sets a mode. INT 21h `AX=3567h` must point at a
device whose name at offset 10 is `EMMXXXX0`. INT 67h `AH=40h` must
return status 0. EMM386, JEMM386, and JEMMEX all publish that name.
DOSBox-X `ems=true` does too. A manager that is present but has EMS
turned off (the `EMMQXXX0` name) does not pass.

Without that manager the stub prints two lines and exits 1. It does not
change video mode:

```
No EMM.
需要EMM386。
```

The second line is GB2312. VGA.COM, EGA, CGA, and HGA do not call
`emm_ready`. A planar VBE mode installed by VESA.COM does. The UMB is
for this TSR, planar or direct color. `/N` still forces the conventional
copy after the manager check has passed. `S_UMB` still asks DOS for a
high block (strategy `41h`) and, if that alloc fails, stays in
conventional memory. The footprint is the same bytes either way.

Real EMM386 or JEMM runs the guest in V86, so `SMSW` shows PE and
dispatch takes that case of the direct-color rule. DOSBox-X `ems=true`
publishes the same device and does not set PE, so the harness still
takes the linear case. `qa/profiles/vesa-hd.conf` sets `ems=true` for
that reason.

### Glyph arena stays in the prefix

`cache` is 2096 bytes: a 128-byte page of the record index and 1968 bytes of
packed glyphs in 28 slots. A hit is a near pointer and issues no manager
call; the warmed-alphabet tests require that. A miss copies one record into
`large_glyph` and compacts it into the arena. A record replaces a victim of the
same size in place, which costs no scan and retires nothing else; other sizes
take the next arena bytes and retire what they overlap. `raster_packed_cell` copies the
glyph into the strip before any window switch, so no glyph pointer has to
survive `set_win`.

### XMS, EMS, and the two apertures

The font file, including HZK and `HH20.FNT`, already lives in extended
memory. Install prefers XMS (`AH=09h` allocate). EMS is the fallback
(`AH=43h` allocate pages) after `EMMXXXX0` and a version of at least
`40h`. Reads and writes go through `TransferFontBytes`:

- XMS `AH=0Bh` moves between the handle and a conventional buffer.
- EMS `AH=57h` moves between a handle's logical page and a conventional
  buffer. It does not change the visible page frame.

There is no INT 67h `AH=44h` map in this driver, and no `AH=47h` /
`AH=48h` save of the frame. The 128-byte index window is a copy, not a
mapped page. HZK is not paged through the frame.

The EMS page frame is the other 64 KiB aperture. The VESA window is
the one `WinFuncPtr` moves, usually at A000, 64 KiB at a time. They
are not the same object, and they are not guaranteed to be different
addresses. `FRAME=A000` puts the page frame on the graphics window.
Mapping a font page there, then letting `set_win` move that window,
drops the glyph and the pixels into the same hole. Other software
also owns the frame between paints. A map that is left up across a
refresh is a loan of that hole, not a private buffer.

### Aperture rules

The 2096-byte pin stays. These are the rules for any other buffer.

1. Keep the hot records conventional. The pin has to cover the
   26-glyph alphabet with zero manager calls, which is most of the
   1968 glyph bytes. A one-record bounce thrashes that set.
2. Cold bytes stay in the existing XMS handle, or in EMS logical pages
   reached only with `AH=57h`. Do not park the arena in the page frame
   just because an EMS manager is required.
3. Copy into the conventional stage before `raster_packed_cell`. Do not
   remap while a strip is being stored.
4. Do not use INT 67h `AH=44h`. The page frame is not a glyph buffer,
   and `set_win` must not run while that frame points at glyph data.
5. Do not take an XMS lock. V86 cannot use the address.

## What stays conventional

XMS `AH=0Bh` need not be reentrant. IRQ0 calls `tick`, and `tick` calls
`RefreshConsole`, while a foreground program may already be inside
the driver. `RefreshConsole` therefore returns while `xms_depth` is not
zero. The keyboard service (`AX` query while `busy` is set) is narrower: it points `D_B800` at `transfer` and scans with no C
stack and no manager call. Replacing that snapshot with an XMS move
would run HIMEM from that query. A chunked bounce does not help,
because the scan treats the buffer as a text segment and walks all
`text_cells`.

`font_sync` and `font_text` already use `transfer` as the
conventional side of an `AH=0Bh` or `AH=57h` move. Those calls happen
under the renderer lock, not from the keyboard query. Shrinking the
buffer would shrink the bounce those calls need.

## VBE/AF stays off unless `/AF` is set

VBE/AF (Accelerator Functions) is not the INT 10h VBE BIOS. The common
SciTech driver exports 32-bit flat calls for a rectangle copy and a
solid fill. DOSBox-X implements VBE BIOS modes and does not provide
that driver. A few late-1990s S3, Cirrus, and Tseng packs shipped one.
Coverage is the card plus that module, not "VESA is present."

Chinese glyphs are a 1bpp packed row expanded to 16bpp. An AF copy
does not replace that walk. Calling a 32-bit AF table would need VCPI
or DPMI, which this TSR does not use. Under EMM the CPU is already in
V86, where the CR0 switch is illegal.

The install switch is `/AF` to enable and `/AF-` to disable. Default
off: omitting the switch leaves the resident byte `af_on` clear, the
same as `/AF-`. No AF device is a no-op. This image parses the switch
and stores it. It does not call an AF entry, so `/AF` does not change
pixels on DOSBox-X or on a card with no real-mode accelerator entry.
An unknown switch, including `/A` without `F`, is rejected with the
usage line. Do not call a 32-bit AF entry from this TSR.

## Protected mode is private

The painter does not call VCPI or DPMI, and it does not load a server,
CWSDPMI, or any other host. There is no VCPI probe, no DPMI probe, and
no switch that selects either one. What runs when PE is set is
[Direct-color dispatch](VBE-RULES.md#direct-color-dispatch).
