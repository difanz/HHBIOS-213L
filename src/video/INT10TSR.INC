; INT10TSR.INC
; INT10V和INT10K共用: INT 1CH演奏处理,安装程序.

;----------------------------------------------------------------------------
FRE		DW	-1
YYC		DB	0
D_N		DB	1
D_NUM		DB	0		;循环次数
D_ADDR		DW	OFFSET D_BUF3	;处理地址

INT_1C		PROC	FAR
		STI
		CLD
		PUSH	DS
		PUSH	AX
		PUSH	SI
		PUSH	CS
		POP	DS
		PUSHF
		CALL	D_INT1C
		CMP	D_NUM,0 		;判执行次数?
		JZ	L_1CRET
		CMP	YYC,0			;判音长?
		JZ	L_1C01
		DEC	YYC			;音长-1
		JNZ	L_1CRET
		IN	AL,61H
		AND	AL,0FCH 		;关扬声器
		OUT	61H,AL
		JMP	SHORT L_1CRET
L_1C01:
		MOV	SI,D_ADDR
		LODSW				;取下一频率
		CMP	AX,-1			;判结束?
		JNZ	L_1C10
		MOV	D_ADDR,OFFSET D_BUF3
		CMP	D_NUM,-1		;判无限循环?
		JZ	L_1C01
		DEC	D_NUM			;执行次数-1
		JNZ	L_1C01
L_1CRET:
		POP	SI
		POP	AX
		POP	DS
		IRET
L_1C10:
		OR	AX,AX
		JZ	L_1C20
		PUSH	AX
		MOV	AL,0B6H
		OUT	43H,AL			;写定时器模式寄存器
		POP	AX
		OUT	42H,AL			;写定时器低位
		MOV	AL,AH
		OUT	42H,AL			;写定时器高位
		IN	AL,61H			;取端口B状态
		OR	AL,3
		OUT	61H,AL			;开启扬声器
L_1C20:
		LODSB				;取下一音长
		MOV	YYC,AL
		MOV	D_ADDR,SI		;存
		JMP	SHORT L_1CRET
INT_1C		ENDP

;----------------------------------------------------------------------------
IF E_VECTOR
STK		DB	256 DUP(0)
ENDIF
D_BUF1		DB	32 DUP (0)
D_BUF2		DB	32 DUP (0)
D_BUF3		DB	512 DUP(0)

;****************************************************************************
BEGIN:
		MOV	AX,1406H
		INT	10H
		CMP	AX,1406H
		JNZ	L_S20
		MOV	DX,OFFSET D_GW		;'GWINT10K.COM',0
		MOV	AX,3D00H		;打开文件
		INT	21H
		JB	L_S10
		MOV	BX,AX
		PUSH	CS
		POP	ES
		MOV	DI,80H
		MOV	SI,OFFSET L_GW
		MOV	CX,OFFSET L_S20-OFFSET L_GW
		REP	MOVSB			;以下程序传送到CS:80H
		MOV	AX,80H
		JMP	AX			;转CS:80H执行
L_S10:
		MOV	DX,OFFSET NOGW
L_ERR:
		MOV	AH,9
		INT	21H
		INT	20H
L_GW:
		MOV	DX,100H
		MOV	CX,2000H
		MOV	AH,3FH			;读文件
		INT	21H
		MOV	AH,3EH			;关闭
		INT	21H
		MOV	AX,100H
		JMP	AX			;转CS:100H执行
L_S20:
		MOV	AX,1903H		;取本模块安装状态AL
		INT	10H
IFE E_VECTOR
		CMP	AL,84H			;判安装INT10K?
		JZ	L_S30
ENDIF
		CMP	AL,85H			;判安装INT10V?
IF E_VECTOR
		JZ	L_S30
		CMP	AL,84H			;判安装INT10K?
ENDIF
		JNZ	L_S40
IF E_VECTOR
		CMP	BYTE PTR ES:[10DH],'V'  ;判安装过INT10V?
		JNZ	L_S30
ENDIF
		MOV	SI,10EH
		MOV	DI,SI
		MOV	CX,OFFSET BEGIN-10DH
		REP	MOVSB			;覆盖原INT10K
		CALL	S_00			;初始化参数
		XOR	AX,AX
		MOV	ES:D_FE,AX

		PUSH	ES
		POP	DS
		MOV	DX,OFFSET INT_10
		MOV	AX,2510H
		INT	21H
		MOV	DX,OFFSET INT_1C
		MOV	AX,251CH
		INT	21H
		MOV	AX,4C00H
		INT	21H
L_S30:
		MOV	DX,OFFSET ALREADY
		JMP	L_ERR
L_S40:
		MOV	AX,3510H
		INT	21H
		MOV	WORD PTR D_INT10,BX
		MOV	WORD PTR D_INT10+2,ES

		CALL	S_0			;初始化参数

		MOV	AX,CS
		CMP	AX,0A000H		;判LH?
		JA	L_S50
		MOV	SI,80H
		LODSB
		OR	AL,AL
		JZ	L_S45
L_S42:
		LODSB
		CMP	AL,0DH
		JZ	L_S45
		CMP	AL,'/'
		JNZ	L_S42
		LODSB
		AND	AL,5FH
		CMP	AL,'N'                  ;/N:驻留基本内存
		JNZ	L_S42
		JMP	SHORT L_S50
L_S45:
		CALL	S_GETUMB		;分配UMB段
		JZ	L_S60
L_S50:
		MOV	ES,DS:[2CH]
		MOV	AH,49H			;清环境块
		INT	21H
		CALL	S_SETINT
		MOV	DX,OFFSET BEGIN 	;驻留
		INT	27H
L_S60:
		MOV	AX,D_UMB
		OR	AX,AX
		JZ	L_S50
		DEC	AX
		MOV	ES,AX
		MOV	DI,8
		MOV	SI,OFFSET D_NAME
		MOV	CX,7
		REP	MOVSB			;向UMB文件控制块写入本模块名

		MOV	ES,D_UMB		;段
		XOR	SI,SI
		MOV	DI,SI
		MOV	CX,OFFSET BEGIN
		REP	MOVSB			;拷贝本模块到UMB
		PUSH	ES
		POP	DS

		CALL	S_SETINT

		PUSH	CS
		POP	DS
		MOV	ES,DS:[2CH]
		MOV	AH,49H			;清环境块
		INT	21H
		PUSH	CS
		POP	ES
		MOV	AH,49H			;清本模块
		INT	21H

		MOV	AH,50H			;设置新PSP
		MOV	BX,D_UMB
		INT	21H
		MOV	DX,D_LEN		;本模块长度(节)
		MOV	AX,3100H		;驻留
		INT	21H

D_NCFP		DW	0			;原内存分配策略
D_UMB0		DW	0			;原UMB连接状态
D_UMB		DW	0			;分配UMB段
D_LEN		DW	0			;本模块长度(节)

;子程序:取UMB段
S_GETUMB	PROC	NEAR
		MOV	DX,OFFSET BEGIN
		SHR	DX,1
		SHR	DX,1
		SHR	DX,1
		SHR	DX,1
		INC	DX
		MOV	D_LEN,DX		;本模块驻留长度(节)

		; TSR relocation/freeing requires DOS-owned UMBs, not raw XMS UMBs.
		CALL	S_UMB
		CMP	AL,AL			; caller checks D_UMB
		RET
S_GETUMB	ENDP

INCLUDE UMB.INC

S_SETINT	PROC	NEAR
		MOV	DX,OFFSET INT_10
		MOV	AX,2510H
		INT	21H

		MOV	AX,351CH
		INT	21H
		MOV	WORD PTR D_INT1C,BX
		MOV	WORD PTR D_INT1C+2,ES
		MOV	DX,OFFSET INT_1C
		MOV	AX,251CH
		INT	21H
		RET
S_SETINT	ENDP
