/* Scrolling by display start (VBE function 07h).
 *
 * A full-screen scroll normally reads and writes the whole picture. With spare
 * video memory it moves the display start instead: the text rows stay where
 * they are, the status row is copied below them, and only the new rows are
 * painted. When the start reaches the end of the spare memory, one ordinary
 * copy brings the picture back to line zero.
 *
 * Logical pixel lines never change. Every raster primitive adds pan_line when
 * it forms an address, so nothing else depends on where the picture is.
 *
 *   line 0 ............ pan_line ............ pan_line + height ... | text
 * pages [ margin, text rows, status row, margin ]
 */
#include "vesa_console.h"

/* 64 KiB blocks past the visible picture, enough for dozens of rows between
 * two copies. More would only make the clearing probe at a mode set slower. */
#define DIRECT_SPARE 32
#define PLANAR_SPARE 6
/* Text bank included, planar modes stay in the first 512 KiB of each plane.
 * DOSBox-X loses its VGA registers when bank 8 is filled. */
#define PLANAR_BLOCKS 8

u16 CALL pan_line;
u16 video_blocks;
u16 pan_limit;         /* the last usable pan_line; zero disables panning */
static u8 pan_blocked; /* until the next mode set */
static u16 pan_shown;  /* the line that the adapter starts at */

static u16 DivideWide(u32 value, u16 divisor);
#pragma aux DivideWide = "div cx" parm[dx ax][cx] value[ax] modify[dx];

/* Bring the picture back to line zero. Shadow, cursor and pointer keep their
 * logical positions. */
static void MovePictureHome(void) {
  u16 from = pan_line;
  pan_line = 0;
  raster_move(from + viewport_y, viewport_y, screen.height - viewport_y);
}

static void ClearMargin(void) {
  /* The bottom margin travels with the status row and stays blank. */
  raster_clear(0, viewport_y);
}

/* Make the adapter show pan_line. Call after painting: the new rows then
 * appear together with the scroll. */
void ShowPan(void) {
  if (!active || pan_shown == pan_line) {
    return;
  }
  if (!display_line(pan_line)) {
    pan_limit = 0;
    MovePictureHome();
    display_line(0);
  }
  pan_shown = pan_line;
  ClearMargin();
}

/* Before another program uses the adapter through VBE, and at unload. */
void CALL ResetPan(void) {
  if (active && (pan_line || pan_shown)) {
    if (pan_line) {
      MovePictureHome();
    }
    ShowPan();
  }
}

/* AX=1406h hands out the pixel segment. Programs that ask store planar pixels
 * through it, counting from the first screen line. */
void HoldPictureHome(void) {
  if (!linear_color) {
    ResetPan();
    pan_blocked = 1;
  }
}

/* A mode set starts at line zero again. */
void ForgetPan(void) {
  pan_blocked = 0;
  pan_line = pan_shown = 0;
}

/* Scroll all text rows up by COUNT, less than text_rows. Zero means that the
 * caller must copy. */
int PanRows(u16 count) {
  u16 row = raster_height * pixel_scale;
  u16 distance = count * row;
  u16 status = viewport_y + text_rows * row;
  u16 from = pan_line;
  u16 cell;
  if (pan_blocked || pan_limit < distance) {
    return 0;
  }
  if (pan_limit - from >= distance) {
    pan_line = from + distance;
    raster_move(from + status, pan_line + status, screen.height - status);
  } else {
    pan_line = 0;
    raster_move(from + viewport_y + distance, viewport_y,
                status - viewport_y - distance);
    raster_move(from + status, status, screen.height - status);
  }
  move_cells(PTR(u16, resident_segment, (u16)shadow), 0, count * TEXT_COLS,
             text_cells - count * TEXT_COLS);
  /* The new rows hold old pixels, so no shadow value describes them. */
  for (cell = text_cells - count * TEXT_COLS; cell < text_cells; ++cell) {
    shadow[cell] = ~TextPage(active_page)[cell];
  }
  return 1;
}

/* Set up B800. While the text bank is being chosen anyway, first try one at the
 * end of video memory. probe_text_bank clears everything below it and accepts
 * it only if the text survives, which also proves that the memory exists. */
int PrepareAperture(void) {
  u16 plane_blocks = (u16)((plane_bytes + 65535UL) >> 16);
  u16 blocks = linear_color ? video_blocks : video_blocks >> 2;
  u16 spare = linear_color ? DIRECT_SPARE : PLANAR_SPARE;
  u16 bank = text_bank;
  u16 limit;
  if (!linear_color && blocks > PLANAR_BLOCKS) {
    blocks = PLANAR_BLOCKS;
  }
  if (aperture_alias == 0xff) {
    pan_limit = 0;
    /* B800 decodes 32 KiB or 96 KiB past the start of its bank. */
    if ((linear_color ? banked_text_allowed : banked_text) &&
        blocks > plane_blocks + 2 && screen.width <= 2560) {
      blocks -= plane_blocks + (linear_color ? 2 : 1);
      if (spare > blocks) {
        spare = blocks;
      }
      for (; spare; spare >>= 1) {
        blocks = plane_blocks + spare;
        probe_blocks = blocks;
        text_bank = blocks * bank_step;
        limit = text_bank;
        if (aperture() && banked_text && text_bank == limit &&
            display_line(0)) {
          pan_limit =
              DivideWide((u32)blocks << 16, screen.pitch) - screen.height;
          break;
        }
        text_bank = bank;
        reprobe();
      }
      probe_blocks = 0;
      if (pan_limit) {
        return 1;
      }
    }
  }
  return aperture();
}
