/* The Chinese status row below the text page (INT 10h AH=14h). */
#include "vesa_console.h"

static u16 prompt[80];
enum StatusCellKind {
  kStatusInvalid,
  kStatusCharacter,
  kStatusLead,
  kStatusTrail,
  kStatusBitmap
};
/* Retain what is on screen, including Hanzi pairing. Replacing one byte can
 * change the interpretation of its neighbours without changing their bytes. */
static u16 prompt_shown[80];
static u8 prompt_kind[80];
/* AH=14h bitmaps are caller-owned: retain their pixels, never their pointer. */
static u8 prompt_bits[80][16];
static u8 prompt_bitmap[10];
u8 prompt_open;
static u8 prompt_frame_open = 0xff;
static u8 prompt_col;
u8 prompt_dirty;
u8 prompt_attr = 0x70;
/* Eight ten-column controls. A zero width means ordinary status text. */
static u8 prompt_panel_width[8];
static u8 prompt_panel_style[8];
static u8 prompt_panel_dirty;
u8 CALL prompt_notify;

void CALL invalidate_prompt(void) {
  /* Redraw on the next status request; do not erase an application's direct
   * graphics or wide string merely because a timer interrupt occurred. */
  ClearBytes(prompt_kind, sizeof(prompt_kind));
  prompt_frame_open = 0xff;
}

static u16 StatusInset(void) {
  return banked_text &&
         viewport_y + (text_rows + 1) * raster_height * pixel_scale + 2 <=
             screen.height;
}

void DrawStatusBar(void) {
  u16 i;
  u16 drawing = 0;
  u16 origin = viewport_y;
  u16 bottom = origin + (text_rows + 1) * raster_height * pixel_scale;
  /* Use spare scanlines, never crop a glyph or steal an application row. */
  u16 inset = StatusInset();
  u16 panels = prompt_panel_dirty;
  for (i = 0; i < 80; ++i) {
    u16 cell = prompt_open ? prompt[i] : 32;
    u16 character = cell & 255;
    u16 attribute = cell >> 8;
    u16 kind = kStatusCharacter;
    u16 changed;
    if (prompt_open) {
      if (prompt_bitmap[i / 8] & (1 << (i & 7))) {
        kind = kStatusBitmap;
      } else if (character >= 0xa1 && character <= 0xf7 && i < 79 &&
                 !(prompt_bitmap[(i + 1) / 8] & (1 << ((i + 1) & 7))) &&
                 (prompt[i + 1] & 255) >= 0xa1 &&
                 (prompt[i + 1] & 255) <= 0xfe) {
        kind = kStatusLead;
        character = (character << 8) | (prompt[i + 1] & 255);
        attribute = (attribute << 8) | (prompt[i + 1] >> 8);
      }
    }
    changed = prompt_dirty || prompt_shown[i] != cell || prompt_kind[i] != kind;
    if (kind == kStatusLead && (prompt_shown[i + 1] != prompt[i + 1] ||
                                prompt_kind[i + 1] != kStatusTrail)) {
      changed = 1;
    }
    if (changed) {
      panels |= 1 << (i / 10);
      if (kind == kStatusLead) {
        panels |= 1 << ((i + 1) / 10);
      }
      if (!drawing) {
        if (!begin_draw()) {
          prompt_dirty = 1;
          return;
        }
        drawing = 1;
        viewport_y += inset;
      }
      if (kind == kStatusBitmap) {
        font_bitmap_draw(prompt_bits[i], attribute, (text_rows << 8) + i);
      } else {
        font_draw(character, attribute, (text_rows << 8) + i, 1);
      }
      prompt_shown[i] = cell;
      prompt_kind[i] = (u8)kind;
    }
    if (kind == kStatusLead) {
      ++i;
      prompt_shown[i] = prompt[i];
      prompt_kind[i] = kStatusTrail;
    }
  }
  if (!drawing && panels) {
    if (!begin_draw()) {
      return;
    }
    drawing = 1;
  }
  if (drawing) {
    viewport_y = origin;
    if (inset && (prompt_dirty || prompt_frame_open != prompt_open)) {
      raster_status_edge(origin + text_rows * raster_height * pixel_scale,
                         prompt_open ? 15 : 0);
      raster_status_edge(bottom + 1, prompt_open ? 8 : 0);
    }
    if (prompt_open) {
      for (i = 0; i < 8; ++i) {
        if ((panels & (1 << i)) && prompt_panel_width[i]) {
          raster_status_panel(i * 10, prompt_panel_width[i],
                              prompt_panel_style[i], inset);
        }
      }
    }
    end_draw();
    prompt_frame_open = prompt_open;
  }
  prompt_dirty = 0;
  prompt_panel_dirty = 0;
}

static void ClearStatusBar(void) {
  u16 i;
  for (i = 0; i < 80; ++i) {
    prompt[i] = ((u16)prompt_attr << 8) | 32;
  }
  for (i = 0; i < 8; ++i) {
    if (prompt_panel_width[i]) {
      prompt_dirty = 1;
      prompt_panel_width[i] = 0;
    }
  }
  ClearBytes(prompt_bitmap, sizeof(prompt_bitmap));
  prompt_col = 0;
  prompt_open = 1;
}

/* AL=01h and AL=03h: CX copies at the status cursor, or one teletype byte. */
static void WriteStatusText(u16 character, u16 count, int advance) {
  u16 i;
  if (!prompt_open) {
    ClearStatusBar();
  }
  if (advance && character == 8) {
    if (prompt_col) {
      --prompt_col;
    }
    prompt[prompt_col] = ((u16)prompt_attr << 8) | 32;
    prompt_bitmap[prompt_col / 8] &= ~(1 << (prompt_col & 7));
  } else {
    for (i = prompt_col; count && i < 80; ++i, --count) {
      prompt[i] = (request.bx & 255) * 256 + character;
      prompt_bitmap[i / 8] &= ~(1 << (i & 7));
    }
    if (advance && prompt_col < 79) {
      ++prompt_col;
    }
  }
  DrawStatusBar();
}

/* AL=0Ah: four 8x16 bitmaps at BP:SI from column DL. */
static void WriteStatusBitmaps(u16 column) {
  u16 i;
  u16 j;
  if (request.si > 0xffc0 || column >= 80) {
    return;
  }
  if (!prompt_open) {
    ClearStatusBar();
  }
  for (i = 0; i < 4 && column < 80; ++i, ++column) {
    for (j = 0; j < 16; ++j) {
      u8 bits = *PTR(u8, request.bp, request.si + i * 16 + j);
      if (prompt_bits[column][j] != bits) {
        prompt_bits[column][j] = bits;
        prompt_kind[column] = kStatusInvalid;
      }
    }
    prompt[column] = request.bx << 8;
    prompt_bitmap[column / 8] |= 1 << (column & 7);
  }
  DrawStatusBar();
}

/* AL=0Fh: the double-width string ES:SI at DX, on any row. */
static void WriteWideString(u16 text_position) {
  u16 text_offset = request.si;
  u16 origin = viewport_y;
  if (!begin_draw()) {
    return;
  }
  if ((text_position >> 8) == text_rows) {
    /* Wide strings bypass the retained row. Keep them visible until the
     * next status request, which must restore any overwritten cells. */
    invalidate_prompt();
    if (StatusInset()) {
      ++viewport_y;
    }
  }
  while (text_offset < 0xfffe && (text_position & 255) < 80) {
    u16 character = *PTR(u8, request.es, text_offset++);
    if (!character) {
      break;
    }
    if (character >= 0xa1 && character <= 0xf7 &&
        *PTR(u8, request.es, text_offset) >= 0xa1 &&
        *PTR(u8, request.es, text_offset) <= 0xfe) {
      character = (character << 8) | *PTR(u8, request.es, text_offset++);
      font_draw(character, (request.bx & 255) * 257, text_position, 2);
      text_position += 4;
    } else {
      font_draw(character, request.bx & 255, text_position, 2);
      text_position += 2;
    }
  }
  viewport_y = origin;
  end_draw();
}

/* AL=17h: DL=slot, DH=width, BL=1 raised / 2 pressed.
 * The caller leaves the first and last character cells blank. */
static void SetStatusPanel(u16 slot, u16 width, u16 style) {
  if (!prompt_open || slot >= 8 || width < 3 || width > 10 || style < 1 ||
      style > 2) {
    return;
  }
  if (prompt_panel_width[slot] != width || prompt_panel_style[slot] != style) {
    if (prompt_panel_width[slot] && prompt_panel_width[slot] != width) {
      prompt_dirty = 1;
    }
    prompt_panel_width[slot] = (u8)width;
    prompt_panel_style[slot] = (u8)style;
    prompt_panel_dirty |= 1 << slot;
  }
  DrawStatusBar();
}

void DispatchStatusRequest(void) {
  u16 low = request.dx & 255;
  switch (request.ax & 255) {
    case 0:
      ClearStatusBar();
      DrawStatusBar();
      break;
    case 1:
      WriteStatusText(low, request.cx, 0);
      break;
    case 2:
      if (low < 80) {
        prompt_col = (u8)low;
      }
      break;
    case 3:
      WriteStatusText(low, 1, 1);
      break;
    case 4:
      prompt_open = 0;
      DrawStatusBar();
      break;
    case 5:
      prompt_attr = (u8)request.bx;
      break;
    case 10:
      WriteStatusBitmaps(low);
      break;
    case 15:
      WriteWideString(request.dx);
      break;
    case 23:
      SetStatusPanel(low, request.dx >> 8, request.bx & 255);
      break;
  }
}
