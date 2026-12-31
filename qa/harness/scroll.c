/* Print a long mixed listing with EGA, VGA or HGA.COM and dump the screen.
 * MERGED.BIN has the pixels of the 25 text rows after the timer settled (four
 * bit planes, or the four banks of a Hercules card), REDRAWN.BIN the same after
 * a full redraw (AX=1813h), and TEXT.BIN the text page. */
#include <conio.h>
#include <dos.h>
#include <i86.h>
#include <stdio.h>
#include <string.h>

static const unsigned char kHanzi[] = {0xba, 0xba, 0xd7, 0xd6, 0xcf,
                                       0xb5, 0xcd, 0xb3, ' ',  0};
static unsigned char buffer[1024];
static unsigned adapter, plane_bytes;

static unsigned Video(unsigned ax, unsigned cx) {
  union REGPACK r;
  memset(&r, 0, sizeof(r));
  r.x.ax = ax;
  r.x.cx = cx;
  intr(0x10, &r);
  return r.x.ax;
}

static void Settle(void) {
  volatile unsigned long __far* clock = MK_FP(0x40, 0x6c);
  unsigned long start = *clock;
  while (*clock - start < 8) {
  }
}

static int Dump(const char* name) {
  unsigned plane, at, i;
  const unsigned char __far* screen = MK_FP(adapter == 'V'   ? 0xae02
                                            : adapter == 'E' ? 0xa000
                                                             : 0xb800,
                                            0);
  FILE* f = fopen(name, "wb");
  if (!f) {
    return 1;
  }
  for (plane = 0; plane < 4; ++plane) {
    for (at = 0; at < plane_bytes; at += i) {
      _disable();
      if (adapter != 'H') {
        outpw(0x3ce, plane << 8 | 4);
      }
      for (i = 0; i < sizeof(buffer) && at + i < plane_bytes; ++i) {
        buffer[i] = screen[at + i + (adapter == 'H' ? plane << 13 : 0)];
      }
      if (adapter != 'H') {
        outpw(0x3ce, 4);
      }
      _enable();
      fwrite(buffer, 1, i, f);
    }
  }
  return fclose(f);
}

int main(void) {
  unsigned line, i;
  FILE* f;
  adapter = Video(0xff00, 0) & 0xff;
  plane_bytes = 25 * 80 * (adapter == 'V' ? 18 : adapter == 'E' ? 14 : 4);
  Video(0x0100, 0x2000);
  for (line = 0; line < 200; ++line) {
    printf("%3u ", line);
    for (i = 0; i < line % 8; ++i) {
      printf(line & 8 ? "%s" : "plain text ", kHanzi);
    }
    printf("\n");
    fflush(stdout);
  }
  Settle();
  i = Dump("MERGED.BIN");
  f = fopen("TEXT.BIN", "wb");
  if (!f) {
    return 1;
  }
  _fmemcpy(buffer, MK_FP(adapter == 'H' ? 0xb000 : 0xb800, 0), 1000);
  fwrite(buffer, 1, 1000, f);
  fclose(f);
  Video(0x1813, 0);
  return i | Dump("REDRAWN.BIN");
}
