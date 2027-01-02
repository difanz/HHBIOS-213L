/* A 25-row Chinese text console on 640x200 or 320x200 CGA graphics.
 *
 * A 16-dot font leaves room for 10 rows (CGA11) or 15 rows (CGA16) above the
 * input-method line. All 25 rows are recorded here. The screen is a window on
 * them that follows the cursor. Scan lines alternate between two 8 KB banks,
 * so a row is counted in pairs of lines, 80 bytes to a pair in each bank. */
#include "cga_text.h"

#define FAR __far
#define FAR_POINTER(segment, offset) ((u8 FAR*)((segment) :> (offset)))

enum {
  kRows = 25,
#if CGA_ROWS == 11
  kLast = 9,  /* last row of the window */
  kPairs = 9, /* pairs of scan lines in a row */
  kGlyphLines = 16,
  kCursorLines = 15,
#else
  kLast = 14,
  kPairs = 6,
  kGlyphLines = 12,
  kCursorLines = 12,
#endif
  kLines = 2 * kPairs,
  kRowBytes = 80 * kPairs,
  kBank = 0x2000,
  kHintTop = (kLast + 1) * kRowBytes,
  kHintPairs = 8,
  kCellBytes = 18
};

enum Attribute {
  kInverse = 0x70,
  kHintInverse = 0x60,
  kHintMark = 0x4e,
  kXor = 0x80
};

/* How a recorded character takes part in a Hanzi. */
enum PairMark { kSingle = 0, kLead = 1, kTrail = 2, kPending = 0x80 };

/* The original INT 10h. */
void CallBios(u16 ax, u16 bx);
#pragma aux CallBios "CallBios" parm[ax][bx] modify[ax bx cx dx si di es];

/* Shared with CGATEXT.INC. INT_10 passes text modes to the BIOS by itself. */
u16 KeyboardSegment;
u8 CgaMode = 6;
u16 CgaColumns = 80;
u8 CgaText[2000];
u8 CgaAttribute[2000];
u8 CgaPair[2000];

static u16 window_top;
static u16 cursor_row; /* within the window */
static u16 cursor_column;
static u16 cursor_enabled;
static u16 cursor_shown;
static u16 cursor_lines = 2;
static u8 cursor_size_locked;
static u8 mode_locked;
static u8 hanzi_disabled;
static u8 simplified = 1;
#if CGA_ROWS == 11
static u8 tall_rows = 1; /* 18 scan lines to a row, otherwise 16 */
#endif
static u16 hint_column;
static u8 hint_lead;
static u8 cell[2][kCellBytes];

/* The font reader: returns the segment of a 16x16 glyph. */
u16 FontGlyph(u16 code, u16 simplified_ah);
#pragma aux FontGlyph = \
    "int 7fh" parm[dx][ax] value[dx] modify[ax bx cx si di es];

void CopyCell(const u8* from, u16 offset, u16 pairs);
#pragma aux CopyCell =     \
    "mov ax,0b800h"        \
    "mov es,ax"            \
    "next: lodsw"          \
    "mov es:[di],al"       \
    "mov es:[di+2000h],ah" \
    "add di,80"            \
    "loop next" parm[si][di][cx] modify[ax cx si di es];

/* Splits a 16x16 glyph into its left and right halves. */
void SplitGlyph(u16 segment, u8* to, u16 flip);
#pragma aux SplitGlyph = \
    "push ds"            \
    "push ds"            \
    "pop es"             \
    "mov ds,dx"          \
    "xor si,si"          \
    "mov cx,16"          \
    "next: lodsw"        \
    "xor ax,bx"          \
    "stosb"              \
    "mov es:[di+17],ah"  \
    "loop next"          \
    "pop ds" parm[dx][di][bx] modify[ax cx si di es];

void MoveWords(u16 segment, u16 to, u16 from, u16 bytes);
#pragma aux MoveWords = \
    "push ds"           \
    "push es"           \
    "pop ds"            \
    "shr cx,1"          \
    "rep movsw"         \
    "adc cx,cx"         \
    "rep movsb"         \
    "pop ds" parm[es][di][si][cx] modify[cx si di];

void FillWords(u16 segment, u16 to, u16 value, u16 bytes);
#pragma aux FillWords = \
    "shr cx,1"          \
    "rep stosw"         \
    "adc cx,cx"         \
    "rep stosb" parm[es][di][ax][cx] modify[cx di];

u16 DataSegment(void);
#pragma aux DataSegment = "mov ax,ds" value[ax];

static void MoveText(u8* to, const u8* from, u16 bytes) {
  MoveWords(DataSegment(), (u16)to, (u16)from, bytes);
}

static void FillText(u8* to, u8 value, u16 bytes) {
  FillWords(DataSegment(), (u16)to, value * 0x101, bytes);
}

/* ---- Cells ---- */

/* Leaves the glyph of an ASCII character in cell[0]. */
static void BuildCharacter(u8 character, u8 attribute) {
  const u8 FAR* rom = FAR_POINTER(0xf000, 0xfa6e + (character & 0x7f) * 8);
  u16 flip = attribute & kInverse ? 0xff : 0;
  u8* to = cell[0];
  u16 i;
  for (i = 0; i < 4; i++) {
    *to++ = flip;
  }
#if CGA_ROWS == 11
  for (i = 0; i < 4; i++) {
    u8 doubled;
    *to++ = *rom++ ^ flip;
    doubled = *rom++ ^ flip;
    *to++ = doubled;
    *to++ = doubled;
  }
  to[0] = 0;
  to[1] = 0;
#else
  for (i = 0; i < 8; i++) {
    *to++ = *rom++ ^ flip;
  }
#endif
}

#if CGA_ROWS == 16
/* Puts 16 lines in 12: the first two of every four become one. */
static void MergeLines(u8* to, u16 flip) {
  const u8* from = to;
  u16 i;
  for (i = 0; i < 4; i++) {
    to[0] = flip ? from[0] & from[1] : from[0] | from[1];
    *(u16*)(to + 1) = *(const u16*)(from + 2);
    from += 4;
    to += 3;
  }
}
#endif

/* Leaves the halves of a Hanzi in cell[0] and cell[1]. */
static void BuildHanzi(u8 lead, u8 trail, u8 attribute) {
  u16 flip = attribute & kInverse ? 0xffff : 0;
  u8* to = cell[0];
  SplitGlyph(FontGlyph(lead << 8 | trail, simplified << 8), to, flip);
#if CGA_ROWS == 11
  /* Line drawing characters reach the next row, others leave a gap. */
  to += kGlyphLines;
  to[0] = to[1] = lead == 0xa9 ? to[-1] : 0;
  to[kCellBytes] = to[kCellBytes + 1] = lead == 0xa9 ? to[kCellBytes - 1] : 0;
#else
  MergeLines(cell[0], flip);
  MergeLines(cell[1], flip);
#endif
}

static u16 RowPairs(void) {
#if CGA_ROWS == 11
  return tall_rows ? kPairs : kPairs - 1;
#else
  return kPairs;
#endif
}

/* XOR, and the 320-dot modes with two bytes and four colors to a cell. */
static void BlendCell(const u8* from, u16 offset, u8 attribute) {
  u8 color = (attribute & 3) * 0x55;
  u16 bytes = CgaMode == 6 ? 1 : 2;
  u16 lines = RowPairs() * 2;
  u16 i, j, bit;
  for (i = 0; i < lines; i++) {
    u8 FAR* to = FAR_POINTER(0xb800, offset + (i & 1 ? kBank : 0));
    u8 dots = *from++;
    for (j = 0; j < bytes; j++) {
      u16 value = dots;
      if (bytes == 2) {
        for (value = 0, bit = 0; bit < 4; bit++) {
          value = value << 2 | (dots & 0x80 ? 3 : 0);
          dots <<= 1;
        }
        value &= color;
      }
      to[j] = attribute & kXor ? to[j] ^ value : value;
    }
    offset += i & 1 ? 80 : 0;
  }
}

/* Shows a built cell count times from a position in the window. */
static void DrawCells(const u8* from, u16 row, u16 column, u8 attribute,
                      u16 count) {
  u16 offset = row * kRowBytes + column;
  u16 pairs = RowPairs();
  if (row > kLast) {
    return;
  }
  if (CgaMode == 6 && !(attribute & kXor)) {
    while (count--) {
      CopyCell(from, offset++, pairs);
    }
    return;
  }
  if (CgaMode != 6) {
    offset += column;
  }
  while (count--) {
    BlendCell(from, offset, attribute);
    offset += CgaMode == 6 ? 1 : 2;
  }
}

/* Shows the recorded Hanzi whose lead byte is at index. Its halves may lie in
 * two rows, and either row may be outside the window. */
static void DrawHanzi(u16 index, u16 row, u16 column, u8 attribute) {
  BuildHanzi(CgaText[index], CgaText[index + 1], attribute);
  DrawCells(cell[0], row, column, attribute, 1);
  if (++column == CgaColumns) {
    column = 0;
    row++;
  }
  DrawCells(cell[1], row, column, attribute, 1);
}

/* ---- Cursor ---- */

/* Inverts the given number of lines of a cell, from its bottom up. */
static void InvertCell(u16 row, u16 column, u16 lines) {
  u16 offset = row * kRowBytes + kRowBytes - 80 + kBank + column;
  if (CgaMode != 6) {
    offset += column;
  }
  while (lines--) {
    u8 FAR* to = FAR_POINTER(0xb800, offset);
    *to = ~*to;
    if (CgaMode != 6) {
      to[1] = ~to[1];
    }
    offset ^= kBank;
    if (offset & kBank) {
      offset -= 80;
    }
  }
}

static void ToggleCursor(void) {
  cursor_shown = !cursor_shown;
  InvertCell(cursor_row, cursor_column, cursor_lines);
}

static void ShowCursor(void) {
  if (cursor_enabled && !cursor_shown) {
    ToggleCursor();
  }
}

static void HideCursor(void) {
  if (cursor_shown) {
    ToggleCursor();
  }
}

/* ---- Window ---- */

/* Rows and columns of a rectangle, both ends included. */
struct Area {
  u16 left, top, right, bottom;
};

static struct Area area;

/* Moves the dots of area, which is within the window. Clears what is free;
 * 0 lines clears everything. */
static void ScrollDots(u16 lines, u16 down) {
  u16 wide = CgaMode != 6;
  u16 bytes = (area.right - area.left + 1) << wide;
  u16 to = (down ? (area.bottom + 1) * kRowBytes - 80 : area.top * kRowBytes) +
           (area.left << wide);
  u16 step = down ? (u16)-80 : 80;
  u16 distance = lines * (down ? (u16)-kRowBytes : kRowBytes);
  u16 clear = (area.bottom - area.top + 1) * kPairs;
  if (lines) {
    u16 move = clear - lines * kPairs;
    clear -= move;
    while (move--) {
      MoveWords(0xb800, to, to + distance, bytes);
      MoveWords(0xb800, to + kBank, to + kBank + distance, bytes);
      to += step;
    }
  }
  while (clear--) {
    FillWords(0xb800, to, 0, bytes);
    FillWords(0xb800, to + kBank, 0, bytes);
    to += step;
  }
}

/* Draws a row of the window from the record. Its dots have been cleared. Of a
 * Hanzi in two rows, only the half in this row is drawn. */
static void ShowRow(u16 row) {
  u16 index = (window_top + row) * CgaColumns;
  u16 column = 0;
  while (column < CgaColumns) {
    u16 count = 1;
    const u8* shown = cell[0];
    u8 attribute = CgaAttribute[index];
    u8 mark = CgaPair[index];
    if (mark == kSingle) {
      u8 character = CgaText[index];
      while (column + count < CgaColumns &&
             CgaText[index + count] == character &&
             CgaAttribute[index + count] == attribute &&
             CgaPair[index + count] == kSingle) {
        count++;
      }
      BuildCharacter(character, attribute);
    } else if (mark == kLead && CgaPair[index + 1] == kTrail) {
      attribute = CgaAttribute[index + 1];
      BuildHanzi(CgaText[index], CgaText[index + 1], attribute);
      if (column + 1 < CgaColumns) {
        DrawCells(cell[1], row, column + 1, attribute, 1);
      }
    } else if (mark == kTrail && column == 0 && index &&
               CgaPair[index - 1] == kLead) {
      BuildHanzi(CgaText[index - 1], CgaText[index], attribute);
      shown = cell[1];
    } else {
      shown = 0; /* half a Hanzi */
    }
    if (shown) {
      DrawCells(shown, row, column, attribute, count);
    }
    if (mark == kLead && shown) {
      count = 2;
    }
    column += count;
    index += count;
  }
}

/* Brings a recorded row into the window. The cursor must be hidden. */
static void MoveWindow(u16 row) {
  u16 down = row < window_top;
  u16 count, i;
  if (!down && row <= window_top + kLast) {
    return;
  }
  count = down ? window_top - row : row - window_top - kLast;
  window_top = down ? row : row - kLast;
  area.left = 0;
  area.top = 0;
  area.right = CgaColumns - 1;
  area.bottom = kLast;
  if (count > kLast) {
    count = kLast + 1;
  }
  ScrollDots(count > kLast ? 0 : count, down);
  for (i = 0; i < count; i++) {
    ShowRow(down ? i : kLast - i);
  }
}

static void PlaceCursor(u16 row, u16 column) {
  HideCursor();
  MoveWindow(row);
  cursor_row = row - window_top;
  cursor_column = column;
  *(u16 FAR*)FAR_POINTER(0, 0x450) = row << 8 | column;
}

/* ---- Recorded text ---- */

/* Scrolls area of the 25 rows, and the part of it that is in the window. */
static void Scroll(u16 lines, u16 down) {
  u16 width, move, row, step, i;
  u16 exposed_first, exposed_last, redraw;
  u16 to, distance;
  if (area.bottom >= kRows) {
    area.bottom = kRows - 1;
  }
  if (area.right >= CgaColumns) {
    area.right = CgaColumns - 1;
  }
  if (area.top > area.bottom || area.left > area.right) {
    return;
  }
  HideCursor();
  width = area.right - area.left + 1;
  move = area.bottom - area.top + 1;
  if (lines == 0 || lines >= move) {
    lines = 0;
    move = 0;
  } else {
    move -= lines;
  }
  row = down ? area.bottom : area.top;
  step = down ? (u16)-1 : 1;
  distance = lines * (down ? (u16)-CgaColumns : CgaColumns);
  for (i = area.top; i <= area.bottom; i++) {
    to = row * CgaColumns + area.left;
    if (move) {
      move--;
      MoveText(CgaText + to, CgaText + to + distance, width);
      MoveText(CgaAttribute + to, CgaAttribute + to + distance, width);
      MoveText(CgaPair + to, CgaPair + to + distance, width);
    } else {
      FillText(CgaText + to, ' ', width);
      FillText(CgaAttribute + to, 3, width);
      FillText(CgaPair + to, kSingle, width);
    }
    row += step;
  }

  if (area.bottom < window_top || area.top > window_top + kLast) {
    return;
  }
  /* Rows that come from outside the window must be drawn. */
  redraw = lines &&
           (down ? area.top < window_top : area.bottom > window_top + kLast);
  area.top = area.top > window_top ? area.top - window_top : 0;
  area.bottom = area.bottom - window_top;
  if (area.bottom > kLast) {
    area.bottom = kLast;
  }
  if (lines > area.bottom - area.top) {
    ScrollDots(0, 0);
    exposed_first = area.top;
    exposed_last = area.bottom;
  } else {
    ScrollDots(lines, down);
    exposed_first = down ? area.top : area.bottom - lines + 1;
    exposed_last = down ? area.top + lines - 1 : area.bottom;
  }
  if (redraw) {
    for (i = exposed_first; i <= exposed_last; i++) {
      ShowRow(i);
    }
  }
}

static int IsHanziByte(u8 character) {
  return character > 0xa0 && character != 0xff && !hanzi_disabled;
}

/* Writes at the cursor, which is hidden and does not move. A repeated
 * character continues in the next rows. One half of a Hanzi is recorded as
 * pending, and both are drawn when the other half arrives. */
static void WriteCharacter(u8 character, u8 attribute, u16 count) {
  u16 row = cursor_row;
  u16 column = cursor_column;
  u16 index = (window_top + row) * CgaColumns + column;
  if (count == 0) {
    return;
  }
  if (!IsHanziByte(character)) {
    BuildCharacter(character, attribute);
    while (count && window_top + row < kRows) {
      u16 run = CgaColumns - column;
      if (run > count) {
        run = count;
      }
      if (run == 1) {
        CgaText[index] = character;
        CgaAttribute[index] = attribute;
        CgaPair[index] = kSingle;
      } else {
        FillText(CgaText + index, character, run);
        FillText(CgaAttribute + index, attribute, run);
        FillText(CgaPair + index, kSingle, run);
      }
      DrawCells(cell[0], row, column, attribute, run);
      index += run;
      count -= run;
      column = 0;
      row++;
    }
    return;
  }
  CgaText[index] = character;
  CgaAttribute[index] = attribute;
  if (index && CgaPair[index - 1] == kPending) {
    index--;
    if (column-- == 0) {
      column = CgaColumns - 1;
      row--;
    }
  } else if (column == 0 || index + 1 >= kRows * CgaColumns ||
             CgaPair[index + 1] != kPending) {
    CgaPair[index] = kPending;
    return;
  }
  CgaPair[index] = kLead;
  CgaPair[index + 1] = kTrail;
  DrawHanzi(index, row, column, attribute);
}

static void NextRow(u16 row, u16 column) {
  if (row < kRows - 1) {
    PlaceCursor(row + 1, column);
    return;
  }
  PlaceCursor(row, column);
  area.left = 0;
  area.top = 0;
  area.right = CgaColumns - 1;
  area.bottom = kRows - 1;
  Scroll(1, 0);
}

static void Teletype(u8 character, u8 attribute) {
  u16 row = window_top + cursor_row;
  u16 column = cursor_column;
  switch (character) {
    case 7:
      CallBios(0x0e07, 0);
      return;
    case 8:
      PlaceCursor(row, column ? column - 1 : 0);
      break;
    case 10:
      NextRow(row, column);
      break;
    case 13:
      PlaceCursor(row, 0);
      break;
    default:
      HideCursor();
      WriteCharacter(character, attribute, 1);
      if (column + 1 < CgaColumns) {
        PlaceCursor(row, column + 1);
      } else {
        NextRow(row, 0);
      }
  }
  ShowCursor();
}

/* AH=13h. Modes 0 to 3 are those of the BIOS. Mode 4 writes up to a zero
 * byte, and mode 5 gives cx recorded characters the attribute bl. */
static void WriteString(struct VideoRegisters FAR* r) {
  const u8 FAR* from = FAR_POINTER(r->es, r->bp);
  u16 mode = (u8)r->ax;
  u8 attribute = (u8)r->bx;
  u16 old_row = window_top + cursor_row;
  u16 old_column = cursor_column;
  u16 row = r->dx >> 8;
  u16 column = (u8)r->dx;
  u16 count = r->cx;
  if (row >= kRows || column >= CgaColumns) {
    return;
  }
  PlaceCursor(row, column);
  while (mode == 4 || count--) {
    u8 character;
    if (mode == 5) {
      character =
          CgaText[(window_top + cursor_row) * CgaColumns + cursor_column];
    } else {
      character = *from++;
      if (mode == 4 && character == 0) {
        break;
      }
      if (character == 7 || character == 8 || character == 10 ||
          character == 13) {
        Teletype(character, attribute);
        HideCursor();
        continue;
      }
      if (mode == 2 || mode == 3) {
        attribute = *from++;
      }
    }
    WriteCharacter(character, attribute, 1);
    row = window_top + cursor_row;
    column = cursor_column + 1;
    if (column == CgaColumns) {
      column = 0;
      if (row < kRows - 1) {
        row++;
      }
    }
    PlaceCursor(row, column);
  }
  if (mode != 1 && mode != 3 && mode != 4) {
    PlaceCursor(old_row, old_column);
  }
  ShowCursor();
}

/* ---- Input-method line ---- */

static void ClearHint(u8 border) {
  FillWords(0xb800, kHintTop, border * 0x101, 80);
  FillWords(0xb800, kHintTop + kBank, border * 0x101, 80);
  FillWords(0xb800, kHintTop + 80, 0, 80 * (kHintPairs + 1));
  FillWords(0xb800, kHintTop + kBank + 80, 0, 80 * (kHintPairs + 1));
}

/* Writes at hint_column without moving it. The second half of a Hanzi comes
 * one column after the first. */
static void WriteHint(u8 character, u8 attribute, u16 count) {
  u16 flip = attribute & kHintInverse ? 0xffff : 0;
  u16 column = hint_column;
  const u16 FAR* rom;
  u16* to;
  u16 i;
  if (character > 0xa0) {
    if (!hint_lead) {
      hint_lead = character;
      return;
    }
    SplitGlyph(FontGlyph(hint_lead << 8 | character, simplified << 8), cell[0],
               flip);
    hint_lead = 0;
    if (column && column <= 80) {
      CopyCell(cell[0], kHintTop + 80 + column - 1, kHintPairs);
    }
    if (column < 80) {
      CopyCell(cell[1], kHintTop + 80 + column, kHintPairs);
    }
    return;
  }
  rom = (const u16 FAR*)FAR_POINTER(0xf000, 0xfa6e + (character & 0x7f) * 8);
  to = (u16*)cell[0];
  for (i = 0; i < 4; i++) {
    to[i] = flip;
    to[i + 4] = *rom++ ^ flip;
  }
  for (; count && column < 80; count--) {
    CopyCell(cell[0], kHintTop + 80 + column++, kHintPairs);
  }
}

static void HintService(struct VideoRegisters FAR* r) {
  u8 character = (u8)r->dx;
  u8 attribute = (u8)r->bx;
  switch ((u8)r->ax) {
    case 0: /* open */
      hint_column = 0;
      ClearHint(0xff);
      break;
    case 1: /* write, keep the position */
      WriteHint(character, attribute, r->cx);
      break;
    case 2: /* move */
      WriteHint(' ', 7, 1);
      if (character < 80) {
        hint_column = character;
        WriteHint('_', 7, 1);
      }
      break;
    case 3: /* write and advance */
      if (character == 7) {
        CallBios(0x0e07, 0);
        break;
      }
      if (character == 8) {
        WriteHint(' ', 7, 1);
        if (hint_column) {
          hint_column--;
        }
      } else {
        WriteHint(character, attribute, 1);
        if (hint_column < 80) {
          hint_column++;
        }
      }
      WriteHint('_', 7, 1);
      break;
    case 4: /* close */
      ClearHint(0);
      break;
    case 6: /* describe the screen */
      r->ax = 0x0106;
      r->bx = 0;
      r->cx = kLines << 8 | CGA_ROWS;
      r->dx = hint_column;
      r->si = 639;
      r->di = 199;
      r->bp = 0xb800;
      break;
    case 8: { /* invert the character at dx */
      u16 row = (r->dx >> 8) - window_top;
      if (row <= kLast && character < CgaColumns) {
        InvertCell(row, character, kGlyphLines);
      }
      break;
    }
    case 10: { /* the mark at the right end */
      static const u8 mark[] = {0xaf, 0xa1, 0xaf, 0xa2};
      u16 column = hint_column;
      u16 i;
      for (i = 0; i < sizeof(mark); i++) {
        hint_column = 76 + i;
        WriteHint(mark[i], kHintMark, 1);
      }
      hint_column = column;
      break;
    }
  }
}

/* ---- INT 10h ---- */

static u16 SetMode(u16 mode) {
  u8 FAR* keyboard = FAR_POINTER(KeyboardSegment, 0x100);
  u16 preserve = mode & 0x80; /* The BIOS keeps its memory too. */
  mode &= 0x7f;
  if (mode < 4) {
    cursor_shown = 0;
    CgaMode = mode;
    keyboard[1] = mode;
    return 1;
  }
  if (mode > 6) {
    mode = 6;
  }
  if (preserve) {
    HideCursor();
  }
  CgaMode = mode; /* Geometry follows the physical fallback. */
  keyboard[0] = mode;
  keyboard[1] = mode;
  CallBios(mode | preserve, 0);
  CallBios(0x0b00 | mode | preserve, 0x0102); /* green */
  CgaColumns = mode == 6 ? 80 : 40;
  cursor_enabled = 1;
  cursor_shown = 0;
  cursor_row = 0;
  cursor_column = 0;
  window_top = 0;
  if (!preserve) {
    FillText(CgaText, 0, sizeof(CgaText));
    FillText(CgaPair, kSingle, sizeof(CgaPair));
    FillText(CgaAttribute, 3, sizeof(CgaAttribute));
  }
  ShowCursor();
  return 0;
}

static void SetCursorLines(u16 lines) {
  HideCursor();
  cursor_lines = lines > kCursorLines ? kCursorLines : lines;
}

static void SetCursorShape(u16 shape) {
  u16 first = shape >> 8 & 0x1f;
  u16 last = shape & 0x1f;
  if (shape == 0) {
    return;
  }
  SetCursorLines(last < first ? 1 : last - first + 1);
  cursor_enabled = !(shape & 0x2000);
  ShowCursor();
}

/* Writes the 16 rows of the left half, then those of the right half. */
static void ReadGlyph(struct VideoRegisters FAR* r) {
  u8 FAR* to = FAR_POINTER(r->bp, r->bx);
  const u8 FAR* from;
  u16 i;
  if (r->dx >> 8) {
    from = FAR_POINTER(FontGlyph(r->dx, simplified << 8), 0);
    for (i = 0; i < 16; i++) {
      to[i] = *from++;
      to[i + 16] = *from++;
    }
    return;
  }
  from = FAR_POINTER(0xf000, 0xfa6e + (r->dx & 0x7f) * 8);
  for (i = 0; i < 8; i++) {
    to[i] = 0;
    to[i + 8] = from[i];
  }
}

static void SetOption(u16 option, u16 value) {
  switch (option) {
    case 0:
    case 1:
      hanzi_disabled = option;
      break;
    case 4:
    case 5:
      mode_locked = option == 4;
      break;
    case 13:
      cursor_size_locked = !(value >> 8);
      if (cursor_size_locked) {
        SetCursorLines((u8)value);
        ShowCursor();
      }
      break;
    case 17:
    case 18:
      simplified = option - 17;
      break;
#if CGA_ROWS == 11
    case 24:
    case 25:
      tall_rows = option == 24;
      break;
#endif
  }
}

u16 CgaService(struct VideoRegisters FAR* r) {
  u16 service = r->ax >> 8;
  u16 value = (u8)r->ax;
  u16 shown;
  u16 index;
  if (service == 0) {
    return mode_locked ? 0 : SetMode(value);
  }
  switch (service) {
    case 1:
      if (!cursor_size_locked) {
        SetCursorShape(r->cx);
      }
      break;
    case 2:
      if (r->dx >> 8 < kRows && (u8)r->dx < CgaColumns) {
        PlaceCursor(r->dx >> 8, (u8)r->dx);
        ShowCursor();
      }
      break;
    case 3:
      r->dx = (window_top + cursor_row) << 8 | cursor_column;
      r->cx = 0x0607;
      break;
    case 6:
    case 7:
      shown = cursor_shown;
      area.left = (u8)r->cx;
      area.top = r->cx >> 8;
      area.right = (u8)r->dx;
      area.bottom = r->dx >> 8;
      Scroll(value, service == 7);
      if (shown) {
        ShowCursor();
      }
      break;
    case 8:
      index = (window_top + cursor_row) * CgaColumns + cursor_column;
      r->ax = CgaAttribute[index] << 8 | CgaText[index];
      break;
    case 9:
    case 10:
      HideCursor();
      WriteCharacter(value, (u8)r->bx, r->cx);
      break;
    case 14:
      Teletype(value, (u8)r->bx);
      break;
    case 0x13:
      WriteString(r);
      break;
    case 0x14:
      HintService(r);
      break;
    case 0x15:
      if (value) {
        HideCursor();
      } else {
        ShowCursor();
      }
      break;
    case 0x16:
      ReadGlyph(r);
      break;
    case 0x17:
      HideCursor();
      cursor_enabled = value;
      ShowCursor();
      break;
    case 0x18:
      SetOption(value, r->bx);
      break;
    default:
      return 1;
  }
  return 0;
}
