;		CGATEXT.INC
;		CGA11和CGA16共用: 中断入口和安装. CGA_ROWS=11或16,由主文件定义.
;		显示功能在cga_text.c, 参数为按INT_10入栈次序的寄存器.

		INCLUDE segments.inc
EXTRN		SYSCALL CgaService:NEAR
EXTRN		SYSCALL _KeyboardSegment:WORD
EXTRN		SYSCALL _CgaMode:BYTE
D_INT16 	EQU	_KeyboardSegment

SEG_A		SEGMENT PARA PUBLIC 'CODE'
		ASSUME	CS:DGROUP, DS:DGROUP

		ORG	100H
START:		JMP	BEGIN

IN_INT10	DB	0
D_INT10 	DD	0			;原INT10

INT_10		PROC	FAR
		CLI
		CMP	AX,1416H
		JZ	S_VIDEO_BUSY
		INC	CS:IN_INT10
		STI
		CLD
		CMP	AH,-1			;判安装?
		JNZ	L_00
		MOV	AL,'c'                  ;CGA11
		CBW
		JMP	SHORT S_VIDEO_RETURN
L_00:
		OR	AH,AH
		JZ	L_01
		CMP	AH,18H			;功能号>18H?
		JA	S_VIDEO_CHAIN
		CMP	CS:_CgaMode,4		;判西文方式?
		JB	S_VIDEO_CHAIN
L_01:
		PUSH	DS			;VideoRegisters
		PUSH	ES
		PUSH	BP
		PUSH	SI
		PUSH	DI
		PUSH	DX
		PUSH	CX
		PUSH	BX
		PUSH	AX
		MOV	AX,SP
		MOV	DX,SS
		PUSH	CS
		POP	DS
		CALL	CgaService
		OR	AX,AX			;=0已完成
		POP	AX
		POP	BX
		POP	CX
		POP	DX
		POP	DI
		POP	SI
		POP	BP
		POP	ES
		POP	DS
		JNZ	S_VIDEO_CHAIN
		JMP	SHORT S_VIDEO_RETURN
INT_10		ENDP

;子程序:执行原INT10
CallBios	PROC	NEAR SYSCALL PUBLIC
		PUSHF
		CALL	CS:D_INT10
		RET
CallBios	ENDP

		INCLUDE VIDEOIRQ.INC
SEG_A		ENDS

SEG_TAIL	SEGMENT WORD PUBLIC 'TAIL'
;****************************************************************************
BEGIN:
		MOV	AH,-1			;取安装模块?		2.10
		INT	10H
		CMP	AX,63H			;CAG11:'c'
		JNZ	L_S10
		MOV	AX,0E07H
		INT	10H
		MOV	AX,4C01H
		INT	21H
L_S10:
		MOV	AH,2FH			;取键盘模块中断
		INT	16H
		OR	BP,BP			;判有键盘模块?
		JNZ	L_S12
		MOV	BP,CS
L_S12:
		MOV	D_INT16,BP

		MOV	AX,3510H		;取原INT10
		INT	21H
		MOV	WORD PTR D_INT10,BX	;保存
		MOV	WORD PTR D_INT10+2,ES

		MOV	AX,OFFSET BEGIN+15
		MOV	CL,4
		SHR	AX,CL
		MOV	D_LEN,AX		;驻留长度(节)
		MOV	SI,81H			;命令行参数
L_S14:
		LODSB
		CMP	AL,0DH			;结束?
		JZ	L_S16
		CMP	AL,'/'			;开关符?
		JNZ	L_S14
		LODSB
		AND	AL,5FH
		CMP	AL,'N'			;<驻留基本内存>
		JNZ	L_S14
		JMP	SHORT L_S20
L_S16:
		CALL	S_UMB			;分配UMB段
		MOV	AX,D_UMB
		OR	AX,AX
		JZ	L_S20
		MOV	CX,CS
		CMP	BP,CX			;键盘模块段即本段?
		JNZ	L_S18
		MOV	D_INT16,AX
L_S18:
		DEC	AX
		MOV	ES,AX			;UMB内存控制块
		CLD
		MOV	DI,8
		MOV	SI,OFFSET D_NAME
		MOV	CX,4
		REP	MOVSW			;写入本模块名
		MOV	ES,D_UMB
		XOR	SI,SI
		XOR	DI,DI
		MOV	CX,OFFSET BEGIN
		REP	MOVSB			;拷贝本模块到UMB
		MOV	WORD PTR ES:[2CH],0	;新PSP无环境块
		PUSH	ES
		POP	DS
L_S20:
		MOV	DX,OFFSET INT_10	;DS=驻留段
		MOV	AX,2510H
		INT	21H

		MOV	AX,6
		INT	10H

		PUSH	CS
		POP	DS
		MOV	DX,OFFSET D_MSG
		MOV	AH,9
		INT	21H

		CMP	D_UMB,0
		JZ	L_S22
		MOV	AX,4C00H		;DOS收回原程序和环境块
		INT	21H
L_S22:
		MOV	ES,DS:[2CH]
		MOV	AH,49H			;清环境块
		INT	21H
		MOV	DX,D_LEN		;驻留长度(节)
		MOV	AX,3100H
		INT	21H

D_NCFP		DW	0			;原内存分配策略
D_UMB0		DW	0			;原UMB连接状态
D_UMB		DW	0			;分配UMB段
D_LEN		DW	0			;本模块长度(节)
IF CGA_ROWS EQ 16
D_NAME		DB	'CGA16',0,0,0
ELSE
D_NAME		DB	'CGA11',0,0,0
ENDIF

INCLUDE UMB.INC

D_MSG		DB	'  HHBIOS 2.13L 汉字系统',13,10
IF CGA_ROWS EQ 16
		DB	'北京晓军电脑公司 版权所有',13,10
ENDIF
		DB	'研制人:吴晓军  1996年10月',13,10,'$'

SEG_TAIL	ENDS
