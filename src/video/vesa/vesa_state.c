/* VBE function 04h: save and restore the console with the BIOS video state. */
#include "vesa_console.h"

static u8 ReadPortByte(u16 port);
#pragma aux ReadPortByte = "in al,dx" parm[dx] value[al];
static void WritePortByte(u16 port, u8 value);
#pragma aux WritePortByte = "out dx,al" parm[dx][al];

static int IsSavedSurfaceValid(const struct VbeSurface* saved, u16 rows) {
  if (!font_choose(saved->width, saved->height, rows, 0)) {
    return 0;
  }
  if (DirectConsole(saved)) {
    return direct_resident;
  }
  return saved->width >= 800 && saved->width <= 4096 && saved->height >= 600 &&
         saved->height <= 2160 && saved->pitch >= (saved->width + 7) / 8 &&
         saved->pitch <= 512 && !(saved->pitch & 1) &&
         saved->segment == 0xa000 && saved->window_kb == 64 &&
         saved->granularity_kb && saved->granularity_kb <= 64 &&
         !(64 % saved->granularity_kb) && saved->window < 2 &&
         saved->format == FORMAT_PLANAR4 && saved->bpp == 4 &&
         saved->planes == 4;
}

/* Native state restore is still responsible for the caller's opaque buffer.
 * Re-establish our owned surface through the mode API afterwards: some BIOSes
 * restore VGA registers but lose extended timing or mode bookkeeping. Preserve
 * the resulting BIOS data and palette, including components not requested by
 * the caller's mask. Only our validated console records take this path. */
static int RestoreSurface(void) {
  u8 bda[37];
  u8 colors[768];
  u8 attributes[21];
  u8 mask;
  u8 attribute_index;
  u8 dac_index;
  u16 i;
  struct BiosRegisters bios_registers;
  for (i = 0; i < 30; ++i) {
    bda[i] = ReadBdaByte(0x49 + i);
  }
  for (i = 0; i < 7; ++i) {
    bda[30 + i] = ReadBdaByte(0x84 + i);
  }
  attribute_index = ReadPortByte(0x3c0);
  mask = ReadPortByte(0x3c6);
  dac_index = ReadPortByte(0x3c8);
  for (i = 0; i < 21; ++i) {
    ReadPortByte(0x3da);
    WritePortByte(0x3c0, (u8)i);
    attributes[i] = ReadPortByte(0x3c1);
  }
  ReadPortByte(0x3da);
  WritePortByte(0x3c0, attribute_index);
  WritePortByte(0x3c7, 0);
  for (i = 0; i < 768; ++i) {
    colors[i] = ReadPortByte(0x3c9);
  }
  ClearBytes(&bios_registers, sizeof(bios_registers));
  bios_registers.ax = 0x4f02;
  bios_registers.bx = screen.mode | 0x8000;
  if (linear_color && screen.physical && direct_lfb_ok()) {
    bios_registers.bx |= 0x4000;
  }
  bios(&bios_registers);
  for (i = 0; i < 30; ++i) {
    WriteBdaByte(0x49 + i, bda[i]);
  }
  for (i = 0; i < 7; ++i) {
    WriteBdaByte(0x84 + i, bda[30 + i]);
  }
  WritePortByte(0x3c8, 0);
  for (i = 0; i < 768; ++i) {
    WritePortByte(0x3c9, colors[i]);
  }
  WritePortByte(0x3c6, mask);
  WritePortByte(0x3c8, dac_index);
  for (i = 0; i < 21; ++i) {
    ReadPortByte(0x3da);
    WritePortByte(0x3c0, (u8)i);
    WritePortByte(0x3c0, attributes[i]);
  }
  ReadPortByte(0x3da);
  WritePortByte(0x3c0, attribute_index);
  display_pitch = screen.pitch;
  return bios_registers.ax == 0x004f;
}

/* The VBE hardware-state buffer remains BIOS-owned. Append one 64-byte
 * private record, advertised by the size query; never enlarge the BIOS part. */
void TransferVideoState(void) {
  struct BiosRegisters size;
  struct VbeSurface saved;
  u16 action = request.dx & 255;
  u16 flags = request.cx;
  u16 offset;
  u16 i;
  u8 was_active = active;
  u8 was_cursor = cursor_visible;
  u8 FAR* record;
  size = request;
  size.dx &= 0xff00;
  bios(&size);
  if (size.ax != 0x004f) {
    request.ax = size.ax;
    return;
  }
  if (size.bx >= 1023) {
    request.ax = 0x014f;
    return;
  }
  if (!action) {
    request.ax = size.ax;
    request.bx = size.bx + 1;
    return;
  }
  if (action > 2 || request.bx > 65535U - (size.bx + 1) * 64U) {
    request.ax = 0x014f;
    return;
  }
  offset = request.bx + size.bx * 64;
  record = PTR(u8, request.es, offset);
  /* The software cursor is part of pixel memory, not BIOS state. Remove it
   * before saving so restoration will not add a second XOR cursor. */
  if (action == 1 && active) {
    HideCursor();
    was_active = active;
  }
  /* Either VGA hardware or extended VBE registers can change the layout.
   * Remove the cursor while its old bank/stride is still accessible. */
  if (action == 2 && (flags & 9)) {
    was_active = SuspendConsole();
  }
  bios(&request);
  if (request.ax != 0x004f) {
    active = was_active;
    UpdateKeyboardState();
    if (action == 2 && (flags & 9) && active) {
      mouse_resume();
    }
    if (was_cursor && !cursor_visible) {
      ShowCursor();
    }
    return;
  }
  if (action == 1) {
    for (i = 0; i < 64; ++i) {
      record[i] = 0;
    }
    record[0] = 'H';
    record[1] = 'H';
    record[2] = 'V';
    record[3] = 1;
    record[4] = active;
    record[5] = logical_mode;
    record[6] = direct;
    record[7] = (u8)active_page;
    record[8] = policy;
    record[9] = hanzi;
    record[10] = (u8)cursor_shape;
    record[11] = (u8)(cursor_shape >> 8);
    record[12] = cursor_on;
    record[13] = (u8)flags;
    record[14] = traditional;
    record[15] = blink;
    record[16] = (u8)text_rows;
    record[17] = (u8)logical_height;
    record[18] = (u8)scan_lines;
    record[19] = (u8)(scan_lines >> 8);
    for (i = 0; i < sizeof(screen); ++i) {
      record[20 + i] = ((u8*)&screen)[i];
    }
    record[48] = (u8)text_bank;
    record[49] = (u8)(text_bank >> 8);
    record[50] = hardware_mode;
    record[51] = translate_text;
    record[52] = native_mode;
    record[54] = (u8)pan_limit;
    record[55] = (u8)(pan_limit >> 8);
    record[53] = 1; /* Text-policy extension; older records leave this zero. */
    if (was_cursor) {
      ShowCursor();
    }
  } else if (flags & 9) {
    if (record[0] == 'H' && record[1] == 'H' && record[2] == 'V' &&
        record[3] == 1 && record[13] == (u8)flags && record[4] <= 1 &&
        record[7] < 8) {
      active = record[4];
      logical_mode = record[5];
      direct = record[6];
      translate_text = record[53] == 1 ? record[51] != 0 : 1;
      native_mode = record[53] == 1 ? record[52] : 0xff;
      active_page = record[7];
      policy = record[8];
      hanzi = record[9];
      cursor_shape = record[10] | ((u16)record[11] << 8);
      cursor_on = record[12];
      traditional = record[14];
      blink = record[15];
      if (record[16]) {
        if (record[16] > row_limit ||
            (record[17] != 8 && record[17] != 14 && record[17] != 16)) {
          active = 0;
          request.ax = 0x014f;
          UpdateKeyboardState();
          return;
        }
        for (i = 0; i < sizeof(saved); ++i) {
          ((u8*)&saved)[i] = record[20 + i];
        }
        if (!IsSavedSurfaceValid(&saved, record[16]) ||
            record[7] >= (record[16] > 25 ? 4 : 8)) {
          active = 0;
          request.ax = 0x014f;
          UpdateKeyboardState();
          return;
        }
        UseSurface(&saved);
        SetTextGeometry(record[16], record[17]);
        text_bank = record[48] | ((u16)record[49] << 8);
        pan_limit = record[54] | ((u16)record[55] << 8);
        scan_lines = record[18] | ((u16)record[19] << 8);
        hardware_mode = record[50];
      }
      cursor_visible = 0;
      ForgetPan();
      if (active) {
        if (record[16] && !RestoreSurface()) {
          active = 0;
          request.ax = 0x014f;
          UpdateKeyboardState();
          return;
        }
        if (!aperture()) {
          active = 0;
          request.ax = 0x014f;
        } else {
          if (linear_color) {
            linear_prepare();
          }
          WriteBdaByte(0x49, logical_mode);
          WriteBdaByte(0x84, last_row);
          WriteBdaWord(0x85, logical_height);
          WriteBdaWord(0x4c, page_bytes);
          WriteBdaByte(0x62, (u8)active_page);
          WriteBdaWord(0x4e, active_page * page_bytes);
          invalidate();
          prompt_dirty = 1;
        }
      }
    }
    UpdateKeyboardState();
    if (active) {
      mouse_resume();
    }
  }
}
