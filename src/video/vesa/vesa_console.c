/* The logical text console: BDA mirror, cursor, deferred painting, scrolling,
 * and the switch between text geometries and physical surfaces. */
#include "vesa_console.h"

struct BiosRegisters CALL request;
struct VbeSurface CALL screen;
u16 CALL resident_segment;
u16 CALL keyboard_segment;
u16 CALL font_segment;
u16 CALL font_offset;
u16 CALL framebuffer = 0xa000;
u16 CALL display_pitch = 100;
u16 CALL active_page;
u16 CALL resident_bytes;
u16 CALL display_start;
u16 CALL split_line;
u16 CALL text_bank;
u16 CALL requested_mode = 0x102;
u16 CALL requested_rows = 25;
u16 CALL row_limit = MAX_TEXT_ROWS; /* 25 with /25 */
/* Zero once a planar install has dropped the direct-color code. */
u8 CALL direct_resident = 1;
u16 CALL viewport_x;
u16 CALL viewport_y;
u16 CALL pixel_scale = 1;
u16 CALL bank_step = 1;
u16 CALL raster_height = CELL_HEIGHT;
u16 CALL text_rows = 25;
u16 CALL text_cells = 2000;
u16 CALL page_bytes = 4096;
u16 CALL page_count = 8;
u16 CALL logical_height = 16;
u8 CALL last_row = 24;
u8 CALL hardware_mode;
u16 scan_lines = 400;
u16 vbe_version;
struct VbeSurface preferred;
u32 CALL plane_bytes = 60000UL;
u8 CALL linear_color;
u8 CALL mode_selected;
u8 CALL banked_text_allowed;
u8 CALL active;
u8 CALL busy;
u8 CALL traditional = 1;
u8 CALL direct = 1;
u8 vbe_mode;
u8 logical_mode = 3;
u8 translate_text = 1;
u8 native_mode = 0xff;
static u8 counter;
u8 period = 2;
u8 cursor_on = 1;
u8 cursor_visible;
u8 blink = 1;
static u16 cursor_position;
static u8 cursor_tick; /* low byte of 0040:006C when MoveCursor last drew */
u16 cursor_shape = 0x0d0e;
/* BIOS text output stores to B800 and paints at most once per timer tick, as
 * a text adapter would show it. The first call after a quiet tick paints at
 * once, so typed characters are not delayed. */
u8 paint_pending;
static u8 paint_tick;  /* low byte of 0040:006C when the last paint ended */
static u8 paint_ticks; /* ticks that paint took */
/* Full-width scrolls not yet applied to the pixels and their shadow. */
static u8 scroll_first;
static u8 scroll_last;
static u8 scroll_rows;
static u8 scroll_down;

void ClearBytes(void* buffer, u16 byte_count) {
  u8* bytes = buffer;
  while (byte_count--) {
    *bytes++ = 0;
  }
}

void CallVideoBios(u16 ax, u16 bx, u16 cx, u16 dx) {
  struct BiosRegisters bios_registers;
  ClearBytes(&bios_registers, sizeof(bios_registers));
  bios_registers.ax = ax;
  bios_registers.bx = bx;
  bios_registers.cx = cx;
  bios_registers.dx = dx;
  bios(&bios_registers);
}

u8 ReadBdaByte(u16 offset) {
  return *PTR(u8, 0x40, offset);
}

u16 ReadBdaWord(u16 offset) {
  return *PTR(u16, 0x40, offset);
}

void WriteBdaByte(u16 offset, u8 value) {
  *PTR(u8, 0x40, offset) = value;
}

void WriteBdaWord(u16 offset, u16 value) {
  *PTR(u16, 0x40, offset) = value;
}

u16 FAR* TextPage(u16 page_number) {
  return PTR(u16, 0xb800, page_number * page_bytes);
}

u16 CursorPosition(u16 page_number) {
  return ReadBdaWord(0x50 + (page_number & 7) * 2);
}

void SetCursorPosition(u16 page_number, u16 text_position) {
  WriteBdaWord(0x50 + (page_number & 7) * 2, text_position);
}

u16 TextCellIndex(u16 text_position) {
  return (text_position >> 8) * TEXT_COLS + (text_position & 255);
}

int IsTextPosition(u16 text_position) {
  return (text_position >> 8) < text_rows && (text_position & 255) < TEXT_COLS;
}

void UpdateKeyboardState(void) {
  if (keyboard_segment) {
    *PTR(u8, keyboard_segment, 0x100) = 0x12;
    *PTR(u8, keyboard_segment, 0x101) = active ? 0x12 : native_mode;
    *PTR(u8, keyboard_segment, 0x102) = direct;
  }
}

void HideCursor(void) {
  if (active && cursor_visible) {
    u16 lines = (cursor_shape & 31) - (cursor_shape >> 8 & 31) + 1;
    lines = (lines * 16 + logical_height - 1) / logical_height;
    raster_cursor(cursor_position, lines);
  }
  cursor_visible = 0;
}

void ShowCursor(void) {
  if (cursor_visible) {
    return;
  }
  cursor_position = CursorPosition(active_page);
  if (active && cursor_on && !(cursor_shape & 0x2000) &&
      IsTextPosition(cursor_position) && !mouse_covers(cursor_position)) {
    u16 lines = (cursor_shape & 31) - (cursor_shape >> 8 & 31) + 1;
    lines = (lines * 16 + logical_height - 1) / logical_height;
    raster_cursor(cursor_position, lines);
    cursor_visible = active;
  }
}

void MoveCursor(u16 page, u16 position) {
  SetCursorPosition(page, position);
  /* The pending paint places the cursor. */
  if (paint_pending || page != active_page ||
      (cursor_visible && cursor_position == position)) {
    return;
  }
  if (!cursor_visible &&
      (!cursor_on || (cursor_shape & 0x2000) || !IsTextPosition(position) ||
       mouse_covers(position))) {
    return;
  }
  /* Draw the caret at most once per tick. The timer places the last one. */
  if (ReadBdaByte(0x6c) == cursor_tick) {
    paint_pending = 1;
    return;
  }
  cursor_tick = ReadBdaByte(0x6c);
  /* Erase and draw under one graphics mapping. The BDA update must survive
   * even when the adapter rejects that mapping and disables rendering. */
  if (begin_draw()) {
    HideCursor();
    ShowCursor();
    end_draw();
  }
}

/* The classifier skips a row while it and its neighbors equal the shadow. That
 * stays true inside a scrolled block, but not at its edges. */
static void MarkScroll(u16 count) {
  u16 row;
  for (row = 0; row < sizeof(row_marks); ++row) {
    /* A row due for the next refresh has moved. */
    all_marked |= row_marks[row];
  }
  row_marks[scroll_first + 1] = row_marks[scroll_last + 1] = 2;
  row_marks[scroll_down ? scroll_first + count : scroll_last + 2 - count] = 2;
}

/* Move pixels and shadow together. Every shadow cell still describes the
 * pixels at its position, so vacated rows need no special mark: the ordinary
 * comparison with B800 repaints them. */
static void ApplyScroll(void) {
  u16 count = scroll_rows;
  u16 height = scroll_last - scroll_first + 1;
  u16 mouse = mouse_drawn;
  if (!count) {
    return;
  }
  scroll_rows = 0;
  if (count >= height) {
    return;
  }
  HideCursor();
  if ((scroll_down || height != text_rows || !PanRows(count)) &&
      !raster_scroll(scroll_first, scroll_last, count, scroll_down)) {
    return;
  }
  MarkScroll(count);
  if (mouse == 0xffff) {
    return;
  }
  /* The pointer image moved with its row. */
  height = mouse >> 8;
  if (scroll_down ? height >= scroll_first && height + count <= scroll_last
                  : height >= scroll_first + count && height <= scroll_last) {
    mouse = TextCellIndex(mouse);
    mouse = scroll_down ? mouse + count * TEXT_COLS : mouse - count * TEXT_COLS;
    shadow[mouse] = ~TextPage(active_page)[mouse];
  }
}

static void RefreshConsole(u16 show_cursor) {
  u16 changed;
  u8 started;
  if (!active || !text_ready()) {
    return;
  }
  /* A glyph fetch must not reenter the XMS driver. The next tick retries. */
  if (xms_depth) {
    paint_pending = 1;
    return;
  }
  started = ReadBdaByte(0x6c);
  paint_pending = 0;
  ApplyScroll();
  mouse_poll();
  changed = text_changed();
  /* Mouse erasure reads the text aperture. Finish those reads before a
   * changed frame keeps the graphics window mapped for cursor and text. */
  if (mouse_prepare(changed)) {
    changed = 1;
  }
  if (changed && !begin_draw()) {
    return;
  }
  if (cursor_visible &&
      (changed || !show_cursor || !cursor_on || (cursor_shape & 0x2000) ||
       cursor_position != CursorPosition(active_page) ||
       mouse_covers(cursor_position))) {
    HideCursor();
  }
  if (changed) {
    /* Mouse erasure can dirty the text row beneath a retained caret. */
    HideCursor();
    refresh_dirty();
  }
  if (prompt_dirty) {
    DrawStatusBar();
  }
  if (show_cursor) {
    ShowCursor();
  }
  if (changed) {
    end_draw();
  }
  ShowPan();
  mouse_paint();
  paint_tick = ReadBdaByte(0x6c);
  paint_ticks = paint_tick - started;
}

void RepaintConsole(void) {
  RefreshConsole(1);
}

/* After a paint, leave the foreground at least as many ticks as it used. */
static u8 PaintHeld(void) {
  return (u8)(ReadBdaByte(0x6c) - paint_tick) <= paint_ticks;
}

void RequestRepaint(void) {
  if (PaintHeld()) {
    paint_pending = 1;
  } else {
    RepaintConsole();
  }
}

u8 SuspendConsole(void) {
  u8 previous;
  /* Called before a BIOS mode set, when the old aperture is still valid. */
  HideCursor();
  if (mouse_erase() && active) {
    refresh();
  }
  mouse_suspend();
  previous = active;
  active = 0;
  UpdateKeyboardState();
  /* A failed cursor bank access must remain disabled on BIOS failure. */
  return previous;
}

/* The BIOS refused the call that suspended us, so the display is unchanged. */
void ResumeConsole(u8 previous, u8 previous_cursor) {
  active = previous;
  UpdateKeyboardState();
  if (active) {
    mouse_resume();
  }
  if (previous_cursor) {
    ShowCursor();
  }
}

int ActivateConsole(u16 preserve) {
  struct BiosRegisters bios_registers;
  u16 i;
  ClearBytes(&bios_registers, sizeof(bios_registers));
  if (vbe_mode) {
    bios_registers.ax = 0x4f02;
    bios_registers.bx = screen.mode | (preserve ? 0x8000 : 0);
    /* Bit 14 selects the linear map. A bank-only direct mode has no
     * PhysBasePtr, and in V86 mode the map is out of reach: both use the
     * window, which a mode set with bit 14 need not provide. */
    if (linear_color && screen.physical && direct_lfb_ok()) {
      bios_registers.bx |= 0x4000;
    }
  } else {
    bios_registers.ax = preserve ? 0x92 : 0x12;
  }
  bios(&bios_registers);
  if (vbe_mode && bios_registers.ax != 0x004f) {
    return 0;
  }
  native_mode = 0xff;
  ForgetPan();
  hardware_mode = ReadBdaByte(0x49);
  /* Start at graphics bank zero. The aperture probe isolates B800 text
   * from every bank occupied by the visible plane. An LFB-only mode has
   * no window; its text probe uses B800 directly. */
  if (screen.window < 2) {
    ClearBytes(&bios_registers, sizeof(bios_registers));
    bios_registers.ax = 0x4f05;
    bios_registers.bx = screen.window;
    bios(&bios_registers);
    if (bios_registers.ax != 0x004f && !linear_color) {
      return 0;
    }
  }
  display_pitch = screen.pitch;
  /* Enable A20 before the alias scan reads the linear map. */
  if (linear_color) {
    linear_prepare();
  }
  if (!PrepareAperture()) {
    return 0;
  }
  font_seed();
  active_page = 0;
  if (!preserve) {
    for (i = 0; i < text_cells; ++i) {
      TextPage(0)[i] = 0x0720;
    }
    for (i = 0; i < 8; ++i) {
      SetCursorPosition(i, 0);
    }
  }
  WriteBdaByte(0x49, logical_mode);
  WriteBdaWord(0x4a, TEXT_COLS);
  WriteBdaWord(0x4c, page_bytes);
  WriteBdaWord(0x4e, 0);
  WriteBdaByte(0x62, 0);
  WriteBdaByte(0x84, last_row);
  WriteBdaWord(0x85, logical_height);
  WriteBdaByte(0x89, (ReadBdaByte(0x89) & 0x6f) | (scan_lines == 200   ? 0x80
                                                   : scan_lines == 400 ? 0x10
                                                                       : 0));
  WriteBdaByte(0x88, (ReadBdaByte(0x88) & 0xf0) | (scan_lines == 200 ? 8 : 9));
  WriteBdaWord(0x60, cursor_shape);
  active = 1;
  cursor_visible = 0;
  paint_pending = scroll_rows = 0;
  prompt_dirty = 1;
  /* CKBD must enter through INT 10h after we release the resident stack. */
  if (!prompt_open && keyboard_segment &&
      (*PTR(u8, keyboard_segment, 0xf4) & 2)) {
    prompt_notify = 1;
  }
  if (resident_bytes) {
    mouse_resume();
  }
  UpdateKeyboardState();
  invalidate();
  if (preserve && pan_limit) {
    /* Panned rows can remain where the margins are now. */
    invalidate_prompt();
    raster_clear(0, viewport_y);
    raster_clear(viewport_y + text_rows * raster_height * pixel_scale,
                 screen.height);
  }
  /* The first install still has resident_bytes == 0 and is using the text
   * shadow as its stack. Paint only after that handoff. */
  if (resident_bytes) {
    RepaintConsole();
  }
  return 1;
}

void CALL install_paint(void) {
  if (active) {
    RepaintConsole();
  }
}

/* The original 800x600 layout starts at scanline zero; others are centered. */
int IsClassicSurface(u16 rows) {
  return !font_extended && rows == 25 && screen.width == 800 &&
         screen.height == 600 && screen.pitch == 100;
}

void SetTextGeometry(u16 rows, u16 height) {
  font_choose(screen.width, screen.height, rows, 1);
  text_rows = rows;
  last_row = (u8)(rows - 1);
  text_cells = 80 * rows;
  logical_height = height;
  page_bytes = rows > 25 ? 8192 : 4096;
  page_count = banked_text ? 32768U / page_bytes : 1;
  plane_bytes = MultiplyWide(screen.pitch, screen.height);
  viewport_x = (screen.width - TEXT_COLS * font_width * pixel_scale) / 2;
  viewport_y =
      IsClassicSurface(rows)
          ? 0
          : (screen.height - raster_height * (rows + 1) * pixel_scale) / 2;
  bank_step = screen.granularity_kb && !(64 % screen.granularity_kb)
                  ? (u16)(64 / screen.granularity_kb)
                  : 1;
  text_bank = (u16)((plane_bytes + 65535UL) >> 16) * bank_step;
  pan_limit = 0;
}

void UseSurface(const struct VbeSurface* saved) {
  screen = *saved;
  linear_color = (u8)(direct_resident && DirectConsole(saved));
}

u8 WindowCanBank(const struct VbeSurface* saved) {
  return saved->window < 2 && saved->segment == 0xa000 &&
         saved->window_kb == 64 && saved->granularity_kb &&
         saved->granularity_kb <= 64 && !(64 % saved->granularity_kb);
}

/* A ROM-font change is a logical text operation. Keep text bytes intact even
 * when the physical surface must grow to retain complete native glyphs. */
int SetTextRows(u16 rows, u16 height, u16 preserve) {
  struct VbeSurface candidate = preferred, previous = screen;
  struct BiosRegisters bios_registers;
  u8 info[256];
  u8 was_active = active;
  u16 old_rows = text_rows;
  u16 old_height = logical_height;
  u16 old_page = active_page;
  u16 i;
  u16 cursors[8];
  if (!rows || rows > row_limit || (!banked_text && rows != 25)) {
    return 0;
  }
  if (!font_choose(candidate.width, candidate.height, rows, 0)) {
    for (i = 0; i < 2; ++i) {
      ClearBytes(&bios_registers, sizeof(bios_registers));
      ClearBytes(info, sizeof(info));
      bios_registers.ax = 0x4f01;
      bios_registers.cx = i ? 0x106 : 0x104;
      bios_registers.es = resident_segment;
      bios_registers.di = (u16)info;
      bios(&bios_registers);
      if (bios_registers.ax == 0x004f && info[29] &&
          DecodeConsoleModeInfo(&candidate, info, vbe_version,
                                bios_registers.cx) &&
          (direct_resident || candidate.format == FORMAT_PLANAR4) &&
          (info[2 + candidate.window] & 1) &&
          font_choose(candidate.width, candidate.height, rows, 0)) {
        break;
      }
    }
    if (i == 2) {
      return 0;
    }
  }
  SuspendConsole();
  for (i = 0; i < 8; ++i) {
    cursors[i] = CursorPosition(i);
  }
  if (preserve && !font_text(1)) {
    active = was_active;
    UpdateKeyboardState();
    if (active) {
      mouse_resume();
      RepaintConsole();
    }
    return 0;
  }
  UseSurface(&candidate);
  SetTextGeometry(rows, height);
  reprobe();
  if (!ActivateConsole(1)) {
    UseSurface(&previous);
    SetTextGeometry(old_rows, old_height);
    reprobe();
    if (!ActivateConsole(1)) {
      active = 0;
      UpdateKeyboardState();
      return 0;
    }
  }
  active = 0;
  if (preserve) {
    if (!font_text(0)) {
      UpdateKeyboardState();
      return 0;
    }
  } else {
    for (i = 0; i < text_cells; ++i) {
      TextPage(0)[i] = 0x0720;
    }
  }
  for (i = 0; i < 8; ++i) {
    SetCursorPosition(i,
                      preserve && IsTextPosition(cursors[i]) ? cursors[i] : 0);
  }
  active_page = preserve && old_page < page_count ? old_page : 0;
  cursor_shape = ((logical_height - 2) << 8) | (logical_height - 1);
  WriteBdaWord(0x60, cursor_shape);
  WriteBdaByte(0x62, (u8)active_page);
  WriteBdaWord(0x4e, active_page * page_bytes);
  active = 1;
  UpdateKeyboardState();
  invalidate();
  RepaintConsole();
  return text_rows == rows;
}

void ScrollText(u16 page_number, u8 down, u16 count, u16 attribute, u16 top,
                u16 bottom) {
  u16 x;
  u16 y;
  u16 left = top & 255;
  u16 right = bottom & 255;
  u16 first = top >> 8;
  u16 last = bottom >> 8;
  u16 FAR* text = TextPage(page_number);
  if (left >= 80 || first >= text_rows || left > right || first > last) {
    return;
  }
  if (right > 79) {
    right = 79;
  }
  if (last >= text_rows) {
    last = text_rows - 1;
  }
  if (!count || count > last - first + 1) {
    count = last - first + 1;
  }
  /* Full-width scrolls move pixels when they are next painted. A different
   * region or direction first settles the one already recorded. */
  if (active && page_number == active_page && !left && right == TEXT_COLS - 1) {
    if (scroll_rows &&
        (scroll_first != first || scroll_last != last || scroll_down != down)) {
      ApplyScroll();
    }
    scroll_down = down;
    scroll_first = (u8)first;
    scroll_last = (u8)last;
    scroll_rows = scroll_rows + count > last - first
                      ? (u8)(last - first + 1)
                      : (u8)(scroll_rows + count);
  }
  if (!left && right == TEXT_COLS - 1) {
    u16 source = (first + (down ? 0 : count)) * TEXT_COLS;
    u16 destination = (first + (down ? count : 0)) * TEXT_COLS;
    u16 cleared = (down ? first : last + 1 - count) * TEXT_COLS;
    u16 value = (attribute << 8) | 32;
    move_cells(text, destination, source,
               (last - first + 1 - count) * TEXT_COLS);
    fill_cells(text + cleared, value, count * TEXT_COLS);
    return;
  }
  for (y = 0; y <= last - first; ++y) {
    u16 row = down ? last - y : first + y;
    for (x = left; x <= right; ++x) {
      u16 value = (attribute << 8) | 32;
      if (down ? row >= first + count : row + count <= last) {
        value = text[(down ? row - count : row + count) * 80 + x];
      }
      text[row * 80 + x] = value;
    }
  }
}

void WriteTeletype(u8 character, u16 page_number) {
  u16 pos = CursorPosition(page_number), col = pos & 255, row = pos >> 8;
  u16 FAR* text = TextPage(page_number);
  if (row >= text_rows || col >= 80) {
    return;
  }
  if (character == 7) {
    CallVideoBios(0x0e07, 0, 0, 0);
    return;
  }
  if (character == 8) {
    if (col) {
      --col;
    }
  } else if (character == 13) {
    col = 0;
  } else if (character == 10) {
    ++row;
  } else {
    text[row * 80 + col] = (text[row * 80 + col] & 0xff00) | character;
    if (++col == 80) {
      col = 0;
      ++row;
    }
  }
  if (row == text_rows) {
    ScrollText(page_number, 0, 1, text[(text_rows - 1) * 80] >> 8, 0,
               (last_row << 8) | 79);
    --row;
  }
  SetCursorPosition(page_number, (row << 8) | col);
}

void CALL tick(void) {
  if (!active || (++counter < period && !paint_pending) || PaintHeld() ||
      !text_ready()) {
    return;
  }
  counter = 0;
  RefreshConsole(!blink || (ReadBdaByte(0x6c) & 8));
  if (!active) {
    UpdateKeyboardState();
  }
}
