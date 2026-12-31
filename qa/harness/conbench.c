/* Console cost seen by a program, for any resident display driver.
 * Each case repeats for at least kMinTicks BIOS ticks, so one 55 ms tick is a
 * small error, and reports microseconds per operation. */
#include <dos.h>
#include <i86.h>
#include <stdio.h>
#include <string.h>

#define kMinTicks 18

static volatile unsigned long __far* const bios_clock = MK_FP(0x40, 0x6c);
static unsigned __far* const text = MK_FP(0xb800, 0);
static unsigned phase;
static unsigned char line[80];

static void Video(unsigned ax, unsigned bx, unsigned cx, unsigned dx) {
  union REGPACK r;
  memset(&r, 0, sizeof(r));
  r.x.ax = ax;
  r.x.bx = bx;
  r.x.cx = cx;
  r.x.dx = dx;
  intr(0x10, &r);
}
static void Idle(void) { Video(0x1500, 0, 0, 0); }
static void Teletype(void) { Video(0x0e41 + phase++ % 26, 7, 0, 0); }
static void MoveCaret(void) { Video(0x0200, 0, 0, 0x0a00 + (phase++ & 63)); }
static void OneCell(void) {
  text[1000] = 0x1741 + phase++ % 26;
  Idle();
}
static void Scroll(void) { Video(0x0601, 0x0700, 0, 0x184f); }
/* One line of output with its pixels: the paint that a listing repeats. */
static void ScrolledLine(void) {
  unsigned i;
  Scroll();
  for (i = 0; i < 70; ++i) {
    text[24 * 80 + i] = 0x0741 + (i + phase) % 26;
  }
  ++phase;
  Idle();
}
static void AsciiPage(void) {
  unsigned i;
  for (i = 0; i < 2000; ++i) {
    text[i] = 0x1741 + (i + phase) % 26;
  }
  ++phase;
  Idle();
}
static void HanziPage(void) {
  unsigned i;
  for (i = 0; i < 2000; i += 2) {
    text[i] = 0x17b0 + (i / 2 + phase) % 24;
    text[i + 1] = 0x17a1 + (i / 2 + phase) % 90;
  }
  ++phase;
  Idle();
}
static void DosLine(void) {
  union REGPACK r;
  memset(line, 'a' + phase++ % 26, 78);
  line[78] = '\r';
  line[79] = '\n';
  memset(&r, 0, sizeof(r));
  r.x.ax = 0x4000;
  r.x.bx = 1;
  r.x.cx = 80;
  r.x.ds = FP_SEG(line);
  r.x.dx = FP_OFF(line);
  intr(0x21, &r);
}
static void Compute(void) {
  volatile unsigned i;
  for (i = 0; i < 20000; ++i) {
  }
}

static void Measure(FILE* out, const char* name, void (*operation)(void)) {
  unsigned long start, elapsed, count = 0;
  operation();
  start = *bios_clock;
  while (*bios_clock == start) {
  }
  start = *bios_clock;
  do {
    operation();
    ++count;
    elapsed = *bios_clock - start;
  } while (elapsed < kMinTicks);
  fprintf(out, "%s_US=%lu\n", name, elapsed * 54925UL / count);
  fflush(out);
}

int main(void) {
  FILE* out = fopen("CONBENCH.TXT", "w");
  if (!out) {
    return 1;
  }
  /* The same foreground loop shows what the timer hook takes away. */
  Measure(out, "COMPUTE", Compute);
  Measure(out, "IDLE", Idle);
  Measure(out, "CARET", MoveCaret);
  Measure(out, "CELL", OneCell);
  Video(0x0200, 0, 0, 0);
  Measure(out, "TELETYPE", Teletype);
  Measure(out, "SCROLL", Scroll);
  Measure(out, "DOS_LINE", DosLine);
  Measure(out, "ASCII_PAGE", AsciiPage);
  Measure(out, "SCROLLED_LINE", ScrolledLine);
  Measure(out, "HANZI_PAGE", HanziPage);
  return fclose(out) != 0;
}
