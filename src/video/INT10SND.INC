; INT10SND.INC
; INT10V和INT10K共用: 重显字符串,暂停,演奏音乐,模拟功能键.

;※重显字符串※--------------------------------------------------------------
;格式:CHR(14)+"*行,列,字符数,前景色,背景色]"
L_CX:
		CMP	AL,'*'
		JNZ	L_ZT
		CALL	S_Q			;取行号
		PUSH	AX
		CALL	S_Q0			;取列号
		POP	DX
		MOV	DH,DL
		MOV	DL,AL
		PUSH	DX
		CALL	S_Q0			;取串长
		PUSH	AX
		CALL	S_Q0			;取前景色
		PUSH	AX
		XOR	AL,AL
		CMP	BYTE PTR DS:[SI],','
		JNZ	L_CX1
		CALL	S_Q0			;取背景色
		MOV	CL,4
		SHL	AL,CL
L_CX1:
		POP	BX
		OR	BL,AL			;属性
		POP	CX			;串长
		POP	DX			;位置
		MOV	AX,1305H		;重显字符串
		CALL	INT10
		JMP	L_ST

;※暂停※--------------------------------------------------------------------
;格式:CHR(14)+".]"  (按回车键继续)
L_ZT:
		CMP	AL,'.'
		JNZ	L_TZ
		MOV	AX,0E07H
		CALL	INT10			;响铃
L_ZT1:
		XOR	AH,AH
		INT	16H
		CMP	AL,0DH			;回车
		JNZ	L_ZT1
L_ZT2:
		JMP	L_ST

;※停止或设置演奏次数※------------------------------------------------------
;格式:CHR(14)+"^次数]"  (若无次数则停止)
L_TZ:
		CMP	AL,'^'
		JNZ	L_PCT
		LODSB
		CMP	AL,'0'
		JNZ	L_TZ1
		MOV	AL,0FFH
		JMP	SHORT L_TZ2
L_TZ1:
		CMP	AL,'1'
		JB	L_TZ3
		CMP	AL,'9'
		JA	L_TZ3
		AND	AL,0FH
L_TZ2:
		MOV	D_N,AL
		JMP	SHORT L_ZT2
L_TZ3:
		CMP	YYC,0
		JNZ	L_TZ3
		MOV	D_NUM,0
		MOV	D_ADDR,OFFSET D_BUF3
		DEC	SI
		JMP	SHORT L_ZT2

;※演奏音乐※----------------------------------------------------------------
;格式:CHR[$](14)+"%功能符或音符]"
;其中:功能符为	T节拍	指定节拍(默认100,每分钟节拍数)
;		CDEFGAB 定调(开机为C调)
;		1234567 音名		0	休止符
;		#	升半音		B	降半音
;		Q	升八度		D	降八度
;		.	附点		-	延长音
;		_	八分音符	=	十六分音符
;	注:升将八度、升将半音在音名前，延长、附点、四八分音符在音名后
L_PCT:
		CMP	AL,'%'
		JZ	L_PCT10
		JMP	L_ST
L_PCT10:
		LODSB
L_PCT20:
		CMP	AL,'-'                  ;*延长音*
		JNZ	L_PCT30
		MOV	AX,JPI
L_PCT21:
		ADD	YC,AX
		JMP	SHORT L_PCT10
L_PCT30:
		CMP	AL,'.'
		JNZ	L_PCT40
		MOV	AX,YC
		SHR	AX,1
		JMP	SHORT L_PCT21
L_PCT40:
		CMP	AL,'_'                  ;*1/8音符*
		JNZ	L_PCT50
		SHR	YC,1
		JMP	SHORT L_PCT10
L_PCT50:
		CMP	AL,'='                  ;*1/16音符*
		JNZ	L_PCT60
		SHR	YC,1
		SHR	YC,1
		JMP	SHORT L_PCT10
L_PCT60:
		CMP	D_NUM,0
		JNZ	L_PCT60
		PUSH	AX
		CMP	D_FRE,-1
		JZ	L_PCT66
		MOV	DI,D_ADDR
		CMP	DI,OFFSET D_BUF3+1FAH
		JA	L_PCT61
		MOV	AX,D_FRE
		STOSW
		MOV	AX,YC
		STOSB
		MOV	D_ADDR,DI
L_PCT61:
		MOV	D_FRE,-1
L_PCT66:
		POP	AX
		CMP	AL,']'
		JNZ	L_PCT70
		DEC	SI
		MOV	DI,D_ADDR
		MOV	WORD PTR DS:[DI],-1
		MOV	D_ADDR,OFFSET D_BUF3
		MOV	AL,D_N
		MOV	D_NUM,AL
		JMP	L_ST
L_PCT70:
		CMP	AL,'t'                  ;*指定节拍*
		JNZ	L_PCT80
		CALL	S_Q			;取参数
IF E_VECTOR
		MOV	CX,AX
ENDIF
		MOV	AX,1092 		;每分钟频率
		CWD
		DIV	CX
		MOV	JPI,AX			;存节拍
		JMP	L_PCT10
L_PCT80:
		CMP	AL,'#'                  ;*升半音*
		JNZ	L_PCT90
		MOV	AL,1			;升半音
L_PCT82:
		CBW
		ADD	SJ,AX
		JMP	L_PCT10
L_PCT90:
		CMP	AL,'b'                  ;*降半音*
		JNZ	L_PCT100
		MOV	AL,0FFH 		;降半音(=-1)
		JMP	SHORT L_PCT82
L_PCT100:
		CMP	AL,'q'                  ;*升八度*
		JNZ	L_PCT110
		MOV	AL,12
		JMP	SHORT L_PCT82
L_PCT110:
		CMP	AL,'d'                  ;*降八度*
		JNZ	L_PCT120
		MOV	AL,0F4H 		;=-12
		JMP	SHORT L_PCT82
L_PCT120:
		CMP	AL,'A'                  ;*定调号*
		JB	L_PCT130
		CMP	AL,'G'                  ;*定调号*
		JA	L_PCT130
		SUB	AL,'C'
		JNB	L_PCT121
		ADD	AL,7
L_PCT121:
		CBW
		MOV	BX,AX
		MOV	AL,YJ[BX]
		ADD	AX,SJ
		ADD	AL,12			;C调为262
		MOV	DDH,AX			;存调号
L_PCT122:
		MOV	SJ,0			;清升降音
L_PCT123:
		JMP	L_PCT10
L_PCT130:
		CMP	AL,'0'
		JNZ	L_PCT140
		XOR	AX,AX
		JMP	SHORT L_PCT141
L_PCT140:
		CMP	AL,'1'                  ;*音符*
		JB	L_PCT123
		CMP	AL,'7'                  ;*音符*
		JA	L_PCT123
		SUB	AL,'1'
		CBW
		MOV	BX,AX
		MOV	AL,YJ[BX]		;取音阶
		ADD	AX,SJ			;加升降
		ADD	AX,DDH			;加定调
		MOV	BL,12
		DIV	BL
		MOV	CL,3
		SUB	CL,AL
		MOV	BL,AH
		XOR	BH,BH
		SHL	BX,1
		MOV	BX,FDATA[BX]
		SHR	BX,CL
		MOV	DX,14H
		MOV	AX,533H*896 MOD 10000H
		DIV	BX
L_PCT141:
		MOV	D_FRE,AX
		MOV	AX,JPI
		MOV	YC,AX			;清音长
		JMP	L_PCT122

D_FRE		DW	0
DDH		DW	0CH			;定调(FDATA的字偏移)
JPI		DW	11			;节拍
SJ		DW	0			;升、降音程
YC		DW	4			;音长
YJ		DB	0,2,4,5,7,9,11		;音阶
FDATA		DW	1046,1109,1175,1245,1319,1397
		DW	1480,1568,1661,1760,1865,1976

;※模拟功能键※--------------------------------------------------------------
;格式:CHR(14)+"A扩展ASCII码]"
L_A:
		CALL	S_Q			;取参数AX:功能键扩展ASC码
		MOV	AH,21H
		INT	16H			;模拟功能键
