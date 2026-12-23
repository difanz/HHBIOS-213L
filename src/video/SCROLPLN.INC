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
		MOV	ES,D_B800
		MOV	DS,D_B800
		SUB	SI,OFFSET D_XPQ
		SUB	DI,OFFSET D_XPQ
		MOV	CL,AL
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
		MOV	ES,D_B800		;写屏区段
		SUB	DI,OFFSET D_XPQ
		MOV	CL,DL
		REP	STOSW			;写屏区填充
L_TC1A:
		MOV	ES,D_A000		;显示缓冲区段
		MOV	DI,D_DI 		;本行首在显示缓冲区地址
		MOV	DH,E_LINES
L_TC2:
		PUSH	DI
		XOR	AL,AL
		MOV	CL,DL
		REP	STOSB			;清一行
		POP	DI

		MOV	CL,DL
		PUSH	DX
		PUSH	AX
		MOV	DX,3C4H
		MOV	AH,BH
		MOV	AL,2
		OUT	DX,AX			;置填充属性
		PUSH	DI
		MOV	AL,0FFH
		REP	STOSB			;填充
		POP	DI
		CMP	CS:D_67,6
		JZ	L_TC3
		SUB	DI,80
		JMP	SHORT L_TC4
L_TC3:
		ADD	DI,80
L_TC4:
		MOV	AX,0F02H
		OUT	DX,AX			;置四个位面
		POP	AX
		POP	DX
		DEC	DH
		JNZ	L_TC2
		POP	DI

		PUSH	CS
		POP	ES
		RET
S_KHTC		ENDP
