/* Shared by the resident C modules of VESA.COM. The assembly ABI is vesa.h. */
#ifndef HHBIOS_SRC_VESA_CONSOLE_H_
#define HHBIOS_SRC_VESA_CONSOLE_H_
#include "vesa.h"

/* vesa_console.c: state */
extern struct VbeSurface preferred; /* the surface chosen at installation */
extern u16 vbe_version;
extern u8 vbe_mode;       /* zero selects plain VGA mode 12h */
extern u16 scan_lines;    /* 200, 350 or 400, as selected by AH=12h BL=30h */
extern u8 logical_mode;   /* the BIOS mode number applications see */
extern u8 translate_text; /* modes 0..3 become the Chinese console */
extern u8 native_mode;    /* adapter text mode in use, or FFh */
extern u8 period;         /* ticks between scans of B800 */
extern u8 blink;
extern u8 cursor_on;
extern u8 cursor_visible;
extern u16 cursor_shape;
extern u8 paint_pending;

/* vesa_console.c: BIOS and BIOS data area */
void ClearBytes(void* buffer, u16 byte_count);
void CallVideoBios(u16 ax, u16 bx, u16 cx, u16 dx);
u8 ReadBdaByte(u16 offset);
u16 ReadBdaWord(u16 offset);
void WriteBdaByte(u16 offset, u8 value);
void WriteBdaWord(u16 offset, u16 value);
u16 FAR* TextPage(u16 page_number);
u16 CursorPosition(u16 page_number);
void SetCursorPosition(u16 page_number, u16 text_position);
u16 TextCellIndex(u16 text_position);
int IsTextPosition(u16 text_position);
void UpdateKeyboardState(void);

/* vesa_console.c: cursor, painting and text */
void HideCursor(void);
void ShowCursor(void);
void MoveCursor(u16 page, u16 position);
void RepaintConsole(void);
void RequestRepaint(void);
void ScrollText(u16 page_number, u8 down, u16 count, u16 attribute, u16 top,
                u16 bottom);
void WriteTeletype(u8 character, u16 page_number);

/* vesa_console.c: surfaces */
u8 SuspendConsole(void);

/* vesa_pan.c */
extern u16 pan_limit;
extern u16 video_blocks;
int PrepareAperture(void);
int PanRows(u16 count);
void ShowPan(void);
void CALL ResetPan(void);
void HoldPictureHome(void);
void ForgetPan(void);
void ResumeConsole(u8 previous, u8 previous_cursor);
int ActivateConsole(u16 preserve);
int IsClassicSurface(u16 rows);
void SetTextGeometry(u16 rows, u16 height);
void UseSurface(const struct VbeSurface* saved);
u8 WindowCanBank(const struct VbeSurface* saved);
int SetTextRows(u16 rows, u16 height, u16 preserve);

/* vesa_state.c */
void TransferVideoState(void);

/* vesa_status.c */
extern u8 CALL prompt_notify;
extern u8 prompt_open;
extern u8 prompt_dirty; /* the whole row must be redrawn */
extern u8 prompt_attr;
void DrawStatusBar(void);
void DispatchStatusRequest(void);
#endif /* HHBIOS_SRC_VESA_CONSOLE_H_ */
