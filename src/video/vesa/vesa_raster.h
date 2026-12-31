/* The open strip, shared by the two backends of vesa_raster.c. */
#include "vesa.h"

#define LINE_BYTES 1280 /* line_pixels, without its slack */

extern u16 strip_attribute;
extern u16 strip_stride;
extern u16 strip_x;
extern u16 strip_y;
extern u8 strip_ink;

/* vesa_direct.c: store the strip, WIDTH pixels wide, in direct color. */
void FlushDirect(const u8* source, u16 width);
