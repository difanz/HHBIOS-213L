/* Bank-spanning planar stores. Logical B800 cells remain independent of the
 * physical surface, viewport and integer pixel enlargement. No heap or CRT. */
#include "vesa.h"

static void WritePortWord(u16 port_address, u16 value);
#pragma aux WritePortWord = "out dx,ax" parm[dx][ax];
/* Drawing and scrolling run serially under the resident renderer lock. */
#define STRIP_BYTES 1296
static union {
  u8 strip[STRIP_BYTES];
  /* A wider planar row repaints on the next refresh. */
  u8 scroll_row[4][STRIP_BYTES / 4];
} scratch;
/* One expanded direct-color scanline, plus the unused end of its last byte. */
#define LINE_BYTES 1280
/* The windowed copy of vesa_lfb.asm borrows it between lines. */
u8 CALL line_pixels[LINE_BYTES + 28];
u8 CALL raster_lut[128];
u16 CALL raster_lut_key = 0xffff;
/* Adjacent cells of one color. The start cell and its pixel origin are fixed
 * when the strip opens, so a later viewport change cannot move it. */
static u16 strip_cells;
static u16 strip_limit;
static u16 strip_position;
static u16 strip_attribute;
static u16 strip_stride;
static u16 strip_x;
static u16 strip_y;
static u8 strip_ink;
void CALL raster_copy(void FAR* destination, const void FAR* source, u16 count);
void CALL raster_latches(u16 destination, u16 source, u16 count);
void CALL raster_compose(const u8* source, u16 pitch, u16 source_bit,
                         u8* destination, u16 stride, u16 destination_bit,
                         u16 width, u16 rows);
void CALL raster_store(const u8* source, u16 offset, u16 rows, u16 bytes,
                       u16 edges, u16 attribute, u16 stride);
void CALL raster_expand(const u8* source, u8* destination, u16 bytes);
void CALL raster_expand16(const u8* source, u8 FAR* destination, u16 width,
                          u16 rows, u16 stride, u16 pitch);

static u8 FAR* MapFramebufferByte(u32 offset) {
  u16 block = (u16)(offset >> 16);
  if (!active || (block != mapped_block && !graphics_bank(block))) {
    return 0;
  }
  return PTR(u8, framebuffer, (u16)offset);
}

static void SelectPlane(u16 plane_index) {
  WritePortWord(0x3ce, 4 | (plane_index << 8));
  WritePortWord(0x3c4, 2 | (0x100 << plane_index));
}

/* One scanline of an already selected solid color. Partial edge bytes
 * latch-read; whole bytes broadcast. */
static void StatusSpan(u16 x, u16 y, u16 remaining) {
  u32 offset = MultiplyWide(y + pan_line, display_pitch) + x / 8;
  while (remaining) {
    volatile u8 FAR* destination = MapFramebufferByte(offset);
    u16 count;
    if (!destination) {
      break;
    }
    if ((x & 7) || remaining < 8) {
      u8 mask = 255 >> (x & 7);
      u8 latch;
      count = 8 - (x & 7);
      if (count > remaining) {
        count = remaining;
        mask &= 255 << (8 - (x & 7) - count);
      }
      WritePortWord(0x3ce, 8 | ((u16)mask << 8));
      latch = *destination;
      *destination = latch;
      ++offset;
    } else {
      u16 bytes = remaining / 8;
      if ((u16)offset && bytes > 0U - (u16)offset) {
        bytes = 0U - (u16)offset;
      }
      WritePortWord(0x3ce, 0xff08);
      fill_cells((u16 FAR*)destination, 0xffff, bytes / 2);
      if (bytes & 1) {
        destination[bytes - 1] = 255;
      }
      count = bytes * 8;
      offset += bytes;
    }
    x += count;
    remaining -= count;
  }
}

/* `rows` shares one set/reset program. A vertical edge is not a mode
 * program per pixel. Direct color still stores one scanline per entry. */
static void StatusLine(u16 x, u16 y, u16 width, u16 color, u16 rows) {
  u16 row;
  if (!width || !rows) {
    return;
  }
  if (linear_color) {
    for (row = 0; row < rows; ++row) {
      linear_hline(x, y + row, width, color);
    }
    return;
  }
  if (y >= screen.height) {
    return;
  }
  WritePortWord(0x3c4, 0x0f02);
  WritePortWord(0x3ce, color << 8);
  WritePortWord(0x3ce, 0x0f01);
  for (row = 0; row < rows && y < screen.height; ++row, ++y) {
    StatusSpan(x, y, width);
  }
  WritePortWord(0x3ce, 1);
  WritePortWord(0x3ce, 0xff08);
}

void CALL raster_status_edge(u16 y, u16 color) {
  raster_flush();
  StatusLine(viewport_x, y, TEXT_COLS * font_width * pixel_scale, color, 1);
}

/* Sides stay in the caller's blank end cells. Top and bottom use spare
 * scanlines, so a full-height glyph is not cropped. */
void CALL raster_status_panel(u16 column, u16 width, u16 style, u16 inset) {
  u16 cell = font_width * pixel_scale;
  u16 left = viewport_x + column * cell + 1;
  u16 span = width * cell - 2;
  u16 top = viewport_y + text_rows * raster_height * pixel_scale;
  u16 rows = raster_height * pixel_scale;
  u16 light = style == 2 ? 8 : 15;
  u16 dark = style == 2 ? 15 : 0;
  if (span < 4 || !rows) {
    return;
  }
  raster_flush();
  if (inset) {
    StatusLine(left, top, span, light, 1);
    StatusLine(left, top + rows + 2 * inset - 1, span, dark, 1);
  }
  StatusLine(left, top + inset, 2, light, rows);
  StatusLine(left + span - 2, top + inset, 2, dark, rows);
}

/* Lines over part of one cell, for the text mouse pointer. */
void CALL raster_band(u16 position, u16 first, u16 rows, u16 color) {
  u16 cell = font_width * pixel_scale;
  raster_flush();
  StatusLine(
      viewport_x + (position & 255) * cell,
      viewport_y + ((position >> 8) * raster_height + first) * pixel_scale,
      cell, color, rows * pixel_scale);
}

static void BuildPixelTable(void) {
  u32* pixels = (u32*)raster_lut;
  u16 FAR* words = PTR(u16, resident_segment, (u16)raster_lut);
  u32 ink = linear_palette[strip_attribute & 15];
  u32 paper = linear_palette[strip_attribute >> 4 & 15];
  u16 i;
  if (raster_lut_key == strip_attribute) {
    return;
  }
  raster_lut_key = strip_attribute;
  if (linear_bpp_bytes == 4) {
    for (i = 0; i < 4; ++i) {
      *pixels++ = i & 2 ? ink : paper;
      *pixels++ = i & 1 ? ink : paper;
    }
    return;
  }
  for (i = 0; i < 64; ++i) {
    words[i] = (u16)(i >> 2 & (8 >> (i & 3)) ? ink : paper);
  }
}

static void FlushDirect(u16 width) {
  u16 bytes = width * linear_bpp_bytes;
  const u8* source = scratch.strip;
  u8 FAR* line = PTR(u8, resident_segment, (u16)line_pixels);
  u16 row;
  u16 rows;
  u16 repeat;
  u16 y = strip_y;
  BuildPixelTable();
  for (row = 0; row < raster_height; row += rows) {
    if (linear_bpp_bytes == 2 && pixel_scale == 1) {
      u8 FAR* window = linear_window(strip_x, y, bytes, &rows);
      if (window) {
        if (rows > raster_height - row) {
          rows = raster_height - row;
        }
        raster_expand16(source, window, width, rows, strip_stride,
                        display_pitch);
        lfb_bytes += MultiplyWide(rows, bytes);
        source += rows * strip_stride;
        y += rows;
        continue;
      }
    }
    rows = 1;
    if (linear_bpp_bytes == 2) {
      raster_expand16(source, line, width, 1, 0, 0);
    } else if (strip_ink || !row) {
      raster_expand(source, line_pixels, (width + 7) / 8);
    }
    for (repeat = 0; repeat < pixel_scale; ++repeat, ++y) {
      if (!linear_row(strip_x, y, line_pixels, bytes)) {
        return;
      }
    }
    source += strip_stride;
  }
}

static void FlushPlanar(u16 width) {
  u16 end = (strip_x & 7) + width;
  u16 bytes = (end + 7) / 8;
  u16 first = 255 >> (strip_x & 7);
  u16 last = end & 7 ? (u8)(255 << (8 - (end & 7))) : 255;
  u32 offset = MultiplyWide(strip_y + pan_line, display_pitch) + strip_x / 8;
  u16 lines = raster_height * pixel_scale;
  u16 line = 0;
  const u8* source = scratch.strip;
  if (bytes == 1) {
    first &= last;
    last = 255;
  }
  while (line < lines) {
    u16 rows = 1;
    u16 room = 0U - (u16)offset; /* zero means a complete window */
    if (!MapFramebufferByte(offset)) {
      return;
    }
    if (room && room < bytes) {
      /* This scanline continues in the next bank. */
      raster_store(source, (u16)offset, 1, room, first | 0xff00,
                   strip_attribute, strip_stride);
      if (!MapFramebufferByte(offset + room)) {
        return;
      }
      if (bytes - room == 1) {
        raster_store(source + room, 0, 1, 1, last | 0xff00, strip_attribute,
                     strip_stride);
      } else {
        raster_store(source + room, 0, 1, bytes - room, 255 | last << 8,
                     strip_attribute, strip_stride);
      }
    } else {
      if (pixel_scale == 1) {
        rows = ((u16)(room - 1) - (bytes - 1)) / display_pitch + 1;
        if (rows > lines - line) {
          rows = lines - line;
        }
      }
      raster_store(source, (u16)offset, rows, bytes, first | last << 8,
                   strip_attribute, strip_stride);
    }
    offset += MultiplyWide(rows, display_pitch);
    line += rows;
    if (pixel_scale == 1 || !(line % pixel_scale)) {
      source += rows * strip_stride;
    }
  }
}

void CALL raster_flush(void) {
  u16 width = strip_cells * font_width * pixel_scale;
  strip_cells = 0;
  if (!width || !active) {
    return;
  }
  if (linear_color) {
    FlushDirect(width);
  } else {
    FlushPlanar(width);
  }
}

/* Enlarged pixels are uncommon enough to place one run at a time. */
static void ComposeScaled(const u8* source, u16 pitch, u16 source_bit,
                          u16 bit) {
  u16 run = 0xffffU << (16 - pixel_scale);
  u8* out = scratch.strip;
  u16 x;
  u16 y;
  for (y = 0; y < raster_height; ++y) {
    u16 at = bit;
    for (x = source_bit; x < source_bit + font_width; ++x) {
      if (source[x >> 3] & (128 >> (x & 7))) {
        u16 ink = run >> (at & 7);
        out[at >> 3] |= ink >> 8;
        out[(at >> 3) + 1] |= (u8)ink;
      }
      at += pixel_scale;
    }
    source += pitch;
    out += strip_stride;
  }
}

/* Append one cell. SOURCE holds raster_height packed rows whose first pixel is
 * SOURCE_BIT; a null SOURCE is a blank cell, whose ink color is irrelevant. */
void CALL raster_packed_cell(const u8* source, u16 attribute, u16 position,
                             u16 source_pitch, u16 source_bit) {
  u16 cell = font_width * pixel_scale;
  u16 bit;
  if ((position & 255) >= TEXT_COLS || (position >> 8) > text_rows) {
    return;
  }
  attribute &= 255;
  if (strip_cells) {
    u16 change = attribute ^ strip_attribute;
    if (!source) {
      change &= 0xf0;
    } else if (!strip_ink && !(change & 0xf0)) {
      strip_attribute = attribute;
      change = 0;
    }
    if (change || strip_cells == strip_limit ||
        position != strip_position + strip_cells) {
      raster_flush();
    }
  }
  if (!strip_cells) {
    strip_position = position;
    strip_attribute = attribute;
    strip_ink = 0;
    strip_x = viewport_x + (position & 255) * cell;
    strip_y = viewport_y + (position >> 8) * raster_height * pixel_scale;
    strip_stride = STRIP_BYTES / raster_height & ~3U;
    strip_limit = strip_stride * 8;
    if (linear_color) {
      bit = LINE_BYTES / linear_bpp_bytes;
      if (strip_limit > bit) {
        strip_limit = bit;
      }
    } else {
      strip_limit -= strip_x & 7;
    }
    strip_limit /= cell;
    fill_cells(PTR(u16, resident_segment, (u16)scratch.strip), 0,
               strip_stride * raster_height / 2);
  }
  if (source) {
    strip_ink = 1;
    bit = strip_cells * cell + (linear_color ? 0 : strip_x & 7);
    if (pixel_scale == 1) {
      raster_compose(source + source_bit / 8, source_pitch, source_bit & 7,
                     scratch.strip + bit / 8, strip_stride, bit & 7, cell,
                     raster_height);
    } else {
      ComposeScaled(source, source_pitch, source_bit, bit);
    }
  }
  ++strip_cells;
}

static u16 TransferRow(u32 offset, u16 width, u16 writing, u16 shift) {
  u16 part;
  u16 done = 0;
  u16 plane_index;
  u8 FAR* window;
  while (done < width) {
    window = MapFramebufferByte(offset);
    if (!window) {
      return 0;
    }
    part = width - done;
    if ((u16)offset && part > 0U - (u16)offset) {
      part = 0U - (u16)offset;
    }
    for (plane_index = 0; plane_index < 4; ++plane_index) {
      SelectPlane(plane_index);
      if (writing) {
        if (shift && !done) {
          u8 mask = 255 >> shift;
          scratch.scroll_row[plane_index][0] =
              (scratch.scroll_row[plane_index][0] & mask) | (window[0] & ~mask);
        }
        if (shift && done + part == width) {
          u8 mask = 255 << (8 - shift);
          scratch.scroll_row[plane_index][width - 1] =
              (scratch.scroll_row[plane_index][width - 1] & mask) |
              (window[part - 1] & ~mask);
        }
        raster_copy(window,
                    PTR(u8, resident_segment,
                        (u16)&scratch.scroll_row[plane_index][done]),
                    part);
      } else {
        raster_copy(PTR(u8, resident_segment,
                        (u16)&scratch.scroll_row[plane_index][done]),
                    window, part);
      }
    }
    offset += part;
    done += part;
  }
  return 1;
}

static void CopyScrollEdges(u16 destination, u16 source, u16 width, u16 shift) {
  u8 FAR* window = PTR(u8, framebuffer, 0);
  u8 first_mask = 255 >> shift;
  u8 last_mask = 255 << (8 - shift);
  u16 plane;
  for (plane = 0; plane < 4; ++plane) {
    SelectPlane(plane);
    window[destination] =
        (window[source] & first_mask) | (window[destination] & ~first_mask);
    window[destination + width - 1] =
        (window[source + width - 1] & last_mask) |
        (window[destination + width - 1] & ~last_mask);
  }
}

/* The text columns of LINES picture lines. The two ranges may overlap. */
u16 CALL raster_move(u16 source_line, u16 destination_line, u16 lines) {
  u16 shift = viewport_x & 7;
  u16 width = TEXT_COLS * font_width * pixel_scale / 8 + (shift != 0);
  u16 down = destination_line > source_line;
  u16 row;
  if (!lines || source_line == destination_line) {
    return 1;
  }
  if (linear_color) {
    return linear_move(source_line, destination_line, lines);
  }
  if (width > sizeof(scratch.scroll_row[0]) || !begin_draw()) {
    return 0;
  }
  for (row = 0; row < lines; ++row) {
    u16 line = down ? lines - row - 1 : row;
    u32 source =
        MultiplyWide(source_line + line, display_pitch) + viewport_x / 8;
    u32 destination =
        MultiplyWide(destination_line + line, display_pitch) + viewport_x / 8;
    if ((source >> 16) == (destination >> 16) &&
        (u16)source <= 65535U - (width - 1) &&
        (u16)destination <= 65535U - (width - 1)) {
      if (!MapFramebufferByte(source)) {
        break;
      }
      if (!down && !shift && width == display_pitch) {
        /* Rows without a margin are one run up to the end of the bank. */
        u16 rows = (65535U - (width - 1) - (u16)source) / width + 1;
        if (rows > lines - row) {
          rows = lines - row;
        }
        raster_latches((u16)destination, (u16)source, rows * width);
        row += rows - 1;
      } else if (shift) {
        CopyScrollEdges((u16)destination, (u16)source, width, shift);
        raster_latches((u16)destination + 1, (u16)source + 1, width - 2);
      } else {
        raster_latches((u16)destination, (u16)source, width);
      }
    } else if (!TransferRow(source, width, 0, shift) ||
               !TransferRow(destination, width, 1, shift)) {
      break;
    }
  }
  end_draw();
  return active && row == lines;
}

/* Blank whole lines of the picture, side margins included. */
void CALL raster_clear(u16 y, u16 rows) {
  if (rows > screen.height - y) {
    rows = screen.height - y;
  }
  if (rows && begin_draw()) {
    raster_flush();
    StatusLine(0, y, screen.width, 0, rows);
    end_draw();
  }
}

u16 CALL raster_scroll(u16 first, u16 last, u16 count, u16 down) {
  u16 height = raster_height * pixel_scale;
  u16 rows = last - first + 1 - count;
  u16 top = pan_line + viewport_y + first * height;
  u16 below = top + count * height;
  if (!raster_move(down ? top : below, down ? below : top, rows * height)) {
    return 0;
  }
  move_cells(PTR(u16, resident_segment, (u16)shadow),
             (first + (down ? count : 0)) * TEXT_COLS,
             (first + (down ? 0 : count)) * TEXT_COLS, rows * TEXT_COLS);
  return 1;
}

void CALL raster_cursor(u16 position, u16 lines) {
  u16 x;
  u16 y;
  u16 width;
  u16 height;
  u16 plane_index;
  u16 byte_index;
  u16 bytes;
  u16 row_offset;
  u8 FAR* framebuffer_byte;
  u32 offset;
  u32 row_start;
  u8 mask;
  if (linear_color) {
    linear_cursor(position, lines);
    return;
  }
  if (!begin_draw()) {
    return;
  }
  if (lines > 16) {
    lines = 16;
  }
  width = font_width * pixel_scale;
  height = ((lines * font_body_height + 15) >> 4) * pixel_scale;
  x = viewport_x + (position & 255) * width;
  y = viewport_y +
      ((position >> 8) * raster_height + font_body_height) * pixel_scale -
      height;
  bytes = ((x & 7) + width + 7) / 8;
  row_start = MultiplyWide(y + pan_line, display_pitch) + (x >> 3);
  for (plane_index = 0; plane_index < 4 && active; ++plane_index) {
    SelectPlane(plane_index);
    offset = row_start;
    for (row_offset = 0; row_offset < height && active; ++row_offset) {
      for (byte_index = 0; byte_index < bytes; ++byte_index) {
        mask = byte_index ? 255 : 255 >> (x & 7);
        if (byte_index == bytes - 1 && ((x + width) & 7)) {
          mask &= 255 << (8 - ((x + width) & 7));
        }
        framebuffer_byte = MapFramebufferByte(offset + byte_index);
        if (!framebuffer_byte) {
          break;
        }
        *framebuffer_byte ^= mask;
      }
      offset += display_pitch;
    }
  }
  end_draw();
}

u16 CALL raster_pixel(u16 x, u16 y, u16 color, u16 writing) {
  u16 plane_index;
  u16 result = 0;
  u8 mask = 0x80 >> (x & 7), value;
  u8 FAR* framebuffer_byte;
  u32 offset = MultiplyWide(y + pan_line, display_pitch) + (x >> 3);
  if (linear_color) {
    return linear_pixel(x, y, color, writing);
  }
  if (!begin_draw()) {
    return 0;
  }
  for (plane_index = 0; plane_index < 4; ++plane_index) {
    SelectPlane(plane_index);
    framebuffer_byte = MapFramebufferByte(offset);
    if (!framebuffer_byte) {
      break;
    }
    value = *framebuffer_byte;
    if (value & mask) {
      result |= 1 << plane_index;
    }
    if (writing) {
      if (color & 0x80) {
        if (color & (1 << plane_index)) {
          *framebuffer_byte = value ^ mask;
        }
      } else {
        *framebuffer_byte =
            (value & ~mask) | ((color & (1 << plane_index)) ? mask : 0);
      }
    }
  }
  end_draw();
  return result;
}

void CALL raster_read(u16 plane_index, u32 offset, u16 segment, u16 destination,
                      u16 count) {
  u16 part;
  u16 i;
  u8 FAR* source;
  u8 FAR* out = PTR(u8, segment, destination);
  if (linear_color) {
    linear_read(offset, segment, destination, count);
    return;
  }
  if (!begin_draw()) {
    return;
  }
  offset += MultiplyWide(pan_line, display_pitch);
  WritePortWord(0x3ce, 4 | (plane_index << 8));
  while (count) {
    source = MapFramebufferByte(offset);
    if (!source) {
      break;
    }
    part = count;
    if ((u16)offset && part > 0U - (u16)offset) {
      part = 0U - (u16)offset;
    }
    for (i = 0; i < part; ++i) {
      *out++ = *source++;
    }
    count -= part;
    offset += part;
  }
  end_draw();
}
