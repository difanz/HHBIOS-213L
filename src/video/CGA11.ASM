;	CGA11.ASM
;	1996.2.10, 10.10
;	11行显示. 程序正文在CGATEXT.INC, 与CGA16共用.

CGA_ROWS EQU	11
E_HS	EQU	9				;工作区行数-1
E_HLINE EQU	9				;每行扫描线数
E_GLYPH EQU	16				;字模扫描线数
E_HBYTE EQU	9*80				;每行字节数
E_WLINE EQU	10*9				;文本区扫描线数
E_WBYTE EQU	10*9*80			;文本区字节数

INCLUDE CGATEXT.INC
		END	START
