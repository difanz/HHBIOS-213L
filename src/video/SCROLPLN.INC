; SCROLPLN.INC
; EGA,VGA共用: 虚屏/实屏滚动一行,空行填充. E_LINES=字符行扫描线数.

;子程序:虚屏滚动一行
S_XPGD		PROC	NEAR
		PUSH	AX
		MOV	CL,DL
		CMP	CS:D_67,6
		JNZ	L_GD3
		PUSHF				;保存方向标志
		PUSH	SI
		PUSH	DI
		DEC	CX
		SHL	CX,1
		ADD	SI,CX			;移行尾
		ADD	DI,CX
		MOV	CL,DL
		MOV	AL,0A1H
		STD
L_GD1:
		CMP	[SI],AL
		JNB	L_GD2
		CMPSW				;判两行相同?
		LOOPZ	L_GD1
		INC	CX
L_GD2:
		POP	DI
		POP	SI
		POPF				;恢复方向标志
L_GD3:
		MOV	AL,CL
		PUSH	SI
		PUSH	DI
		REP	MOVSW			;虚屏滚动
		POP	DI
		POP	SI

		PUSH	SI
		PUSH	DI
		CMP	CS:D_005A,0
		JZ	L_GD3A
	IFDEF SC_DEFER
		CMP	CS:D_SCPIX,0
		JNZ	L_GD3A
	ENDIF
		MOV	ES,D_B800
		MOV	DS,D_B800
		SUB	SI,OFFSET D_XPQ
		SUB	DI,OFFSET D_XPQ
		MOV	CL,DL			;写屏区可能已被直接改写,不能只比较虚屏区
		REP	MOVSW			;写屏区滚动
L_GD3A:
		PUSH	DX
		PUSH	AX
		MOV	DX,3C4H
		MOV	AX,0F02H
		OUT	DX,AX
		MOV	DX,3CEH
		MOV	AX,105H
		OUT	DX,AX
		POP	AX
		MOV	DS,CS:D_A000		;显示缓冲区段
		MOV	ES,CS:D_A000
		MOV	SI,CS:D_SI		;本行首显示缓冲区地址
		MOV	DI,CS:D_DI
		MOV	AH,E_LINES
		CMP	CS:D_67,7
		JZ	L_GD5
L_GD4:
		PUSH	SI
		PUSH	DI
		MOV	CL,AL
		REP	MOVSB			;实屏上滚
		POP	DI
		POP	SI
		ADD	SI,80
		ADD	DI,80
		DEC	AH
		JNZ	L_GD4
		JMP	SHORT L_GD6
L_GD5:
		PUSH	SI
		PUSH	DI
		MOV	CL,AL
		REP	MOVSB			;实屏下滚
		POP	DI
		POP	SI
		SUB	SI,80
		SUB	DI,80
		DEC	AH
		JNZ	L_GD5
L_GD6:
		MOV	AX,5
		OUT	DX,AX
		POP	DX
		POP	DI
		POP	SI

		POP	AX
		PUSH	CS
		POP	DS
		PUSH	CS
		POP	ES
		RET
S_XPGD		ENDP

;子程序:空行填充
S_KHTC		PROC	NEAR
		MOV	AL,' '
		MOV	CL,DL
		PUSH	DI
		REP	STOSW			;虚屏区填充
		POP	DI

		PUSH	DI
		CMP	CS:D_005A,0
		JZ	L_TC1A
	IFDEF SC_DEFER
		CMP	CS:D_SCPIX,0
		JNZ	L_TC1A
	ENDIF
		MOV	ES,D_B800		;写屏区段
		SUB	DI,OFFSET D_XPQ
		MOV	CL,DL
		REP	STOSW			;写屏区填充
L_TC1A:
		MOV	ES,D_A000		;显示缓冲区段
		MOV	DI,D_DI 		;本行首在显示缓冲区地址
		PUSH	DX
		PUSH	AX
		MOV	DX,3C4H
		MOV	AX,0F02H		;置四个位面
		OUT	DX,AX
		MOV	DX,3CEH
		XOR	AL,AL
		MOV	AH,BH			;填充色
		OUT	DX,AX
		MOV	AX,0F01H
		OUT	DX,AX
		POP	AX
		POP	DX
		CMP	DL,80
		JNZ	L_TC2
		MOV	CX,E_LINES*40		;整行时各扫描线相连
		CMP	CS:D_67,6
		JZ	L_TC1B
		DEC	DI			;下滚时从高地址填起
L_TC1B:
		REP	STOSW
		JMP	SHORT L_TC5
L_TC2:
		MOV	DH,E_LINES
L_TC3:
		MOV	CL,DL
		PUSH	DI
		REP	STOSB			;填充
		POP	DI
		ADD	DI,80
		CMP	CS:D_67,6
		JZ	L_TC4
		SUB	DI,160
L_TC4:
		DEC	DH
		JNZ	L_TC3
L_TC5:
		PUSH	DX
		PUSH	AX
		MOV	DX,3CEH
		MOV	AX,1
		OUT	DX,AX
		POP	AX
		POP	DX
		POP	DI

		PUSH	CS
		POP	ES
		RET
S_KHTC		ENDP
