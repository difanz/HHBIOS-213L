/* Installation: choose a VBE mode, a font and a safe text aperture. Linked into
 * INIT, which the resident image discards. */
#include "vesa_console.h"

static void CommitDirect(u16 far_off, u16 far_seg) {
  u16 bank = WindowCanBank(&screen);
  u16 lfb = (u16)(screen.physical != 0);
  if (!bank) {
    far_off = 0;
    far_seg = 0;
  }
  note_direct_window(far_off, far_seg, bank, lfb);
}

u16 CALL initialize(void) {
  struct BiosRegisters bios_registers;
  u8 controller[256];
  u8 mode_info[256];
  u16 version;
  u16 modes_seg;
  u16 modes_off;
  u16 n;
  u16 number;
  u16 previous_mode;
  u16 font_missing = 0;
  struct VbeSurface best_linear;
  u32 best_score = 0xffffffffUL;
  u8 have_linear = 0;
  u16 best_far_off = 0;
  u16 best_far_seg = 0;
  if (keyboard_segment) {
    prompt_attr = *PTR(u8, keyboard_segment, 0x10a);
  }
  ClearBytes(controller, sizeof(controller));
  ClearBytes(&bios_registers, sizeof(bios_registers));
  bios_registers.ax = 0x4f00;
  bios_registers.es = resident_segment;
  bios_registers.di = (u16)controller;
  bios(&bios_registers);
  if (bios_registers.ax != 0x004f || controller[0] != 'V' ||
      controller[1] != 'E' || controller[2] != 'S' || controller[3] != 'A' ||
      (controller[10] & 2)) {
    return 1;
  }
  version = ReadLittleEndianWord(controller + 4);
  vbe_version = version;
  video_blocks = ReadLittleEndianWord(controller + 18);
  if (version < 0x100) {
    return 1;
  }
  modes_off = ReadLittleEndianWord(controller + 14);
  modes_seg = ReadLittleEndianWord(controller + 16);
  /* An explicit /M selects one mode. Otherwise prefer a planar mode,
   * trying 102h before the advertised list. Direct-color linear modes are
   * the fallback when the BIOS has no planar console mode; 16 bpp ranks
   * ahead of 15 bpp and 32 bpp, then the smaller surface. */
  linear_color = 0;
  for (n = 0; n < 257; ++n) {
    if (!n) {
      number = requested_mode;
    } else {
      if (mode_selected) {
        break;
      }
      if (modes_off > 0xfffd || (!modes_seg && !modes_off)) {
        break;
      }
      number = *PTR(u16, modes_seg, modes_off);
      modes_off += 2;
      if (number == 0xffff) {
        break;
      }
    }
    ClearBytes(mode_info, sizeof(mode_info));
    ClearBytes(&bios_registers, sizeof(bios_registers));
    bios_registers.ax = 0x4f01;
    bios_registers.cx = number;
    bios_registers.es = resident_segment;
    bios_registers.di = (u16)mode_info;
    bios(&bios_registers);
    if (bios_registers.ax == 0x004f &&
        DecodeConsoleModeInfo(&screen, mode_info, version, number)) {
      if (screen.format == FORMAT_PLANAR4) {
        banked_text_allowed =
            (u8)(version >= 0x102 && mode_info[29] > 0 && screen.window < 2 &&
                 (mode_info[2 + screen.window] & 1) && WindowCanBank(&screen));
        if (font_open()) {
          vbe_mode = 1;
          linear_color = 0;
          note_direct_window(0, 0, 0, 0);
          break;
        }
        font_missing = 1;
      } else if (mode_selected) {
        banked_text_allowed = WindowCanBank(&screen);
        linear_color = 1;
        if (font_open()) {
          vbe_mode = 1;
          CommitDirect(ReadLittleEndianWord(mode_info + 12),
                       ReadLittleEndianWord(mode_info + 14));
          break;
        }
        font_missing = 1;
        linear_color = 0;
      } else {
        /* 16 bpp, then 15, then 32; smaller area wins inside a depth. */
        u32 score = MultiplyWide(screen.width, screen.height);
        if (screen.bpp == 15) {
          score += 100000000UL;
        } else if (screen.bpp == 32) {
          score += 200000000UL;
        }
        if (!have_linear || score < best_score) {
          best_linear = screen;
          best_score = score;
          best_far_off = ReadLittleEndianWord(mode_info + 12);
          best_far_seg = ReadLittleEndianWord(mode_info + 14);
          have_linear = 1;
        }
      }
    }
  }
  if (!vbe_mode && have_linear) {
    UseSurface(&best_linear);
    banked_text_allowed = WindowCanBank(&screen);
    if (!font_open()) {
      return 4;
    }
    vbe_mode = 1;
    CommitDirect(best_far_off, best_far_seg);
  }
  if (!vbe_mode) {
    return font_missing ? 4 : 1;
  }
  preferred = screen;
  banked_text = linear_color ? 0 : banked_text_allowed;
  scan_lines = requested_rows == 43 ? 350 : 400;
  SetTextGeometry(requested_rows, requested_rows == 25 ? 16 : 8);
  if (requested_rows > 25) {
    cursor_shape = 0x0607;
  }
  if (!IsClassicSurface(requested_rows) && !banked_text_allowed &&
      !linear_color) {
    return 1;
  }
  /* Put all eight logical text pages in spare VRAM where available. This
   * also avoids page 1..7 aliasing visible pixels on 64 KiB VGA mappings.
   * Linear modes start without that bank; the aperture probe may claim it. */
  page_count = banked_text ? 32768U / page_bytes : 1;
  /* On a 64 KiB aliasing aperture, reserve B800's first 4 KiB and place
   * scanout across a line-aligned wrap. The CPU start must be paragraph
   * aligned too. Geometry is kept out of the character classifier. */
  if (linear_color) {
    display_start = 0;
    split_line = 0;
  } else if (!banked_text) {
    n = (screen.pitch * screen.height - 0x8000U + screen.pitch - 1) /
        screen.pitch;
    while ((n * screen.pitch) & 15) {
      ++n;
    }
    display_start = 0U - n * screen.pitch;
    split_line = n - 1;
  }
  ClearBytes(&bios_registers, sizeof(bios_registers));
  bios_registers.ax = 0x1130;
  bios_registers.bx = 0x0600;
  bios(&bios_registers);
  font_segment = bios_registers.es;
  font_offset = bios_registers.bp;
  if (!font_segment) {
    return 2;
  }
  ClearBytes(&bios_registers, sizeof(bios_registers));
  bios_registers.ax = 0x0f00;
  bios(&bios_registers);
  previous_mode = bios_registers.ax & 127;
  ClearBytes(&bios_registers, sizeof(bios_registers));
  bios_registers.ax = 0x4f03;
  bios(&bios_registers);
  if (bios_registers.ax == 0x004f) {
    previous_mode = bios_registers.bx & 0x7fff;
  }
  if (ActivateConsole(0)) {
    return 0;
  }
  /* Nothing has been hooked yet. A failed bank/aperture probe must not
   * strand the caller in a partially configured graphics mode. */
  active = 0;
  UpdateKeyboardState();
  ClearBytes(&bios_registers, sizeof(bios_registers));
  if (previous_mode >= 0x100) {
    bios_registers.ax = 0x4f02;
    bios_registers.bx = previous_mode;
  } else {
    bios_registers.ax = previous_mode;
  }
  bios(&bios_registers);
  return 3;
}
