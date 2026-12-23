; KINSOKU.INC
; PRNT和PRTH共用: 行首/行尾禁则处理.

D_WHZ		DW	0
D_WZF		DW	0
;子程序:处理行禁则
S_PB:
		RET				;=90H打开,=0C3H关闭
		DEC	D_ZJJ			;字间距计数-1
		MOV	DL,AL
		CMP	AL,0A1H 		;判汉字?
		JB	L_PB1
		MOV	DH,AL
		MOV	DL,D_021F		;汉字前字节
		MOV	D_WHZ,BX
		SHR	BX,1
		MOV	D_WZF,BX
		JMP	SHORT L_PB2
L_PB1:
		MOV	D_WZF,BX
		SHL	BX,1			;折汉字宽
		MOV	D_WHZ,BX
L_PB2:
		MOV	DI,OFFSET D_P		;下移存放区
		XOR	CX,CX			;    列数
		XOR	BP,BP
		CALL	S_FINDS
		CMP	D_P,0
		JNZ	L_PB3
		CALL	S_FINDW 		;查找行尾
L_PB3:
		MOV	AX,CX			;下移列数
		ADD	AX,D_0220
		SUB	AX,D_0209
		XOR	DX,DX
		DIV	D_ZJJ
		MOV	D_ZJA,AX		;字间距增量
		MOV	AX,D_ZJJ
		SUB	AX,DX
		MOV	D_ZJB,AX		;从此再+1
		MOV	AX,D_0220
		MOV	D_0209,AX
		RET
;子程序:行禁则处理 AL或AX-行尾,DI-下移存放区指针 返回:CX-下移列宽
						;BP=0:行首找到,>0行尾找到
S_FINDS:
		CMP	DL,0A1H 		;下行首字符为汉字?
		JAE	L_FS1
		MOV	SI,OFFSET D_LTOP1	;行首禁则字符
		CALL	S_FINDDL		;查
		JNB	L_FS3
		JMP	SHORT L_FS2		;找到
L_FS1:
		MOV	SI,OFFSET D_LTOP	;行首禁则符号
		CALL	S_FINDDX
		JNB	L_FS3
L_FS2:
		RET
L_FS3:						;行首找到------
		INC	BP
		MOV	SI,D_0205		;输入缓冲区指针
		MOV	DL,[SI-1]		;行尾字符
		CMP	DL,0A1H 		;判汉字?
		JB	L_FS4
		MOV	DX,[SI-2]		;行尾汉字
		MOV	BX,2
		SUB	D_0205,BX		;指针-2
		CALL	S_POR			;后移
		MOV	[DI],DX
		ADD	DI,2
		MOV	AX,D_WHZ
		JMP	SHORT L_FS5
L_FS4:
		MOV	BX,1
		DEC	D_0205			;指针-1
		CALL	S_POR
		MOV	[DI],DL
		INC	DI
		MOV	AX,D_WZF
L_FS5:
		ADD	CX,AX
		DEC	D_ZJJ
		CMP	BP,1
		JNZ	S_FINDS
		MOV	BYTE PTR [DI],0
		JMP	SHORT S_FINDS
S_FINDW:
		MOV	BP,-1
		CALL	S_POR
		MOV	SI,D_0205		;输入缓冲区指针
		MOV	DL,[SI-1]		;行尾字符
		CMP	DL,0A1H 		;判汉字?
		JAE	L_FW1
		MOV	SI,OFFSET D_LEND1	;行尾禁则字符
		CALL	S_FINDDL		;查
		JNB	L_FW2
L_FW0:						;行尾未找到----
		MOV	BYTE PTR [DI],0
		RET
L_FW1:
		MOV	DX,[SI-2]
		MOV	SI,OFFSET D_LEND	;行尾禁则符号
		CALL	S_FINDDX		;查
		JB	L_FW0
		SUB	D_0205,2		;指针-2
		MOV	[DI],DX
		ADD	DI,2
		MOV	AX,D_WHZ
		MOV	BX,2
		JMP	SHORT L_FW3
L_FW2:						;找到处理字符-
		DEC	D_0205			;指针-1
		MOV	[DI],DL
		INC	DI
		MOV	BX,1
		MOV	AX,D_WZF
L_FW3:
		ADD	CX,AX
		DEC	D_ZJJ
		JMP	SHORT S_FINDW

;子程序:下移字符区后移BX字节
S_POR:
		CMP	BP,1			;行首找到?
		JZ	L_PR3
		MOV	SI,OFFSET D_P
L_PR1:
		LODSB
		OR	AL,AL
		JNZ	L_PR1
		CMP	BP,-1
		JNZ	L_PR2
		DEC	SI
		MOV	DI,SI
		RET
L_PR2:
		DEC	SI
		MOV	AL,[SI]
		MOV	[BX+SI],AL
		CMP	SI,OFFSET D_P
		JNZ	L_PR2
L_PR3:
		MOV	DI,OFFSET D_P
		RET
;子程序:查找字符 SI-查找区,DL-待查字符
S_FINDDL:
		LODSB
		OR	AL,AL
		JZ	L_FIND1
		CMP	DL,AL
		JNZ	S_FINDDL
		CLC
		RET
;子程序:查找符号 SI-查找区,DL-待查符号
S_FINDDX:
		LODSW
		OR	AX,AX
		JZ	L_FIND1
		CMP	DX,AX
		JNZ	S_FINDDX
		CLC
		RET
L_FIND1:
		STC
		RET

D_LEND		DB	'“‘《',0,0            ;行尾
D_LEND1 	DB	'([',0
D_LTOP		DB	'”’》，。；、？！',0,0  ;行首
D_LTOP1 	DB	',;?!)]',0
