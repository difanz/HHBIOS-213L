/* Resident display ABI. All sizes are bytes unless explicitly named otherwise.
 */
#ifndef HHBIOS_SRC_VESA_H_
#define HHBIOS_SRC_VESA_H_
/* CALL entry points and shared data retain their assembly ABI names. Private
 * C helpers and types follow Google naming; DOS builds still use C89 and the
 * compiler's far-pointer extensions. */
typedef unsigned char u8;
typedef unsigned short u16;
#if defined(VESA_HOST) && !defined(__WATCOMC__) && !defined(__BORLANDC__)
typedef unsigned int u32;
#else
typedef unsigned long u32;
#endif

/* Logical text geometry is independent of the physical surface. */
#define TEXT_COLS 80
#define TEXT_ROWS 25
#define MAX_TEXT_ROWS 50
#define CELL_WIDTH 10
#define CELL_HEIGHT 23
#define GLYPH_HEIGHT 20
#define MAX_FONT_WIDTH 24
#define MAX_FONT_HEIGHT 64
#define FORMAT_PLANAR4 3
#define FORMAT_PACKED8 4
#define FORMAT_DIRECT 6

/* An 8086 MUL already yields the full 32-bit address without a CRT helper. */
#if defined(__WATCOMC__)
static u32 MultiplyWide(u16 a, u16 b);
#pragma aux MultiplyWide = "mul dx" parm[ax][dx] value[dx ax] modify[ax dx];
#else
#define MultiplyWide(a, b) ((u32)(a) * (b))
#endif

#pragma pack(push, 1)
struct VbeSurface {
  u16 width;
  u16 height;
  u16 pitch;
  u16 segment;
  u16 window_kb;
  u16 granularity_kb;
  u16 mode;
  u8 window;
  u8 format;
  u8 bpp;
  u8 planes;
  u8 red_size;
  u8 red_pos;
  u8 green_size;
  u8 green_pos;
  u8 blue_size;
  u8 blue_pos;
  u32 physical;
};
/* Same order as the 8086 entry pushes; also used for original BIOS calls. */
struct BiosRegisters {
  u16 ax;
  u16 bx;
  u16 cx;
  u16 dx;
  u16 si;
  u16 di;
  u16 bp;
  u16 ds;
  u16 es;
  u16 flags;
};
#pragma pack(pop)

u16 ReadLittleEndianWord(const u8* bytes);
int DirectConsole(const struct VbeSurface* surface);
int DecodeVbeModeInfo(struct VbeSurface* out, const u8* info, u16 version,
                      u16 mode);
int DecodeConsoleModeInfo(struct VbeSurface* out, const u8* info, u16 version,
                          u16 mode);

#ifndef VESA_HOST
#define FAR __far
#define CALL __cdecl
#define PTR(type, seg, off) ((type FAR*)(((u32)(seg) << 16) | (u16)(off)))
extern struct BiosRegisters CALL request;
extern struct VbeSurface CALL screen;
extern u16 CALL resident_segment;
extern u16 CALL keyboard_segment;
extern u16 CALL font_segment;
extern u16 CALL font_offset;
extern u16 CALL framebuffer;
extern u16 CALL display_pitch;
extern u16 CALL active_page;
extern u16 CALL resident_bytes;
extern u8 CALL banked_text;
extern u16 CALL display_start;
extern u16 CALL split_line;
extern u16 CALL text_bank;
extern u16 CALL requested_mode;
extern u16 CALL requested_rows;
extern u16 CALL row_limit;
extern u8 CALL direct_resident;
extern u16 CALL viewport_x;
extern u16 CALL viewport_y;
extern u16 CALL pixel_scale;
extern u16 CALL bank_step;
extern u16 CALL raster_height;
extern u16 CALL text_rows;
extern u16 CALL text_cells;
extern u16 CALL page_bytes;
extern u16 CALL page_count;
extern u16 CALL logical_height;
extern u8 CALL last_row;
extern u8 CALL hardware_mode;
extern u8 CALL mouse_native;
extern u32 CALL plane_bytes;
extern u8 CALL linear_color;
extern u32 CALL lfb_bytes;
extern u16 CALL mapped_block;
extern u8 CALL mode_selected; /* an explicit /M was given */
extern u8 CALL banked_text_allowed;
extern u8 CALL active;
extern u8 CALL busy;
extern u8 CALL xms_depth; /* calls in progress inside the XMS driver */
extern u8 CALL policy;
extern u8 CALL hanzi;
extern u8 CALL traditional;
extern u8 CALL direct;
extern u16 CALL shadow[TEXT_COLS * MAX_TEXT_ROWS];
extern u16 CALL frame_alias_offset;
/* Classifier: rows to look at again, from index 1, and a mark for all rows. */
extern u8 CALL row_marks[MAX_TEXT_ROWS + 2];
extern u8 CALL all_marked;
void CALL font_seed(void);
u16 CALL font_open(void);
u16 CALL font_choose(u16 width, u16 height, u16 rows, u16 apply);
void CALL font_close(void);
u16 CALL font_text(u16 saving);
extern u16 CALL font_kind;
extern u16 CALL font_kb;
extern u16 CALL font_fault;
extern u16 CALL font_width;
extern u16 CALL font_height;
extern u16 CALL font_body_height;
extern u8 CALL font_extended;
extern char CALL font_name[64];
void CALL font_draw(u16 code, u16 attribute, u16 position, u16 wide);
extern u8 CALL raster_pair;
void CALL raster_packed_cell(const u8* source, u16 attribute, u16 position,
                             u16 source_pitch, u16 source_bit);
void CALL font_draw_half(u16 code, u16 half, u16 attribute, u16 position);
void CALL raster_flush(void);
void CALL raster_band(u16 position, u16 first, u16 rows, u16 color);
void CALL font_bitmap_draw(const u8* source, u16 attribute, u16 position);
void CALL bios(struct BiosRegisters* r);
void CALL refresh(void);
u16 CALL text_changed(void);
void CALL refresh_dirty(void);
u16 CALL text_ready(void);
void CALL invalidate(void);
void CALL invalidate_prompt(void);
void CALL boundary(struct BiosRegisters* r);
u16 CALL text_character(u16 code);
u16 CALL aperture(void);
void CALL reprobe(void);
u16 CALL begin_draw(void);
void CALL end_draw(void);
/* Cell ranges must fit in one segment; move_cells permits overlap. */
void CALL move_cells(u16 FAR* buffer, u16 destination, u16 source, u16 count);
void CALL fill_cells(u16 FAR* destination, u16 value, u16 count);
void CALL glyph(u16 code, u8* out);
u16 CALL initialize(void);
void CALL install_paint(void);
u16 CALL dispatch(void);
void CALL tick(void);
u16 CALL graphics_bank(u16 block);
/* Picture lines counted from the start of video memory. */
u16 CALL raster_move(u16 source, u16 destination, u16 lines);
void CALL raster_clear(u16 y, u16 rows);
u16 CALL raster_scroll(u16 first, u16 last, u16 count, u16 down);
void CALL raster_cursor(u16 position, u16 lines);
void CALL raster_status_edge(u16 y, u16 color);
void CALL raster_status_panel(u16 column, u16 width, u16 style, u16 inset);
u16 CALL raster_pixel(u16 x, u16 y, u16 color, u16 writing);
void CALL raster_read(u16 plane, u32 offset, u16 segment, u16 destination,
                      u16 count);
u16 CALL lfb_load(u32 source, u8* destination, u16 bytes);
void CALL lfb_a20(void);
void CALL linear_prepare(void);
/* Added to every logical pixel line; see vesa_pan.c. */
extern u16 CALL pan_line;
extern u16 CALL probe_blocks;  /* one text bank to try, or 0 */
extern u8 CALL aperture_alias; /* 0xff until the text aperture is known */
u16 CALL display_line(u16 line);
u16 CALL direct_lfb_ok(void);
u16 CALL linear_use_bank(void);
u16 CALL linear_bind_text(void);
u16 CALL linear_text_isolated(void);
void CALL linear_hline(u16 x, u16 y, u16 width, u16 color);
void CALL note_direct_window(u16 far_off, u16 far_seg, u16 bank, u16 lfb);
u16 CALL linear_row(u16 x, u16 y, const u8* pixels, u16 bytes);
extern u32 CALL linear_palette[16];
extern u8 CALL linear_bpp_bytes;
/* The mapped address of a pixel, and how many lines of BYTES fit from there.
 * Null when the linear map must be used or the first line crosses the window.
 */
u8 FAR* CALL linear_window(u16 x, u16 y, u16 bytes, u16* rows);
u16 CALL linear_move(u16 source, u16 destination, u16 lines);
void CALL linear_cursor(u16 position, u16 lines);
u16 CALL linear_pixel(u16 x, u16 y, u16 color, u16 writing);
void CALL linear_read(u32 offset, u16 segment, u16 destination, u16 count);
void CALL mouse_resume(void);
void CALL mouse_suspend(void);
u16 CALL mouse_prepare(u16 repaint);
u16 CALL mouse_erase(void);
void CALL mouse_poll(void);
void CALL mouse_paint(void);
u16 CALL mouse_covers(u16 position);
extern u16 CALL mouse_drawn; /* position of the painted pointer, or FFFFh */
#endif
#endif /* HHBIOS_SRC_VESA_H_ */
