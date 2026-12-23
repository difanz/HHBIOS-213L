; PAGESET.INC
; PRNT和PRTH共用: 设置排版参数的对话.

;----------------------------------------------------------------------------
L_SET:
		MOV	DX,OFFSET D_PBMSG	;'** 设  置  排  版  参  数 **'
		MOV	AH,9
		INT	21H
		XOR	BP,BP
		MOV	SI,OFFSET D_PBCS	;排版参数表
L_SET1:
		MOV	DI,OFFSET D_PBCSB
		MOV	CX,30
		MOV	AL,' '
		REP	STOSB			;清空
		MOV	AX,BP
		INC	AX
		OR	AL,30H
		MOV	D_PBCSB+3,AL		;序号
		MOV	DI,OFFSET D_PBCSB+9
		LODSW				;页长
		CALL	S_JS
		MOV	DI,OFFSET D_PBCSB+15
		LODSW				;页首
		CALL	S_JS
		MOV	DI,OFFSET D_PBCSB+21
		LODSW				;左空
		CALL	S_JS
		MOV	DI,OFFSET D_PBCSB+27
		LODSW				;行宽
		CALL	S_JS
		MOV	DX,OFFSET D_PBCSB
		MOV	AH,9			;显示
		INT	21H
		MOV	AX,12
		MUL	BP
		ADD	AX,OFFSET D_PBBZ	;备注
		MOV	BX,AX
		MOV	CX,12
L_SET2:
		MOV	DL,[BX]
		INC	BX
		MOV	AH,2			;显示
		INT	21H
		LOOP	L_SET2
		MOV	AX,0E0DH		;回车
		INT	10H
		MOV	AX,0E0AH		;换行
		INT	10H
		INC	BP
		CMP	BP,6
		JNZ	L_SET1
L_SET3:
		MOV	DX,OFFSET D_JRXH	;'请 键 入 序 号: $'
		MOV	AH,9
		INT	21H
L_SET4:
		XOR	AH,AH			;键入
		INT	16H
		CMP	AL,1BH			;ESC?
		JNZ	L_SET5
		JMP	L_SET10
L_SET5:
		CMP	AL,0DH			;回车
		JZ	L_SET
		CMP	AL,'1'                  ;判1~6
		JB	L_SET4
		CMP	AL,'6'
		JA	L_SET4
		MOV	DL,AL
		MOV	AH,2			;显示序号
		INT	21H
		DEC	AX
		AND	AL,0FH
		PUSH	AX
		MOV	AH,8
		MUL	AH
		ADD	AX,OFFSET D_PBCS
		MOV	DI,AX			;参数写入地址
		POP	AX
		MOV	AH,12
		MUL	AH
		ADD	AX,OFFSET D_PBBZ
		MOV	BP,AX			;备注写入地址

		MOV	DX,OFFSET D_YC		;'页长(单位：点): $'
		MOV	AH,9
		INT	21H
		CALL	S_INPUT 		;键入
		JB	L_SET6A
		MOV	[DI],AX 		;写入
L_SET6A:
		ADD	DI,2
		MOV	DX,OFFSET D_YS		;'页首(单位：点): $'
		MOV	AH,9
		INT	21H
		CALL	S_INPUT 		;键入
		JB	L_SET6
		MOV	[DI],AX 		;写入
L_SET6:
		ADD	DI,2
		MOV	DX,OFFSET D_ZK		;'左空(单位：点): $'
		MOV	AH,9
		INT	21H
		CALL	S_INPUT 		;键入
		JB	L_SET7
		MOV	[DI],AX 		;写入
L_SET7:
		ADD	DI,2
		MOV	DX,OFFSET D_HK		;'行宽(单位：点): $'
		MOV	AH,9
		INT	21H
		CALL	S_INPUT 		;键入
		JB	L_SET8
		MOV	[DI],AX 		;写入
L_SET8:
		MOV	DX,OFFSET D_BZ		;'备注(12个字符): $'
		MOV	AH,9
		INT	21H
		MOV	DX,OFFSET D_INPUT	;键入缓冲区
		MOV	SI,DX
		MOV	WORD PTR [SI],13	;限制12个字符
		MOV	AH,0AH			;键入
		INT	21H
		INC	SI
		LODSB
		OR	AL,AL			;判无键入?
		JZ	L_SET9
		CBW
		MOV	CX,AX
		MOV	DI,BP
		REP	MOVSB			;传送
		MOV	CX,12
		SUB	CX,AX
		JZ	L_SET9			;是否12?
		MOV	AL,' '
		REP	STOSB			;补空格
L_SET9:
		JMP	L_SET3
L_SET10:
		MOV	DX,OFFSET D_CP		;'1-存盘并写入内存, 2-仅存盘: '
		MOV	AH,9
		INT	21H
		XOR	AH,AH			;键入
		INT	16H
		CMP	AL,'1'                  ;判1(写入排版参数?
		JNZ	L_SET11
		MOV	AX,3517H		;取INT17段
		INT	21H
		MOV	SI,OFFSET D_PBCS
		MOV	DI,SI
		MOV	CX,6*4
		REP	MOVSW			;传送排版参数
		JMP	SHORT L_SET12
L_SET11:
		CMP	AL,'2'                  ;判2(存盘)?
		JNZ	L_SET15
L_SET12:
		MOV	DS,DS:[2CH]		;环境变量段
		XOR	SI,SI
		XOR	AX,AX
L_SET13:
		CMP	DS:[SI],AX		;查找环境区尾?
		JZ	L_SET14
		INC	SI
		JMP	SHORT L_SET13
L_SET14:
		ADD	SI,4
		MOV	DX,SI			;调出文件名(带路径)
		MOV	CX,20H
		MOV	AH,3CH			;重建文件
		INT	21H
		MOV	BX,AX
		PUSH	CS
		POP	DS
		MOV	DX,100H
		MOV	CX,OFFSET D_END-100H
		MOV	AH,40H			;写入
		INT	21H
		MOV	AH,3EH			;关闭
		INT	21H
L_SET15:
		INT	20H

S_JS		PROC	NEAR
		MOV	CX,10
L_JS1:
		XOR	DX,DX
		DIV	CX
		OR	DL,30H
		MOV	[DI],DL
		DEC	DI
		OR	AX,AX
		JNZ	L_JS1
		RET
S_JS		ENDP

;子程序:键入数字 返回BX
S_INPUT 	PROC	NEAR
		MOV	SI,OFFSET D_INPUT	;键入缓冲区
		XOR	BX,BX
L_IN1:
		XOR	AH,AH			;键入
		INT	16H
		CMP	AL,0DH			;回车?
		JZ	L_IN6
		CMP	AL,1BH			;<ESC>
		JZ	L_IN9
		CMP	AL,8			;退格?
		JNZ	L_IN5
		CMP	SI,OFFSET D_INPUT	;指针在区首?
		JA	L_IN3
		MOV	AX,0E07H
		INT	10H
		JMP	SHORT L_IN1
L_IN3:
		DEC	SI			;位置-1
L_IN4:
		MOV	AH,0EH			;退格
		INT	10H
		CMP	AL,8			;退格?
		JNZ	L_IN1
		MOV	CX,1
		MOV	AX,0A20H		;显示空格
		INT	10H
		JMP	SHORT L_IN1
L_IN5:
		CMP	AL,'0'                  ;判数字?
		JB	L_IN1
		CMP	AL,'9'
		JA	L_IN1
		MOV	[SI],AL 		;写入
		INC	SI
		JMP	SHORT L_IN4
L_IN6:
		CMP	SI,OFFSET D_INPUT
		JZ	L_IN9
		MOV	BYTE PTR [SI],0
		MOV	SI,OFFSET D_INPUT	;键入区首
L_IN7:
		LODSB				;取
		OR	AL,AL
		JZ	L_IN8
		AND	AL,0FH
		CBW
		PUSH	AX
		MOV	AX,10
		MUL	BX
		MOV	BX,AX
		POP	AX
		ADD	BX,AX
		JMP	SHORT L_IN7
L_IN8:
		MOV	AX,BX
		CLC
		RET
L_IN9:
		STC
		RET
S_INPUT 	ENDP
