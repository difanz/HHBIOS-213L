; PRNT and PRTH: one column of 24 dots in DH-DL-BL, top byte first.
; S_PUTDOT, in the driver, takes one finished byte in AL and may change AX.
; BP counts the printed columns; backgrounds and light print depend on it.

D_DOUBLE	DB	0,3,0CH,0FH,30H,33H,3CH,3FH	;每位重复二次
		DB	0C0H,0C3H,0CCH,0CFH,0F0H,0F3H,0FCH,0FFH

;子程序:打印一列 CH=横向放大倍数
S_COLUMN:
		PUSH	CX
L_COL1:
		INC	BP
		MOV	AX,WORD PTR CS:D_020D	;AL-功能字节1,AH-功能字节2
		TEST	AX,10FH 		;背景,轻打或反白?
		JNZ	L_COL3
L_COL2:
		MOV	AL,DH
		CALL	S_PUTDOT
		MOV	AL,DL
		CALL	S_PUTDOT
		MOV	AL,BL
		CALL	S_PUTDOT
		DEC	CH
		JNZ	L_COL1
		POP	CX
		RET
L_COL3:
		PUSH	BX
		PUSH	DX
		PUSH	AX
		AND	AX,7
		JZ	L_COL4
		PUSH	BP
		SHL	AX,1
		SHL	AX,1
		SHL	AX,1
		AND	BP,7			;取当前列末三位
		ADD	BP,AX
		MOV	AL,CS:D_0230-8[BP]	;背景图形字节
		POP	BP
		OR	DH,AL
		OR	DL,AL
		OR	BL,AL
L_COL4:
		POP	AX
		TEST	AH,1			;反白?
		JZ	L_COL5
		NOT	DX
		NOT	BL
L_COL5:
		TEST	AL,8			;轻打?
		JZ	L_COL6
		TEST	BP,1			;判奇数列?
		JZ	L_COL6
		XOR	DX,DX			;变空列
		MOV	BL,DL
L_COL6:
		MOV	AL,DH
		CALL	S_PUTDOT
		MOV	AL,DL
		CALL	S_PUTDOT
		MOV	AL,BL
		CALL	S_PUTDOT
		POP	DX
		POP	BX
		DEC	CH
		JNZ	L_COL1
		POP	CX
		RET

;子程序:输出CX个空列
S_SPACES:
		PUSH	BX
		PUSH	DX
		XOR	DX,DX
		MOV	BL,DL
L_SPC1:
		PUSH	CX
		MOV	CH,1
		CALL	S_COLUMN
		POP	CX
		LOOP	L_SPC1
		POP	DX
		POP	BX
		RET

;子程序:纵扩二倍: 一列的上半(D_0210为奇数)或下半扩成一列
S_TALL:
		PUSH	CX
		MOV	CL,4
		TEST	CS:D_0210,1
		JZ	L_TALL1
		MOV	AL,DL
		CALL	S_TALLH
		MOV	BL,AL
		MOV	AL,DH
		CALL	S_TALLL
		MOV	DL,AL
		MOV	AL,DH
		CALL	S_TALLH
		MOV	DH,AL
		POP	CX
		RET
L_TALL1:
		MOV	AL,DL
		CALL	S_TALLL
		MOV	DH,AL
		MOV	AL,BL
		CALL	S_TALLH
		MOV	DL,AL
		MOV	AL,BL
		CALL	S_TALLL
		MOV	BL,AL
		POP	CX
		RET
;AL的高(CL=4)或低半字节扩为一字节
S_TALLH:
		SHR	AL,CL
S_TALLL:
		AND	AL,0FH
		PUSH	BX
		MOV	BX,OFFSET D_DOUBLE
		DB	2EH			;CS:
		XLATB
		POP	BX
		RET
