/* Bitmap geometry is independent of DOS, memory managers and printer I/O. */
#include "bitmap.h"

#include "../common/font_file.h"
#include "../common/gb2312.h"

int DecodeBitmapFont(const FontByte* header, FontWord size, BitmapFont* font) {
  FontFileInfo info;
  BitmapFont decoded;
  if (!DecodeFontFile(header, &info) || info.format != 2 ||
      (size != 24 && size != 32 && size != 40) || info.width != size / 2 ||
      info.height != size) {
    return 0;
  }
  decoded.width = info.width;
  decoded.height = info.height;
  decoded.records = info.records;
  decoded.payload_bytes = info.payload_bytes;
  decoded.stride = size / 8;
  decoded.record_bytes = info.record_bytes;
  *font = decoded;
  return 1;
}

FontWord BitmapFontSlot(FontWord code) {
  FontWord lead = code >> 8;
  FontWord trail = code & 255;
  if (!lead) {
    return trail;
  }
  /* PRNT represents halfwidth characters in its otherwise unused zone 10. */
  if (lead == 0xaa) {
    return trail & 127;
  }
  if (!GB_IS_LEAD(lead) || !GB_IS_TRAIL(trail)) {
    return 0xffff;
  }
  return 256 + GB_GLYPH(code);
}

/* A dot of a glyph on its side. */
static unsigned Pixel(const BitmapFont* font, const FontByte* glyph,
                      unsigned width, unsigned x, unsigned y,
                      unsigned attributes) {
  unsigned source_x;
  unsigned source_y;
  if (attributes & 8) {
    source_x = width - 1 - y;
    source_y = x;
  } else {
    source_x = y;
    source_y = font->height - 1 - x;
  }
  if (attributes & 128) {
    source_x = width - 1 - source_x;
    source_y = font->height - 1 - source_y;
  }
  return (glyph[source_y * font->stride + source_x / 8] >> (7 - source_x % 8)) &
         1;
}

/* ORs one row of the glyph into a row of output columns. Everything that
 * depends on the row alone is settled before the loop over its dots. */
static void ScatterRow(const BitmapFont* font, const FontByte* glyph,
                       unsigned width, unsigned y, unsigned attributes,
                       unsigned rotate, FontByte mask, FontByte* output) {
  const FontByte* source;
  int step = 3;
  if (rotate && (attributes & (8 | 16))) {
    unsigned x;
    for (x = 0; x < width; ++x, output += 3) {
      if (Pixel(font, glyph, width, x, y, attributes)) {
        *output |= mask;
      }
    }
    return;
  }
  if (attributes & 128) {
    y = font->height - 1 - y;
    output += (width - 1) * 3;
    step = -3;
  }
  source = glyph + y * font->stride;
  while (width) {
    FontByte bits = *source++;
    unsigned count = width < 8 ? width : 8;
    width -= count;
    if (!bits) {
      output += step * (int)count;
      continue;
    }
    do {
      if (bits & 128) {
        *output |= mask;
      }
      bits <<= 1;
      output += step;
    } while (--count);
  }
}

static void StyledRow(const BitmapFont* font, const FontByte* glyph,
                      unsigned width, unsigned y, unsigned attributes,
                      unsigned rotate, FontByte mask, FontByte* output) {
  if (((attributes & 2) && !y) ||
      ((attributes & 4) && y == font->height - 1U)) {
    do {
      *output |= mask;
      output += 3;
    } while (--width);
    return;
  }
  if (attributes & (32 | 64)) {
    unsigned half = font->height / 2;
    if (attributes & 32) {
      if (y >= half) {
        return;
      }
    } else {
      if (y < half) {
        return;
      }
      y -= half;
    }
    y *= 2;
    ScatterRow(font, glyph, width, y + 1, attributes, rotate, mask, output);
  }
  ScatterRow(font, glyph, width, y, attributes, rotate, mask, output);
}

static void CopyColumn(FontByte* target, const FontByte* source) {
  target[0] = source[0];
  target[1] = source[1];
  target[2] = source[2];
}

/* Three columns from every two, in place, so from the right. */
static void StretchColumns(FontByte* output, unsigned width) {
  unsigned pair = width / 2;
  while (pair--) {
    const FontByte* source = output + pair * 6;
    FontByte* target = output + pair * 9;
    CopyColumn(target + 6, source + 3);
    CopyColumn(target + 3, source + 3);
    CopyColumn(target, source);
  }
}

/* Two columns from every three. The second one keeps the dots of both. */
static void SqueezeColumns(FontByte* output, unsigned width) {
  FontByte* target = output;
  unsigned i;
  for (; width; width -= 3, output += 9, target += 6) {
    CopyColumn(target, output);
    for (i = 3; i < 6; ++i) {
      target[i] = output[i] | output[i + 3];
    }
  }
}

/* The output needs room for the native width, also when columns are dropped. */
FontWord RenderPrintBand(const BitmapFont* font, const FontByte* glyph,
                         FontWord code, FontWord format, FontWord attributes,
                         FontWord band, FontByte* output) {
  /* Attribute bit 0 belongs to PRNT's final output stage, as in READ24.
   * Applying reverse video here too would cancel the printer's inversion. */
  unsigned size = font->height;
  unsigned halfwidth = code < 256 || (code >> 8) == 0xaa;
  unsigned width = halfwidth ? size / 2 : size;
  unsigned columns = width;
  unsigned interleaved = size == 24 && (format & 0xf0) == 0x10;
  unsigned scale = size == 24 ? 1 : ((format >> 2) & 3) + 1;
  unsigned height = size * scale;
  unsigned bands = (height + 23) / 24;
  unsigned rotate = !halfwidth && (code >> 8) != 0xa9;
  unsigned y;
  FontByte mask;
  if (interleaved) {
    if (format & 1) {
      columns = width * 3 / 2;
    } else if (!(format & 2)) {
      columns = width * 2 / 3;
    }
    if (format & 2) {
      bands = 2;
    }
  }
  for (y = (columns > width ? columns : width) * 3; y;) {
    output[--y] = 0;
  }
  if (!glyph || (size != 24 && band >= bands) ||
      (interleaved && (format & 2) && band > 1)) {
    return (FontWord)columns;
  }
  mask = 128;
  for (y = 0; y < kPrintBandRows; ++y) {
    unsigned source_y = y;
    if (size != 24) {
      source_y = ((bands - 1 - band) * 24 + y) / scale;
    } else if (interleaved && (format & 2)) {
      /* READ24's 36-pixel glyph occupies the bottom 36 rows of two bands. */
      unsigned row = (1 - band) * 24 + y;
      source_y = row < 12 ? size : (row - 12) * 2 / 3;
    }
    if (source_y < size) {
      StyledRow(font, glyph, width, source_y, attributes, rotate, mask,
                output + y / 8);
    }
    mask >>= 1;
    if (!mask) {
      mask = 128;
    }
  }
  if (interleaved) {
    if (format & 1) {
      StretchColumns(output, width);
    } else if (!(format & 2)) {
      SqueezeColumns(output, width);
    }
  }
  return (FontWord)columns;
}
