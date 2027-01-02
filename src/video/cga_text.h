/* The text console shared by CGA11.COM and CGA16.COM. */
#ifndef HHBIOS_VIDEO_CGA_TEXT_H_
#define HHBIOS_VIDEO_CGA_TEXT_H_

typedef unsigned char u8;
typedef unsigned short u16;

/* The caller's registers, in the order INT_10 pushes them. */
struct VideoRegisters {
  u16 ax;
  u16 bx;
  u16 cx;
  u16 dx;
  u16 di;
  u16 si;
  u16 bp;
  u16 es;
  u16 ds;
};

/* One INT 10h call. Returns 0 if it is done, and 1 to pass it to the BIOS. */
u16 CgaService(struct VideoRegisters __far* registers);

#pragma aux CgaService "CgaService" parm[dx ax] value[ax];

#endif
