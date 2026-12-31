/* INT 10h policy: which calls the console answers, and which the BIOS keeps.
 * vesa.asm has copied the caller's registers to `request`. */
#include "vesa_console.h"

static u8 allow_mode = 1;

/* AH=14h AL=11h..18h: diagnostics that also work while suspended. */
static int AnswerQuery(u16 subfunction) {
  u32 offset;
  switch (subfunction) {
    case 17:
      request.ax = 0x5356;
      request.bx = 1;
      request.cx = sizeof(screen);
      request.es = resident_segment;
      request.di = (u16)&screen;
      request.si = resident_bytes;
      request.bp = banked_text;
      request.dx = framebuffer;
      return 1;
    case 19:
      request.ax = 0x4632;
      request.bx = font_kind;
      request.cx = font_kb;
      request.dx = font_fault;
      request.si = font_width;
      request.di = font_height;
      return 1;
    case 21:
      request.ax = 0x5650;
      request.bx = viewport_x;
      request.cx = viewport_y;
      request.dx = pixel_scale;
      request.si = (u16)plane_bytes;
      request.di = (u16)(plane_bytes >> 16);
      return 1;
    case 24:
      /* DX:AX is the bytes written to the linear map since the previous
       * reset. CX=1 clears the counter after reporting it. Planar draws leave
       * it zero. */
      request.ax = (u16)lfb_bytes;
      request.dx = (u16)(lfb_bytes >> 16);
      request.bx = linear_color;
      if (request.cx == 1) {
        lfb_bytes = 0;
      }
      return 1;
    case 18:
    case 20:
      offset = request.si;
      if (subfunction == 20) {
        offset |= (u32)request.dx << 16;
      }
      if (!active || (linear_color ? request.bx != 0 : request.bx > 3) ||
          offset > plane_bytes || request.cx > plane_bytes - offset ||
          request.di > 65535U - request.cx) {
        request.ax = 1;
      } else if (!text_ready()) {
        request.ax = 2;
      } else if (!request.cx) {
        request.ax = 0;
      } else {
        raster_read(request.bx, offset, request.es, request.di, request.cx);
        request.ax = active ? 0 : 1;
        if (!active) {
          UpdateKeyboardState();
        }
      }
      return 1;
  }
  return 0;
}

/* AH=14h, the HHBIOS display interface. */
static void DispatchHhbiosRequest(void) {
  u16 text_position = request.dx;
  switch (request.ax & 255) {
    case 6:
      HoldPictureHome();
      request.ax = 0x0f12;
      request.bx = (text_rows << 8) | 4;
      request.cx = (raster_height << 8) | (text_rows + 1);
      request.dx = 0x80 | traditional;
      request.si = screen.width - 1;
      request.di = screen.height - 1;
      request.bp = framebuffer;
      break;
    case 7:
      logical_mode = (u8)(request.bx >> 8);
      WriteBdaByte(0x49, logical_mode);
      break;
    case 8:
      if (IsTextPosition(text_position)) {
        raster_cursor(text_position, 16);
      }
      break;
    case 9:
      if (IsTextPosition(text_position)) {
        TextPage(active_page)[TextCellIndex(text_position)] =
            (request.bx << 8) | (request.bx >> 8);
        RequestRepaint();
      }
      break;
    case 11:
      blink = (u8)(request.bx >> 8);
      break;
    case 12:
      request.bx = resident_segment;
      request.ax = (u16)shadow;
      break;
    case 13:
      period = (u8)(request.bx >> 8);
      if (!period) {
        period = 1;
      }
      break;
    case 14:
      request.bx = resident_segment;
      request.ax = frame_alias_offset;
      break;
    case 16:
      boundary(&request);
      break;
    default:
      DispatchStatusRequest();
      break;
  }
}

/* AX=4F02h. */
static void SetVbeMode(void) {
  u8 previous_cursor = cursor_visible;
  u16 mode = request.bx & 0x3fff;
  u8 previous = SuspendConsole();
  bios(&request);
  if (request.ax != 0x004f) {
    ResumeConsole(previous, previous_cursor);
    return;
  }
  native_mode = 0xff;
  if (mode <= 3 && translate_text) {
    logical_mode = 3;
    direct = 1;
    if (text_rows != 25 && banked_text ? !SetTextRows(25, scan_lines / 25, 0)
                                       : !ActivateConsole(0)) {
      request.ax = 0x014f;
    }
  } else if (mode <= 3 || mode == 7) {
    native_mode = (u8)mode;
    UpdateKeyboardState();
  }
}

/* BX is an input subfunction, but 4F06 returns a byte pitch in the same
 * register. Classify ownership before entering BIOS. VBE 3.0
 * scheduling/stereo setters also own the display. */
static int VbeCallMovesDisplay(u16 subfunction) {
  u16 operation = request.bx & 255;
  switch (subfunction) {
    case 5:
      return !(request.bx & 0xff00);
    case 6:
      return operation == 0 || operation == 2;
    case 7:
      operation &= 0x7f;
      return operation == 0 || operation == 2 || operation == 3 ||
             (request.bx & 255) == 5 || (request.bx & 255) == 6;
  }
  return 0;
}

/* AH=4Fh. */
static void DispatchVbe(u16 subfunction) {
  if (subfunction > 3 || (subfunction == 2 && (request.bx & 0x8000))) {
    ResetPan();
  }
  if (subfunction == 4) {
    TransferVideoState();
  } else if (subfunction == 2) {
    SetVbeMode();
  } else if (VbeCallMovesDisplay(subfunction)) {
    u8 previous_cursor = cursor_visible;
    u8 previous = SuspendConsole();
    bios(&request);
    if (request.ax != 0x004f) {
      ResumeConsole(previous, previous_cursor);
    }
  } else {
    bios(&request);
  }
  /* Cursor removal or rollback can itself lose the graphics bank. */
  if (!active) {
    UpdateKeyboardState();
  }
}

/* AH=00h. Bit 7 of the mode preserves display memory. */
static void SetVideoMode(u16 subfunction) {
  u16 mode = subfunction & 127;
  u16 preserve = subfunction & 128;
  if (!allow_mode) {
    return;
  }
  SuspendConsole();
  if ((mode <= 3 && translate_text) || mode == 0x12) {
    logical_mode = mode == 0x12 ? 0x12 : 3;
    direct = logical_mode == 3;
    if (text_rows != 25 && banked_text) {
      SetTextRows(25, scan_lines / 25, preserve);
    } else {
      logical_height = scan_lines / 25;
      ActivateConsole(preserve);
    }
  } else {
    bios(&request);
    native_mode = mode <= 3 || mode == 7 ? (u8)mode : 0xff;
  }
  UpdateKeyboardState();
}

/* AH=09h and AH=0Ah: CX copies of one character, never past the page. */
static void WriteCells(u16 page_number, u16 character, int with_attribute) {
  u16 text_position = CursorPosition(page_number);
  u16 count = request.cx;
  u16 i;
  if (!IsTextPosition(text_position)) {
    return;
  }
  i = TextCellIndex(text_position);
  if (count > text_cells - i) {
    count = text_cells - i;
  }
  while (count--) {
    TextPage(page_number)[i] =
        (with_attribute ? request.bx << 8 : TextPage(page_number)[i] & 0xff00) |
        character;
    ++i;
  }
  RequestRepaint();
}

/* AH=0Bh. DOS CLS uses the CGA palette interface even in text mode. The
 * physical VBE BIOS may otherwise remap colors 1..3 as CGA colors. */
static void SetBorder(u16 palette) {
  if (!palette) {
    struct BiosRegisters border;
    ClearBytes(&border, sizeof(border));
    border.ax = 0x1007;
    border.bx = request.bx & 15;
    bios(&border);
    border.ax = 0x1001;
    bios(&border);
    WriteBdaByte(0x66, (ReadBdaByte(0x66) & 0xe0) | (request.bx & 31));
  } else if (palette == 1) {
    WriteBdaByte(0x66, (ReadBdaByte(0x66) & 0xdf) | ((request.bx & 1) << 5));
  }
}

/* AH=0Ch and AH=0Dh. */
static void TransferPixel(u16 color, int writing) {
  u16 pixel;
  if (request.cx >= screen.width || request.dx >= screen.height) {
    return;
  }
  pixel = raster_pixel(request.cx, request.dx, color, writing);
  if (!writing) {
    request.ax = (request.ax & 0xff00) | pixel;
  } else {
    u16 status_top = viewport_y + text_rows * raster_height * pixel_scale;
    if (request.dx >= status_top &&
        request.dx - status_top < raster_height * pixel_scale) {
      invalidate_prompt();
    }
  }
}

/* AH=11h. */
static void SelectFont(u16 subfunction, u16 user_height) {
  if (subfunction == 0x30) {
    bios(&request);
    request.cx = logical_height;
    request.dx = (request.dx & 0xff00) | last_row;
  } else if (subfunction == 0x10 || subfunction == 0x11 ||
             subfunction == 0x12 || subfunction == 0x14) {
    /* User-font activation also changes the logical row count.
     * Chinese scanout continues to use our native bitmap font. */
    u16 height = subfunction == 0x10   ? user_height
                 : subfunction == 0x12 ? 8
                 : subfunction == 0x11 ? 14
                                       : 16;
    if (height && height <= 32) {
      SetTextRows(scan_lines / height, height, 1);
    }
  }
}

/* AH=13h. AL bit 0 moves the cursor, bit 1 supplies an attribute per cell. */
static void WriteString(u16 page_number, u16 subfunction) {
  u16 saved = CursorPosition(page_number);
  u16 offset = request.bp;
  u16 i;
  SetCursorPosition(page_number, request.dx);
  for (i = 0; i < request.cx && offset < 0xffff; ++i) {
    u8 character = *PTR(u8, request.es, offset++);
    u8 attribute = (u8)request.bx;
    u16 text_position;
    if (subfunction & 2) {
      if (offset == 0xffff) {
        break;
      }
      attribute = *PTR(u8, request.es, offset++);
    }
    text_position = CursorPosition(page_number);
    if (IsTextPosition(text_position) && character >= 32) {
      TextPage(page_number)[TextCellIndex(text_position)] = (u16)attribute << 8;
    }
    WriteTeletype(character, page_number);
  }
  if (!(subfunction & 1)) {
    SetCursorPosition(page_number, saved);
  }
  RequestRepaint();
}

/* AH=16h: the 16-row bitmap of one character, or 32 bytes for a Hanzi. */
static void ReadGlyph(void) {
  u8 bits[32];
  u16 i;
  glyph(request.dx, bits);
  for (i = 0; i < (request.dx >> 8 ? 32 : 16); ++i) {
    *PTR(u8, request.bp, request.bx + i) = bits[i];
  }
}

/* AH=18h, the HHBIOS policy switches. */
static void SetPolicy(u16 subfunction, u16 value) {
  if (subfunction < 2) {
    hanzi = (u8)!subfunction;
    invalidate();
  } else if (subfunction == 12) {
    policy = (u8)value;
    invalidate();
  } else if (subfunction == 17 || subfunction == 18) {
    traditional = (u8)(subfunction == 18);
    invalidate();
    prompt_dirty = 1;
  } else if (subfunction == 19 || subfunction == 23) {
    invalidate();
    prompt_dirty = 1;
  }
  RepaintConsole();
}

/* AH=1Bh. Keep the BIOS capability pointer, but describe the logical mode.
 * DOSSHELL checks 2Ah and retries with the returned scanline setting. */
static void ReportFunctionality(void) {
  u8 FAR* info = PTR(u8, request.es, request.di);
  u16 i;
  if (request.di > 0xffc0) {
    request.ax &= 0xff00;
    return;
  }
  bios(&request);
  if ((request.ax & 255) != 0x1b) {
    return;
  }
  for (i = 0; i < 30; ++i) {
    info[4 + i] = ReadBdaByte(0x49 + i);
  }
  info[0x22] = (u8)text_rows;
  info[0x23] = (u8)logical_height;
  info[0x24] = 0;
  info[0x27] = 16;
  info[0x28] = 0;
  info[0x29] = (u8)page_count;
  info[0x2a] = scan_lines == 200 ? 0 : scan_lines == 350 ? 1 : 2;
  info[0x2d] &= ~0x20; /* backgrounds retain all sixteen colors */
}

/* Calls on the visible text console. Zero passes the call to the BIOS. */
static u16 DispatchConsole(u16 function, u16 subfunction, u16 page_number) {
  u16 text_position;
  /* A one-image adapter can expose only page zero without overlapping
   * scanout. Never accept an inaccessible page and overwrite graphics. */
  if ((page_number >= page_count || (!banked_text && page_number)) &&
      (function == 2 || function == 3 || function == 8 || function == 9 ||
       function == 10 || function == 0x13)) {
    return 1;
  }
  switch (function) {
    case 0x01:
      HideCursor();
      cursor_shape = request.cx;
      if ((cursor_shape & 31) < (cursor_shape >> 8 & 31)) {
        cursor_shape |= 0x2000;
      }
      WriteBdaWord(0x60, cursor_shape);
      ShowCursor();
      break;
    case 0x02:
      MoveCursor(page_number, request.dx);
      break;
    case 0x03:
      request.dx = CursorPosition(page_number);
      request.cx = cursor_shape;
      break;
    case 0x05:
      if (subfunction >= page_count) {
        break;
      }
      HideCursor();
      active_page = subfunction & 7;
      WriteBdaByte(0x62, (u8)active_page);
      WriteBdaWord(0x4e, active_page * page_bytes);
      invalidate();
      RepaintConsole();
      break;
    case 0x06:
    case 0x07:
      ScrollText(active_page, function == 7, subfunction, page_number,
                 request.cx, request.dx);
      RequestRepaint();
      break;
    case 0x08:
      text_position = CursorPosition(page_number);
      request.ax = IsTextPosition(text_position)
                       ? TextPage(page_number)[TextCellIndex(text_position)]
                       : 0;
      break;
    case 0x09:
    case 0x0a:
      WriteCells(page_number, subfunction, function == 9);
      break;
    case 0x0b:
      SetBorder(page_number);
      break;
    case 0x0c:
    case 0x0d:
      TransferPixel(subfunction, function == 0x0c);
      break;
    case 0x0e:
      WriteTeletype((u8)subfunction, active_page);
      RequestRepaint();
      break;
    case 0x0f:
      request.ax = (80 << 8) | logical_mode;
      request.bx = (request.bx & 255) | (active_page << 8);
      break;
    case 0x10:
      if (subfunction != 3) { /* keep sixteen background colors */
        bios(&request);
      }
      break;
    case 0x11:
      SelectFont(subfunction, page_number);
      break;
    case 0x13:
      WriteString(page_number, subfunction);
      break;
    case 0x14:
      DispatchHhbiosRequest();
      break;
    case 0x15:
      prompt_dirty = 1;
      RepaintConsole();
      break;
    case 0x16:
      ReadGlyph();
      break;
    case 0x17:
      HideCursor();
      cursor_on = (u8)subfunction;
      if (cursor_on) {
        ShowCursor();
      }
      break;
    case 0x18:
      SetPolicy(subfunction, page_number);
      break;
    case 0x1b:
      if (subfunction || request.bx) {
        return 0;
      }
      ReportFunctionality();
      break;
    default:
      return 0;
  }
  if (!active) {
    UpdateKeyboardState();
  }
  return 1;
}

/* Returns zero when the original BIOS must handle the call. */
u16 CALL dispatch(void) {
  u16 function = request.ax >> 8;
  u16 subfunction = request.ax & 255;
  if (function == 0xff) {
    request.ax = 0x56;
    return 1;
  }
  /* Pixel access and hardware state see the text written before them. */
  if (paint_pending &&
      (function == 0x0c || function == 0x0d || function == 0x4f ||
       (function == 0x14 && (subfunction == 8 || subfunction == 15 ||
                             subfunction == 18 || subfunction == 20)))) {
    RepaintConsole();
  }
  if (function == 0x14 && AnswerQuery(subfunction)) {
    return 1;
  }
  if (function == 0x4f) {
    DispatchVbe(subfunction);
    return 1;
  }
  /* Applications may select scanlines while a graphics font probe has
   * suspended us. Track that request before they return to text mode. */
  if (function == 0x12 && (request.bx & 255) == 0x30 && subfunction <= 2) {
    bios(&request);
    if ((request.ax & 255) == 0x12) {
      scan_lines = subfunction == 0 ? 200 : subfunction == 1 ? 350 : 400;
    }
    return 1;
  }
  /* These policies also apply while a native application owns the screen. */
  if (function == 0x18) {
    if (subfunction == 4 || subfunction == 5) {
      allow_mode = (u8)(subfunction == 5);
      return 1;
    }
    if (subfunction == 10 || subfunction == 11) {
      translate_text = direct = (u8)(subfunction == 11);
      UpdateKeyboardState();
      return 1;
    }
  }
  if (!function) {
    SetVideoMode(subfunction);
    return 1;
  }
  return active ? DispatchConsole(function, subfunction, request.bx >> 8) : 0;
}
