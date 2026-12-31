/* GB2312 double-byte ranges, as laid out in HZK16 and HH20.FNT: lead bytes
 * A1..F7, 94 trail bytes A1..FE each. Arguments are evaluated more than once
 * and must be unsigned. */
#ifndef HHBIOS_COMMON_GB2312_H_
#define HHBIOS_COMMON_GB2312_H_

#define GB_IS_LEAD(byte) ((byte) >= 0xa1 && (byte) <= 0xf7)
#define GB_IS_TRAIL(byte) ((byte) >= 0xa1 && (byte) <= 0xfe)

/* Zero-based glyph number of a valid (lead << 8 | trail) code. */
#define GB_GLYPH(code) ((((code) >> 8) - 0xa1) * 94 + ((code) & 255) - 0xa1)

#endif
