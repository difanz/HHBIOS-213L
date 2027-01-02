;	CGA16.ASM
;	1996.10.10
;	16行显示. 程序正文在CGATEXT.INC, 与CGA11共用.

CGA_ROWS EQU	16
E_HS	EQU	14				;工作区行数-1
E_HLINE EQU	6				;每行扫描线数
E_GLYPH EQU	12				;字模扫描线数
E_HBYTE EQU	6*80				;每行字节数
E_WLINE EQU	15*6				;文本区扫描线数
E_WBYTE EQU	15*6*80			;文本区字节数

INCLUDE CGATEXT.INC
		END	START
