/* Direct-color strips. Compiled into DIRECT_TEXT, which only a direct-color
 * console keeps resident: no static data here, it would land in the BSS. */
#include "vesa_raster.h"

extern u8 CALL line_pixels[];
extern u8 CALL raster_lut[128];
extern u16 CALL raster_lut_key;
void CALL raster_expand(const u8* source, u8* destination, u16 bytes);
void CALL raster_expand16(const u8* source, u8 FAR* destination, u16 width,
                          u16 rows, u16 stride, u16 pitch);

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

void FlushDirect(const u8* source, u16 width) {
  u16 bytes = width * linear_bpp_bytes;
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
