/* Scroll by display start and compare the picture with a full repaint.
 *
 * PAN.TXT gets one line per step: the scanout address, and the number of bytes
 * that differ between the capture and (a) video memory at the scanout address,
 * (b) the picture after it moved home, (c) a complete repaint. S3 only: the
 * bank register is written directly, since VBE would already move the picture.
 *
 * Run "PANVIEW B" before VESA.COM: it saves the adapter's INT 10h in the
 * inter-application area at 0:4F0h. "PANVIEW S file" only saves the first
 * shown line, also after VESA.COM is gone. */
#include <conio.h>
#include <dos.h>
#include <i86.h>
#include <stdio.h>
#include <string.h>

static unsigned char part[512], other[512];
static unsigned planar, height, pitch;
static unsigned long total;
static unsigned long seed = 1;
static const unsigned char phrase[] = {0xd6, 0xd0, 0xce, 0xc4, 'a', 'b',
                                       0xb2, 0xe2, 0xca, 0xd4, ' ', 'Z'};

static unsigned Random(unsigned limit) {
  seed = seed * 1103515245UL + 12345;
  return (unsigned)(seed >> 16) % limit;
}

static unsigned Bios(unsigned ax, unsigned bx, unsigned cx, unsigned dx) {
  union REGPACK r;
  memset(&r, 0, sizeof(r));
  r.x.ax = ax;
  r.x.bx = bx;
  r.x.cx = cx;
  r.x.dx = dx;
  intr(0x10, &r);
  return r.x.ax;
}

static void Ticks(unsigned count) {
  volatile unsigned __far* clock = MK_FP(0x40, 0x6c);
  unsigned start = *clock;
  while (*clock - start < count) {
  }
}

static int Capture(unsigned plane, unsigned long offset, unsigned char* out,
                   unsigned count) {
  union REGPACK r;
  memset(&r, 0, sizeof(r));
  r.x.ax = 0x1414;
  r.x.bx = plane;
  r.x.cx = count;
  r.x.dx = (unsigned)(offset >> 16);
  r.x.si = (unsigned)offset;
  r.x.es = FP_SEG(out);
  r.x.di = FP_OFF(out);
  intr(0x10, &r);
  return r.x.ax == 0;
}

static unsigned char Crtc(unsigned index) {
  outp(0x3d4, index);
  return (unsigned char)inp(0x3d5);
}

/* Bytes per plane from the start of video memory to the first shown one.
 * INT 60h is the adapter's own INT 10h; see main. */
static unsigned long Scanout(void) {
  union REGPACK r;
  memset(&r, 0, sizeof(r));
  r.x.ax = 0x4f07;
  r.x.bx = 1;
  intr(0x60, &r);
  return r.x.ax == 0x004f ? (unsigned long)r.x.dx * pitch : 0xffffffffUL;
}

/* Read through the A000 window behind the driver's back. */
static void Raw(unsigned plane, unsigned long offset, unsigned char* out,
                unsigned count) {
  unsigned char bank, index, select, map, mode;
  unsigned i;
  _disable();
  index = (unsigned char)inp(0x3ce);
  outp(0x3ce, 4);
  select = (unsigned char)inp(0x3cf);
  outp(0x3ce, 5);
  mode = (unsigned char)inp(0x3cf);
  outp(0x3ce, 6);
  map = (unsigned char)inp(0x3cf);
  bank = Crtc(0x6a);
  outpw(0x3ce, 0x0506);
  if (planar) {
    outpw(0x3ce, (plane << 8) | 4);
    outpw(0x3ce, 0x0005);
  }
  for (i = 0; i < count; ++i, ++offset) {
    outpw(0x3d4, ((unsigned)(offset >> 16) << 8) | 0x6a);
    out[i] = *(unsigned char __far*)MK_FP(0xa000, (unsigned)offset);
  }
  outpw(0x3d4, ((unsigned)bank << 8) | 0x6a);
  outpw(0x3ce, ((unsigned)map << 8) | 6);
  outpw(0x3ce, ((unsigned)mode << 8) | 5);
  outpw(0x3ce, ((unsigned)select << 8) | 4);
  outp(0x3ce, index);
  _enable();
}

/* Save the picture, or count the bytes that differ from the saved one. */
static long Picture(FILE* file, int save, long scanout) {
  unsigned plane, count;
  unsigned long offset;
  long wrong = 0;
  rewind(file);
  for (plane = 0; plane < (planar ? 4 : 1); ++plane) {
    for (offset = 0; offset < total; offset += count) {
      count = total - offset > 512 ? 512 : (unsigned)(total - offset);
      if (scanout >= 0) {
        Raw(plane, scanout + offset, part, count);
      } else if (!Capture(plane, offset, part, count)) {
        return -1;
      }
      if (save) {
        fwrite(part, 1, count, file);
      } else {
        fread(other, 1, count, file);
        if (memcmp(part, other, count) != 0) {
          unsigned i;
          for (i = 0; i < count; ++i) {
            wrong += part[i] != other[i];
          }
        }
      }
    }
  }
  return wrong;
}

static void Output(unsigned steps) {
  unsigned i;
  while (steps--) {
    unsigned kind = Random(12);
    if (kind < 8) {
      unsigned length = Random(76) & ~1;
      for (i = 0; i < length; ++i) {
        Bios(0x0e00 | phrase[i % sizeof(phrase)], 7, 0, 0);
      }
      Bios(0x0e0d, 7, 0, 0);
      Bios(0x0e0a, 7, 0, 0);
    } else if (kind == 8) {
      Bios(0x0601 + Random(4), Random(128) << 8, 0, 0x184f);
    } else if (kind == 9) {
      Bios(Random(2) ? 0x0701 : 0x0601, 0x1e00, 0x0300, 0x114f);
    } else if (kind == 10) {
      Bios(0x0941, 0x2e, 9, 0);
    } else {
      Ticks(1 + Random(3));
    }
  }
}

int main(int argc, char** argv) {
  void(__interrupt __far * __far * adapter)() = MK_FP(0x40, 0xf0);
  union REGPACK r;
  unsigned __far* surface;
  FILE *report, *file;
  unsigned step;
  if (argc > 1 && argv[1][0] == 'B') {
    *adapter = _dos_getvect(0x10);
    return 0;
  }
  _dos_setvect(0x60, *adapter);
  if (argc > 1) { /* S file: save the first shown line */
    pitch = 1;
    report = fopen(argv[2], "w");
    fprintf(report, "%lu\n", Scanout());
    fclose(report);
    return 0;
  }
  memset(&r, 0, sizeof(r));
  r.x.ax = 0x1411;
  intr(0x10, &r);
  if (r.x.ax != 0x5356) {
    return 2;
  }
  surface = MK_FP(r.x.es, r.x.di);
  height = surface[1];
  pitch = surface[2];
  total = (unsigned long)pitch * height;
  memset(&r, 0, sizeof(r));
  r.x.ax = 0x1418;
  intr(0x10, &r);
  planar = !r.x.bx;
  report = fopen("PAN.TXT", "w");
  file = fopen("PICTURE.BIN", "w+b");
  if (!report || !file) {
    return 3;
  }
  Bios(0x0100, 0, 0x2000, 0); /* no blinking caret in the pictures */
  for (step = 0; step < 6; ++step) {
    unsigned long start;
    long raw, home, full;
    seed = step + 1;
    Output(step == 4 ? 400 : 30); /* the long one uses up the memory */
    Bios(0x1500, 0, 0, 0);
    Ticks(4);
    start = Scanout();
    if (Picture(file, 1, -1) < 0) {
      return 4;
    }
    raw = Picture(file, 0, start);
    if (step & 1) {
      Bios(0x4f07, 1, 0, 0); /* any display-start call brings it home */
    }
    home = Picture(file, 0, -1);
    Bios(0x1813, 0, 0, 0); /* repaint every cell and the status row */
    Ticks(4);
    full = Picture(file, 0, -1);
    fprintf(report, "%lu %ld %ld %ld %lu\n", start, raw, home, full,
            step & 1 ? Scanout() : 0UL);
  }
  fclose(file);
  fclose(report);
  Output(9); /* leave a moved picture for "PANVIEW S" */
  Bios(0x1500, 0, 0, 0);
  return 0;
}
