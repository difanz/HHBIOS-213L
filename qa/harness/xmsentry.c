/* Report the hook point of the XMS driver: XMSENTRY file
 * Writes its five bytes, the version, and the segment behind a far jump. */
#include <dos.h>
#include <i86.h>
#include <stdio.h>
#include <string.h>

static void(__far* xms_entry)(void);
static unsigned Version(void);
#pragma aux Version = \
    "xor ah,ah"       \
    "call dword ptr xms_entry" value[ax] modify[bx cx dx];

int main(int argc, char** argv) {
  union REGPACK r;
  unsigned char bytes[7];
  unsigned version;
  FILE* f;
  memset(&r, 0, sizeof(r));
  r.x.ax = 0x4310;
  intr(0x2f, &r);
  xms_entry = MK_FP(r.x.es, r.x.bx);
  _fmemcpy(bytes, MK_FP(r.x.es, r.x.bx), 5);
  version = Version();
  memcpy(bytes + 5, &version, 2);
  f = argc == 2 ? fopen(argv[1], "wb") : NULL;
  return !f || fwrite(bytes, 1, 7, f) != 7 || fclose(f);
}
