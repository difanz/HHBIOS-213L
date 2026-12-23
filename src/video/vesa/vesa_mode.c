/* VBE mode-information decoding. No BIOS calls: SETUP and the host tests build
 * this file too, with VESA_HOST. */
#include "vesa.h"

u16 ReadLittleEndianWord(const u8* bytes) {
  return bytes[0] | ((u16)bytes[1] << 8);
}

int DecodeVbeModeInfo(struct VbeSurface* output, const u8* mode_info,
                      u16 version, u16 mode) {
  u16 attributes = ReadLittleEndianWord(mode_info), window,
      width = ReadLittleEndianWord(mode_info + 18),
      height = ReadLittleEndianWord(mode_info + 20);
  u16 minimum_pitch;
  u16 bytes_per_pixel;
  u16 channel;
  u16 previous_channel;
  u16 pitch;
  u16 win_size;
  u16 win_gran;
  int lfb;
  int have_window;
  const u8* masks = mode_info;
  /* VBE <1.2 may omit everything after BytesPerScanLine. Never infer
   * geometry from a vendor mode number or use VGA ports on non-VGA modes. */
  if ((attributes & 0x19) != 0x19 || (version < 0x102 && !(attributes & 2))) {
    return 0;
  }
  if (!width || !height) {
    return 0;
  }
  lfb = version >= 0x200 && (attributes & 128);
  if (mode_info[27] == FORMAT_PLANAR4) {
    if (mode_info[24] != 4 || mode_info[25] != 4) {
      return 0;
    }
    minimum_pitch = width / 8 + (width % 8 != 0);
  } else {
    if (mode_info[24] != 1 ||
        (mode_info[27] != FORMAT_PACKED8 && mode_info[27] != FORMAT_DIRECT)) {
      return 0;
    }
    if (mode_info[27] == FORMAT_PACKED8 && mode_info[25] != 8) {
      return 0;
    }
    if (mode_info[27] == FORMAT_DIRECT && mode_info[25] != 15 &&
        mode_info[25] != 16 && mode_info[25] != 24 && mode_info[25] != 32) {
      return 0;
    }
    bytes_per_pixel = (mode_info[25] + 7) / 8;
    if (width > 65535U / bytes_per_pixel) {
      return 0;
    }
    minimum_pitch = width * bytes_per_pixel;
    if (mode_info[27] == FORMAT_DIRECT) {
      if (version < 0x102) {
        return 0;
      }
      /* VBE 3 may publish a different mask layout for the linear map. */
      masks = mode_info + 31;
      if (version >= 0x300 && lfb && mode_info[0x36]) {
        masks = mode_info + 0x36;
      }
      for (channel = 0; channel < 6; channel += 2) {
        if (!masks[channel] || masks[channel] > 8 ||
            masks[channel + 1] >= mode_info[25] ||
            masks[channel] + masks[channel + 1] > mode_info[25]) {
          return 0;
        }
        for (previous_channel = 0; previous_channel < channel;
             previous_channel += 2) {
          if (masks[channel + 1] <
                  masks[previous_channel + 1] + masks[previous_channel] &&
              masks[previous_channel + 1] <
                  masks[channel + 1] + masks[channel]) {
            return 0;
          }
        }
      }
    }
  }
  pitch = ReadLittleEndianWord(mode_info + 16);
  if (version >= 0x300 && lfb && ReadLittleEndianWord(mode_info + 0x32)) {
    pitch = ReadLittleEndianWord(mode_info + 0x32);
  }
  win_size = ReadLittleEndianWord(mode_info + 6);
  win_gran = ReadLittleEndianWord(mode_info + 4);
  if (pitch < minimum_pitch) {
    return 0;
  }
  window = (mode_info[2] & 6) == 6 ? 0 : ((mode_info[3] & 6) == 6 ? 1 : 2);
  have_window = window < 2 && ReadLittleEndianWord(mode_info + 8 + 2 * window);
  if (have_window) {
    if (!win_size || win_size > 64 || !win_gran || win_gran > win_size) {
      return 0;
    }
  } else if (!lfb || win_size > 64 || (win_size && win_gran > win_size)) {
    /* A missing window is acceptable only when the linear map is advertised. */
    return 0;
  }
  output->width = width;
  output->height = height;
  output->pitch = pitch;
  output->segment =
      have_window ? ReadLittleEndianWord(mode_info + 8 + 2 * window) : 0;
  output->window_kb = win_size;
  output->granularity_kb = win_gran;
  output->mode = mode;
  output->window = have_window ? (u8)window : 2;
  output->format = mode_info[27];
  output->bpp = mode_info[25];
  output->planes = mode_info[24];
  output->red_size = output->red_pos = output->green_size = output->green_pos =
      0;
  output->blue_size = output->blue_pos = 0;
  output->physical = 0;
  if (mode_info[27] == FORMAT_DIRECT) {
    masks = mode_info + 31;
    if (version >= 0x300 && lfb && mode_info[0x36]) {
      masks = mode_info + 0x36;
    }
    output->red_size = masks[0];
    output->red_pos = masks[1];
    output->green_size = masks[2];
    output->green_pos = masks[3];
    output->blue_size = masks[4];
    output->blue_pos = masks[5];
  }
  if (lfb) {
    output->physical = ReadLittleEndianWord(mode_info + 40) |
                       ((u32)ReadLittleEndianWord(mode_info + 42) << 16);
  }
  return 1;
}

static int PlanarConsole(const struct VbeSurface* surface,
                         const u8* mode_info) {
  /* The banked rasterizer admits 64 KiB VGA windows with integral bank
   * steps. */
  return !(ReadLittleEndianWord(mode_info) & 0x60) && surface->width >= 800 &&
         surface->height >= 600 && surface->width <= 4096 &&
         surface->height <= 2160 && surface->pitch && surface->pitch <= 512 &&
         !(surface->pitch & 1) && surface->format == FORMAT_PLANAR4 &&
         surface->window < 2 && surface->segment == 0xa000 &&
         surface->window_kb == 64 && surface->granularity_kb &&
         surface->granularity_kb <= 64 && !(64 % surface->granularity_kb);
}

static int LinearConsole(const struct VbeSurface* surface) {
  u16 pixel_bytes = surface->bpp == 32 ? 4 : 2;
  /* 24 bpp stays out of scope: a 3-byte pixel makes odd pitches and
   * unaligned scanlines expensive for a cell writer. 8-bit packed is decoded
   * but has no console rasterizer. */
  if (surface->format != FORMAT_DIRECT || !surface->physical) {
    return 0;
  }
  if (surface->bpp != 15 && surface->bpp != 16 && surface->bpp != 32) {
    return 0;
  }
  if (surface->width < 800 || surface->height < 600 || surface->width > 4096 ||
      surface->height > 2160) {
    return 0;
  }
  if (surface->width > 65535U / pixel_bytes) {
    return 0;
  }
  return surface->pitch >= surface->width * pixel_bytes &&
         surface->pitch <= 16384 && !(surface->pitch & 1);
}

/* Same geometry as the linear console, drawn through a 64 KiB window
 * when PhysBasePtr is missing or protected mode is already on. */
static int BankDirectConsole(const struct VbeSurface* surface) {
  u16 pixel_bytes = surface->bpp == 32 ? 4 : 2;
  if (surface->format != FORMAT_DIRECT) {
    return 0;
  }
  if (surface->bpp != 15 && surface->bpp != 16 && surface->bpp != 32) {
    return 0;
  }
  if (surface->window >= 2 || surface->segment != 0xa000 ||
      surface->window_kb != 64 || !surface->granularity_kb ||
      surface->granularity_kb > 64 || (64 % surface->granularity_kb)) {
    return 0;
  }
  if (surface->width < 800 || surface->height < 600 || surface->width > 4096 ||
      surface->height > 2160 || surface->width > 65535U / pixel_bytes) {
    return 0;
  }
  return surface->pitch >= surface->width * pixel_bytes &&
         surface->pitch <= 16384 && !(surface->pitch & 1);
}

int DirectConsole(const struct VbeSurface* surface) {
  return LinearConsole(surface) || BankDirectConsole(surface);
}

int DecodeConsoleModeInfo(struct VbeSurface* output, const u8* mode_info,
                          u16 version, u16 mode) {
  struct VbeSurface decoded;
  /* Keep the application-visible text grid independent of planar pixels.
   * Direct color needs either PhysBasePtr or a 64 KiB bank window. */
  if (!DecodeVbeModeInfo(&decoded, mode_info, version, mode) ||
      (!PlanarConsole(&decoded, mode_info) && !DirectConsole(&decoded))) {
    return 0;
  }
  *output = decoded;
  return 1;
}
