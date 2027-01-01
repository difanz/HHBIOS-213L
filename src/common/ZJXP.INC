;	ZJXP.INC 处理直接写屏模块
;	1995.1.12, 1.18, 2.16
;	1996.1.19

        INCLUDE TEXTGEOM.INC

D_ZBFS		DB	3		;=0纯西文方式,=1不处理制表符
					;=2处理部分制表符,=3处理全部制表符
D_NUM		DB	0		;字符闪烁计数

D_LASTMODE		DB	0FFH
D_LASTHZ		DB	0
D_COL		DB	0
D_ROW		DB	0
D_PAIR		DB	0
; What one refresh can leave for the next. S_XR used to classify every cell
; and repaint the rest of a row after any change; both answers depend only on
; nearby rows and on the cell itself, so unchanged ones are kept.
D_XRALL		DB	1		;=1 所有行都需处理
D_XRFAR		DB	0		;=1 有制表符依赖三行以外的内容
	IFNDEF XR_CUSTOM
XR_MAP		EQU	1		;VESA.COM 不记每字状态
XR_MARKS	EQU	25+2
	ELSE
XR_MARKS	EQU	50+2
	ENDIF
D_ROWD		DB	XR_MARKS DUP(0)	;行标志(首尾各多一行):
					;位0=本次需处理,位1=下次需处理
D_SXCH		DB	0,0			;=1 竖向扫描写入了转换码: 全页,本列
D_SXCOL 	EQU	80H			;81字节,=1该列需竖向扫描. 驻留后命令行区空闲
	IFDEF XR_MAP
D_SAME		DB	0		;位0=本字未变,位1=右边字未变
D_XRMAP		DB	501 DUP(0)	;每字2位: 0=单字节,1=汉字前,2=汉字后
					;        3=不明
	ELSE
D_FIRSTCOL	DB	0
	ENDIF
	INCLUDE frame.inc

;子程序:处理直接写屏
S_XR		PROC	NEAR
        ; A policy change also invalidates unchanged source cells.
		MOV	AL,CS:D_ZBFS
		CMP	AL,CS:D_LASTMODE
		JNZ	L_XRPOL
		MOV	AL,BYTE PTR CS:K_HZ1
		CMP	AL,CS:D_LASTHZ
		JZ	L_XRSCAN
L_XRPOL:
		PUSH	CS
		POP	ES
		MOV	DI,OFFSET D_XPQ
		MOV	CX,XR_CELLS
		XOR	SI,SI
L_XRINV:
		LODSW
		NOT	AX
		STOSW
		LOOP	L_XRINV
L_XRSCAN:
		MOV	AL,CS:D_ZBFS
		MOV	CS:D_LASTMODE,AL
		MOV	AL,BYTE PTR CS:K_HZ1
		MOV	CS:D_LASTHZ,AL
		CALL	S_XRNEW
		CMP	CS:D_ZBFS,1		;=1不处理制表符
		JBE	L_XR10

		MOV	AH,1
		CALL	S_XRMARK		;找出需处理的行
		CMP	CS:D_ZBFS,2		;=2处理部分制表符
		JZ	L_XR1
		CALL	S_SXSM			;竖向扫描
		CMP	CS:D_SXCH,0
		JZ	L_XR1
		MOV	AH,3			;新转换码也算改变,下次再查一遍
		CALL	S_XRMARK
L_XR1:
		MOV	CS:D_ROW,0
		XOR	SI,SI
L_XRTOP:				;行首: 上下三行都没变则跳过
		MOV	BL,CS:D_ROW
		XOR	BH,BH
		MOV	AL,CS:D_ROWD[BX]
		OR	AL,CS:D_ROWD[BX+1]
		OR	AL,CS:D_ROWD[BX+2]
		MOV	CX,80
		TEST	AL,1
		JNZ	L_XR2
		ADD	SI,160
		JMP	SHORT L_XRNXT
L_XR2:
		LODSW				;取字符
		CMP	AL,0B0H 		;判西文制表符
		JB	L_XR9
		CMP	AL,0E0H
		JB	L_XRONE
L_XR9:
		LOOP	L_XR2			;处理下一个字符
L_XRNXT:
		INC	CS:D_ROW
		MOV	AL,CS:D_ROW
		CMP	AL,XR_LASTROW
		JBE	L_XRTOP
		JMP	L_XR10
L_XRONE:
		; A lone byte inside Chinese text, the usual case: no alias
		; beside it, so S_QTZF has no rule for it, and no vertical bar
		; above or below, so it is no corner. Skip both.
		CMP	AL,0B3H
		JB	L_XRFULL
		CMP	AL,0DAH
		JA	L_XRFULL
		CMP	AL,0C4H 		;横线的角在左右两边
		JZ	L_XRFULL
		CMP	AL,0CDH
		JZ	L_XRFULL
		CMP	CS:D_ZBFS,3
		JNZ	L_XRFULL
		MOV	BL,CS:D_ROW		;首行末行没有上下行
		OR	BL,BL
		JZ	L_XRFULL
		CMP	BL,XR_LASTROW
		JE	L_XRFULL
		MOV	BL,[SI]
		CMP	BL,0A0H
		JBE	L_XRFULL
		CMP	BL,AL			;可能连续多个
		JZ	L_XRFULL
		CMP	BL,0C4H 		;可能是目录树
		JZ	L_XRFULL
		CMP	BYTE PTR [SI-4],0A0H
		JBE	L_XRFULL
		MOV	BL,[SI-80*2-2]
		CMP	BL,0A0H
		JBE	L_XRFULL
		CMP	BL,0B3H
		JZ	L_XRFULL
		CMP	BL,0BAH
		JZ	L_XRFULL
		MOV	BL,[SI+80*2-2]
		CMP	BL,0A0H
		JBE	L_XRFULL
		CMP	BL,0B3H
		JZ	L_XRFULL
		CMP	BL,0BAH
		JNZ	L_XR9
L_XRFULL:
	IFDEF XR_CUSTOM
		CALL	S_CUSTOM
		JNZ	L_XR9
	ENDIF
		PUSH	SI			;西文制表符处理
		PUSH	CX
		MOV	BL,80
		SUB	BL,CL
		MOV	CS:D_COL,BL
		CMP	BL,79
		JE	L_XR5
		CMP	AL,[SI]
		JNZ	L_XR5			;1个
		XOR	CX,CX			;			1.19
		MOV	DI,SI
L_XR3:
		INC	CX
		MOV	BL,CS:D_COL
		ADD	BL,CL
		CMP	BL,80
		JAE	L_XR3A
		CMP	AL,[DI] 		;字符相同?
		JNZ	L_XR3A
		ADD	DI,2
		JMP	SHORT L_XR3
L_XR3A:
		CMP	CX,4			;4个以上是西文制表符
		JAE	L_XR4
		CMP	CX,1			;1个
		JZ	L_XR5
		CMP	AL,0DFH 		;专为FOXPRO设 2-3个0DFH
		JZ	L_XR4
		CMP	CX,2			;2个
		JZ	L_XR5
		CMP	AL,0C4H 		;三个一样
		JZ	L_XR4
		CMP	AL,0CDH 		;双横
		JNZ	L_XR5			;			1.18
L_XR4:
		CALL	S_LXZF			;转换码写入B800
		JMP	SHORT L_XR8
L_XR5:
		CMP	CS:D_ZBFS,3
		JNE	L_XRPROP
		PUSH	ES
		PUSH	BX
		PUSH	DX
		PUSH	DS
		POP	ES
		MOV	BX,SI
		SUB	BX,2
		MOV	DL,CS:D_COL
		MOV	DH,CS:D_ROW
		CALL	S_CORNER
		POP	DX
		POP	BX
		POP	ES
		JNZ	L_XRPROP
        ; Half-block bevels have no lossless legacy alias. Keep their bytes.
        CMP AL,0DBH
        JAE L_XR8
		MOV	CX,1
		CALL	S_ZJZF
		JMP	SHORT L_XR8
L_XRPROP:
		CALL	S_QTZF			;处理制表符
L_XR8:
		POP	CX
		POP	SI
		JMP	L_XR9
L_XR10:
	IFDEF ZM_KEEP
		MOV	CS:D_ZMKEEP,1
	ENDIF
		MOV	CX,XR_CELLS		;虚屏区长度
		PUSH	CS
		POP	ES
		MOV	DI,OFFSET D_XPQ
		XOR	SI,SI
L_XR11:
		REPE	CMPSW			;比较两个区
		JZ	L_XR12
		PUSH	DS
		PUSH	ES
		PUSH	CX
		PUSH	SI
		PUSH	DI
		SUB	SI,2
		MOV	AX,SI			;指向不同的第一个字符
		SHR	AX,1
		MOV	DL,80
		DIV	DL			;每行字符数
		XCHG	AH,AL
		MOV	DX,AX			;当前字符位置
		CALL	S_XRROW
		POP	DI
		POP	SI
		POP	CX
		POP	ES
		POP	DS
		OR	CX,CX
		JNZ	L_XR11			;没完,继续
L_XR12:
	IFDEF ZM_KEEP
		CALL	S_ZMEND
	ENDIF
		RET
S_XR		ENDP

;子程序:开始一次刷新 ES=CS
S_XRNEW 	PROC	NEAR
		XOR	BX,BX
L_XRN1:
		SHR	CS:D_ROWD[BX],1 	;"下次"变为"本次"
		INC	BX
		CMP	BL,XR_MARKS
		JB	L_XRN1
		XOR	AL,AL
		XCHG	AL,CS:D_XRALL
		OR	AL,AL
		JZ	L_XRN2
	IFDEF XR_MAP
		MOV	DI,OFFSET D_XRMAP
		MOV	CX,250
		MOV	AX,-1
		REP	STOSW
	ENDIF
		JMP	SHORT L_XRN3
L_XRN2:
		CMP	CS:D_XRFAR,0
		JZ	L_XRN5
L_XRN3:
		MOV	CS:D_XRFAR,0		;由本次处理重新判定
L_XRN4:
		DEC	BX
		OR	CS:D_ROWD[BX],1
		OR	BX,BX
		JNZ	L_XRN4
L_XRN5:
		RET
S_XRNEW 	ENDP

;子程序:标出与虚屏区不同的行 DS=写屏区段, 出口ES=CS
; AH = bits to set. Runs again after S_SXSM if that wrote aliases.
S_XRMARK	PROC	NEAR
		PUSH	CS
		POP	ES			; S_ZJZF may have changed it
		XOR	SI,SI
		MOV	DI,OFFSET D_XPQ
		MOV	BX,1
L_XRR1:
		MOV	CX,80
		REPE	CMPSW
		JZ	L_XRR2
		OR	CS:D_ROWD[BX],AH
		SHL	CX,1
		ADD	SI,CX
		ADD	DI,CX
L_XRR2:
		INC	BX
		CMP	BX,XR_ROWS
		JBE	L_XRR1
		RET
S_XRMARK	ENDP

	IFDEF XR_MAP

;子程序:记下位置DX将显示单字节(S_XRONE)或汉字(S_XRPAIR)
; ZF=1: the same words were last painted there in the same way.
S_XRPAIR	PROC	NEAR
		PUSH	AX
		MOV	AX,0F09H		;屏蔽,状态
		JMP	SHORT L_XRSEEN
S_XRONE:
		PUSH	AX
		MOV	AX,300H
L_XRSEEN:
		PUSH	BX
		PUSH	CX
		PUSH	DX
		PUSH	AX
		MOV	AL,20			;每行字节数
		MUL	DH
		MOV	CL,DL
		AND	CL,3
		SHL	CL,1
		XOR	DH,DH
		SHR	DX,1
		SHR	DX,1
		ADD	AX,DX
		MOV	BX,AX
		POP	DX			;DH=屏蔽,DL=状态
		MOV	AX,WORD PTR CS:D_XRMAP[BX]
		ROR	AX,CL
		MOV	CH,AL
		AND	CH,DH
		NOT	DH
		AND	AL,DH
		OR	AL,DL
		ROL	AX,CL
		MOV	WORD PTR CS:D_XRMAP[BX],AX
		XOR	CH,DL			;原状态相同?
		MOV	AL,CS:D_SAME
		XOR	AL,3
		OR	DL,DL
		JNZ	L_XRSEEN1
		AND	AL,1			;单字节不看右边字
L_XRSEEN1:
		OR	AL,CH
		POP	DX
		POP	CX
		POP	BX
		POP	AX
		RET
S_XRPAIR	ENDP

; Called on every INT 10 this driver handles, AX as the caller passed it.
; Text or pixels may change behind the refresh. Functions that only query,
; move the cursor or type on the prompt line do not count.
S_XRTOUCH	PROC	NEAR
		CMP	CS:D_XRALL,0
		JNZ	L_XRT3
		PUSH	AX
		PUSH	CX
		MOV	CX,8731H		;AH=14H: AL=0,4,5,8-10,15
		CMP	AH,14H
		JZ	L_XRT1
		MOV	AL,AH
		MOV	CX,1EE1H		;AH=0,5-7,9-0CH
		TEST	AL,10H
		JZ	L_XRT0
		MOV	CX,0FF0AH		;AH=11H,13H,18H以上
L_XRT0:
		AND	AL,0FH
L_XRT1:
		CMP	AL,0FH
		JA	L_XRT2
		XCHG	AX,CX
		SHR	AX,CL
		TEST	AL,1
		JZ	L_XRT2
		MOV	CS:D_XRALL,1
L_XRT2:
		POP	CX
		POP	AX
L_XRT3:
		RET
S_XRTOUCH	ENDP
	ENDIF

; Redraw a changed row so a byte edit can repair the rest of a DBCS run.
; DS:SI is the changed word, DX its position; ES is the shadow segment.
S_XRROW		PROC	NEAR
	IFNDEF XR_MAP
        MOV CS:D_FIRSTCOL,DL
	ENDIF
		XOR	AH,AH
		MOV	AL,DL
		SHL	AX,1
		SUB	SI,AX
		MOV	DI,SI
		ADD	DI,OFFSET D_XPQ
		XOR	DL,DL
		MOV	CS:D_PAIR,0
		MOV	CX,80
L_XRROW:
		LODSW
        ; An unchanged single-byte cell cannot change DBCS alignment.
        ; Keep walking the row, but avoid fetching and painting its glyph.
        CMP AL,0A0H
        JA L_XRPAINT
        CMP AX,ES:[DI]
        JNE L_XRPAINT
        MOV CS:D_PAIR,0
        ADD DI,2
        JMP SHORT L_XRNEXT
L_XRPAINT:
		; The lead drew both halves only after checking this trail byte.
		CMP	CS:D_PAIR,0
		JZ	L_XRPAINT1
		CMP	AL,0A0H
		JBE	L_XRPAINT1
		MOV	CS:D_PAIR,0
		STOSW
		JMP	SHORT L_XRNEXT
L_XRPAINT1:
	IFDEF XR_MAP
		PUSH	CX
		XOR	BL,BL
		CMP	AX,ES:[DI]
		JNE	L_XRDIFF
		INC	BL
L_XRDIFF:
		CMP	DL,79			;行尾无右边字
		JAE	L_XRDIFF1
		MOV	CX,[SI]
		CMP	CX,ES:[DI+2]
		JNE	L_XRDIFF1
		OR	BL,2
L_XRDIFF1:
		POP	CX
		MOV	CS:D_SAME,BL
	ENDIF
		STOSW
		PUSH	DS
		PUSH	ES
		PUSH	SI
		PUSH	DI
		PUSH	CX
		PUSH	DX
		MOV	CX,AX
		CALL	S_XRXS
		POP	DX
		POP	CX
		POP	DI
		POP	SI
		POP	ES
		POP	DS
L_XRNEXT:
		INC	DL
		LOOP	L_XRROW
		RET
S_XRROW		ENDP

D_ZBFB		DB	80H, 81H, 82H, 14H, 83H, 84H, 85H,0B7H
	;0B0H-0B7H
		DB     0B8H, 86H, 15H, 87H, 88H,0BDH,0BEH, 89H
	;0B8H-0BFH
		DB	8AH, 8BH, 8CH, 8DH, 12H, 8EH, 8FH, 90H
	;0C0H-0C7H
		DB	91H, 92H, 93H, 94H, 95H, 13H, 96H, 97H
	;0C8H-0CFH
		DB	98H, 99H, 9AH,0D3H,0D4H,0D5H,0D6H, 9BH
	;0D0H-0D7H
		DB	9CH, 9DH, 9EH, 82H, 9FH, 82H, 82H,0A0H
	;0D8H-0DFH

S_ZBF		PROC	NEAR
		MOV	BL,AL
		XOR	BH,BH
		MOV	BL,CS:D_ZBFB[BX-0B0H]
		RET
S_ZBF		ENDP

;子程序:处理制表符
S_QTZF		PROC	NEAR
		CMP	CS:D_ZBFS,2		;处理部分制表符
		JNZ	L_QT1
		RET
L_QT1:
		CMP	AL,0B2H 		;0B0H 0B1H 0B2H			1.16
		JBE	L_QT11
		CMP	AL,0DBH 		;0DBH 0DFH 0DCH
		JB	L_QT3
L_QT11:
		CALL	S_ZBF			;取转换码
		CMP	CS:D_COL,79
		JAE	L_QT13
		MOV	DL,[SI] 		;右边字符		1.16
		CMP	AL,DL
		JZ	L_QT12
		CMP	DL,BL			;判已是制表符?
		JNZ	L_QT13
L_QT12:
		CMP	CS:D_COL,0
		JE	L_QT13
		MOV	DL,[SI-4]		;左边字符		1.16
		CMP	DL,BL			;判已是制表符?
		JZ	L_QT14
		CMP	AL,DL
		JNZ	L_QT13
		CMP	CS:D_COL,78
		JAE	L_QT14
		CMP	BYTE PTR [SI+2],0A0H	;右边第二字符为汉字?	1.19
		JBE	L_QT14
L_QT13:
		RET
L_QT14:
		JMP	L_QT9
L_QT3:
		; Every rule below needs a neighbor that is already an alias.
		; Inside Chinese text there is none. In the first and the last
		; row some of these neighbors do not exist.
		MOV	DH,CS:D_ROW
		OR	DH,DH
		JZ	L_QT31
		CMP	DH,XR_LASTROW
		JE	L_QT31
		MOV	BL,0A0H
		CMP	[SI-4],BL
		JBE	L_QT31
		CMP	[SI],BL
		JBE	L_QT31
		CMP	[SI-80*2-2],BL
		JBE	L_QT31
		CMP	[SI+80*2-2],BL
		JBE	L_QT31
		RET
L_QT31:
		MOV	BL,AL
		XOR	BH,BH
		MOV	DL,CS:D_ZBF[BX-0B3H]	;取属性
		XOR	BP,BP
		CMP	CS:D_COL,0
		JE	L_QT4
		TEST	DL,30H			;判左边?
		JZ	L_QT4
		MOV	CH,DL
		AND	CH,30H			;左边
		MOV	CL,4
		SHR	CH,CL
		MOV	BL,[SI-4]		;左边字符
	;	CMP	BL,11H			;左三角
	;	JZ	L_QT3A
		CALL	S_QSX			;取属性
		JC	L_QT4
		AND	DH,3			;右边
		CMP	CH,DH			;判?
		JNZ	L_QT4
		CMP	BL,0A0H 		;判制表符?
		JA	L_QT4
L_QT3A: 	CALL	L_QT9			;写入
		INC	BP
L_QT4:
		CMP	CS:D_ROW,0
		JE	L_QT5
		TEST	DL,0CH			;判上边?
		JZ	L_QT5
		MOV	CH,DL
		AND	CH,0CH
		MOV	CL,4
		SHL	CH,CL
		MOV	BL,[SI-80*2-2]		;上边字符
	;	CMP	BL,1EH			;上三角
	;	JZ	L_QT4A
		CALL	S_QSX			;取属性
		JC	L_QT5
		AND	DH,0C0H 		;下边
		CMP	CH,DH			;判?
		JNZ	L_QT5
		CMP	BL,0A0H 		;判制表符?
		JBE	L_QT44
		OR	BP,BP			;判已写入制表符?
		JZ	L_QT5
		PUSH	SI
		PUSH	AX
		SUB	SI,80*2
		MOV	AL,BL
		CALL	L_QT9			;上边写入
		POP	AX
		POP	SI
		JMP	SHORT L_QT5
L_QT44:
		OR	BP,BP
		JNZ	L_QT5
L_QT4A:
		CALL	L_QT9			;写入
		INC	BP
L_QT5:
		CMP	CS:D_COL,79
		JE	L_QT6
		TEST	DL,3			;判右边?
		JZ	L_QT6
		MOV	CH,DL
		AND	CH,3
		MOV	CL,4
		SHL	CH,CL
		MOV	BL,[SI] 		;右边字符
	;	CMP	BL,10H			;右三角
	;	JZ	L_QT5A
		CALL	S_QSX			;取属性
		JC	L_QT6
		AND	DH,30H			;左边
		CMP	CH,DH			;判?
		JNZ	L_QT6
		CMP	BL,0A0H 		;判制表符?
		JA	L_QT6
		OR	BP,BP
		JNZ	L_QT6
L_QT5A:
		CALL	L_QT9			;写入
		INC	BP
L_QT6:
		PUSH	AX
		MOV	AH,XR_LASTROW
		CMP	CS:D_ROW,AH
		POP	AX
		JE	L_QT7
		TEST	DL,0C0H 		;判下边?
		JZ	L_QT7
		MOV	CH,DL
		AND	CH,0C0H
		MOV	CL,4
		SHR	CH,CL
		MOV	BL,[SI+80*2-2]		;下边字符
	;	CMP	BL,1FH			;下三角
	;	JZ	L_QT9
		CMP	BL,0A0H
		JA	L_QT7
		CALL	S_QSX			;取属性
		JC	L_QT7
		AND	DH,0CH			;上边
		CMP	CH,DH			;判?
		JZ	L_QT8
L_QT7:
		RET
L_QT8:
		OR	BP,BP
		JNZ	L_QT7
L_QT9:
		MOV	CX,1
;子程序:制表符转换码写入B800
S_ZJZF:
        IFDEF XR_CUSTOM
        CALL S_CUSTOM
        JNZ L_ZJ8
        ENDIF
		CMP	CX,4
		JB	L_ZJ0
		MOV	BL,AL			;四个以上相同
		CALL	S_QSX			;取属性
		JB	L_ZJ0
		AND	DH,33H			;取左右位
		CMP	DH,11H			;左右细线?
		JZ	L_ZJ0
		CMP	DH,22H			;左右粗线?
		JZ	L_ZJ0
		RET
L_ZJ0:
		CALL	S_ZBF			;取转换码
		MOV	AL,BL
		PUSH	BX			;改动可在本行或上一行(L_QT4)
		MOV	BL,CS:D_ROW
		XOR	BH,BH
		OR	WORD PTR CS:D_ROWD[BX],303H
		POP	BX
		MOV	ES,CS:D_B800		;B800区段
		MOV	DI,SI
		SUB	DI,2
L_ZJ7:
		STOSB				;写入字符
		INC	DI
		LOOP	L_ZJ7
L_ZJ8:
		RET
S_QTZF		ENDP

;子程序:三个以上制表符向左查询
S_LXZF		PROC	NEAR
		PUSH	CX
		CMP	CS:D_COL,0
		JE	L_LX1
		MOV	BL,[SI-4]		;左边字符
		CMP	BL,0A0H 		;判汉字?
		JBE	L_LX1
		CALL	S_QSX			;取属性
		JB	L_LX1
		AND	DH,3

		MOV	BL,AL
		XOR	BH,BH
		MOV	DL,CS:D_ZBF[BX-0B3H]	;取属性
		AND	DL,30H
		MOV	CL,4
		SHR	DL,CL

		CMP	DL,DH			;判?
		JNZ	L_LX1
		PUSH	AX
		PUSH	SI
		SUB	SI,2
		MOV	AL,[SI-2]		;左边字符
		CALL	L_QT9			;写入
		POP	SI
		POP	AX
L_LX1:
		POP	CX
		JMP	S_ZJZF
S_LXZF		ENDP

;子程序:取制表符BL属性->DH
S_QSX		PROC	NEAR
		; In Chinese text most neighbors are high bytes: decide them first.
		CMP	BL,0A0H
		JBE	L_QSX1
		CMP	BL,0B3H 		;判制表符?
		JB	L_QSX5			;CF=1
		CMP	BL,0DAH
		JA	L_QSX4
		PUSH	BX
L_QSX3:
		XOR	BH,BH			;CF=0
		MOV	DH,CS:D_ZBF[BX-0B3H]
		POP	BX
		RET
L_QSX1:
		CMP	BL,20H
		JB	L_QSX11
		CMP	BL,7FH
		JB	L_QSX5			;ASCII字符
L_QSX11:
		PUSH	BX			;汉字内码
		MOV	DH,BL
		XOR	BX,BX
L_QSX2:
		CMP	DH,CS:D_ZBFB[BX]
		JZ	L_QSX21
		INC	BX
		CMP	BL,48
		JB	L_QSX2
		POP	BX
L_QSX4:
		STC
L_QSX5:
		RET
L_QSX21:
		ADD	BL,0B0H
		CMP	BL,0B3H
		JB	L_QSX22
		CMP	BL,0DAH
		JBE	L_QSX3
L_QSX22:
		POP	BX
		JMP	SHORT L_QSX4
S_QSX		ENDP

;西文制表符属性字节
;	位67-下, 45-左, 23-上, 01-右
;	两位=01单线, =10双线
D_ZBF		DB	01000100B,01010100B,01100100B,10011000B
	;		0B3H  0B4H  0B5H  0B6H
		DB	10010000B,01100000B,10101000B,10001000B
	;		0B7H  0B8H  0B9H  0BAH
		DB	10100000B,00101000B,00011000B,00100100B
	;		0BBH  0BCH  0BDH  0BEH
		DB	01010000B,00000101B,00010101B,01010001B
	;		0BFH  0C0H  0C1H  0C2H
		DB	01000101B,00010001B,01010101B,01000110B
	;		0C3H  0C4H  0C5H  0C6H
		DB	10001001B,00001010B,10000010B,00101010B
	;		0C7H  0C8H  0C9H  0CAH
		DB	10100010B,10001010B,00100010B,10101010B
	;		0CBH  0CCH  0CDH  0CEH
		DB	00100110B,00011001B,01100010B,10010001B
	;		0CFH  0D0H  0D1H  0D2H
		DB	00001001B,00000110B,01000010B,10000001B
	;		0D3H  0D4H  0D5H  0D6H
		DB	10011001B,01100110B,00010100B,01000001B
	;		0D7H  0D8H  0D9H  0DAH

        extrn syscall TextHasHorizontalJoin:near

; DS:SI = candidate endpoint, D_COL = its column. ZF=1 confirms a frame
; connection. S_QSX supplies the existing CP437 stroke-property table.
S_RAILEND proc near
    push es
    push ds
    pop es
    save_c_regs
    mov bl,es:[si]
    call S_QSX
    jc rail_end_no
    mov cl,dh
    xor ch,ch
    mov bx,si
    xor dx,dx
    mov dl,cs:D_COL
    call TextHasHorizontalJoin
    cmp ax,1
    jmp short rail_end_done
rail_end_no:
    xor ax,ax
    cmp ax,1
rail_end_done:
    restore_c_regs
    pop es
    ret
S_RAILEND endp

;子程序:竖向扫描
; A column can only have a new answer if it has a bar in or next to a changed
; row: an anchor touches the end of the bar. Other columns keep the answer of
; the last refresh. A conversion can also give the next column a new neighbor.
S_SXSM		PROC	NEAR
		MOV	CS:D_SXCH,0
		PUSH	CS
		POP	ES
		MOV	DI,D_SXCOL
		XOR	AX,AX
		MOV	CX,40
		REP	STOSW
		XOR	BX,BX
		XOR	SI,SI
L_SXR1:
		MOV	AL,CS:D_ROWD[BX]
		OR	AL,CS:D_ROWD[BX+1]
		OR	AL,CS:D_ROWD[BX+2]
		TEST	AL,1
		JNZ	L_SXR2
		ADD	SI,160
		JMP	SHORT L_SXR6
L_SXR2:
		MOV	DI,D_SXCOL
		MOV	CX,80
L_SXR3:
		LODSW
		CMP	AL,0B3H 		;│
		JZ	L_SXR4
		CMP	AL,0BAH 		;双竖
		JNZ	L_SXR5
L_SXR4:
		MOV	BYTE PTR CS:[DI],1
L_SXR5:
		INC	DI
		LOOP	L_SXR3
L_SXR6:
		INC	BX
		CMP	BX,XR_ROWS
		JB	L_SXR1

		MOV	CS:D_COL,0
		XOR	SI,SI
		MOV	CX,80			;每行字符数
L_SX1:
		MOV	BL,CS:D_COL
		XOR	BH,BH
		CMP	BYTE PTR CS:[BX+D_SXCOL],0
		JZ	L_SX6
		MOV	CS:D_SXCH+1,0
		PUSH	SI
		PUSH	CX
		MOV	CX,XR_ROWS			;最大行号
L_SX2:
		MOV	AL,[SI]
		CMP	AL,0B3H 		;│
		JZ	L_SX3
		CMP	AL,0BAH 		;双竖
		JNZ	L_SX4
L_SX3:
        IFDEF XR_CUSTOM
        CALL S_CUSTOM
        JNZ L_SX4
        ENDIF
		CALL	S_ZBF			;取转换码BL		1.18
		CALL	S_ZXSM
		OR	CX,CX
		JZ	L_SX5
L_SX4:
		ADD	SI,80*2
		LOOP	L_SX2
L_SX5:
		POP	CX
		POP	SI
		CMP	CS:D_SXCH+1,0
		JZ	L_SX6
		MOV	CS:D_SXCH,1
		MOV	BL,CS:D_COL
		XOR	BH,BH
		MOV	BYTE PTR CS:[BX+D_SXCOL+1],1	;末列之后的一字节不用
L_SX6:
		ADD	SI,2
		INC	CS:D_COL
		LOOP	L_SX1
		RET
S_SXSM		ENDP

;子程序:纵向扫描处理
S_ZXSM		PROC	NEAR
		XOR	DX,DX
		MOV	DI,SI
L_ZX1:
		INC	DX
		ADD	SI,80*2 		;下一行
		DEC	CX
		JZ	L_ZX3
		CMP	BL,DS:[SI]		;判转换码?
		JZ	L_ZX2
		CMP	AL,DS:[SI]		;判字符?
		JNZ	L_ZX3
L_ZX2:
		OR	CX,CX
		JNZ	L_ZX1
L_ZX3:
		MOV	AL,BL

		PUSH	CX
        ; A single rail is a frame only with a matching vertical anchor.
	;	MOV	BL,AL
		CALL	S_QSX			;取竖线属性
		AND	DH,0FH
		MOV	CH,DH			;保留低4位
		CMP	DI,160
		JB	L_ZXBT
		MOV	BL,[DI-80*2]		;上一行字符
		CALL	S_QSX			;取属性
        JC L_ZXBT
        AND DH,0C0H
		MOV	CL,4
		SHR	DH,CL			;移低4位
		CMP	CH,DH			;判?
        JNZ L_ZXBT
        PUSH SI
        MOV SI,DI
        SUB SI,160
        CALL S_RAILEND
        POP SI
        JZ L_ZX7
; A long open-top rail can also be anchored by a bottom corner.
L_ZXBT:		PUSH	AX
		MOV	AX,SI
		SHR	AX,1
		CMP	AX,XR_CELLS
		POP	AX
		JAE	L_ZX5
		MOV	BL,[SI]
		CALL	S_QSX
		JC	L_ZX5
		AND	DH,0CH
		CMP	CH,DH
        JNZ L_ZX5
        CALL S_RAILEND
        JZ L_ZX7
L_ZX5:
        ; A lone unanchored rail may be the first byte of a Han character.
        ; Do not irreversibly alias it before the next byte arrives.
        CMP DL,2
        JB L_ZX8
		CMP	CS:D_COL,0
		JE	L_ZXLEFT
		CMP	BYTE PTR [DI-2],0A0H	;左右为字符?
		JA	L_ZX8
L_ZXLEFT:
		CMP	CS:D_COL,79
		JE	L_ZX7
		CMP	BYTE PTR [DI+2],0A0H
		JA	L_ZX8
L_ZX7:
		MOV	CS:D_SXCH+1,1
		MOV	[DI],AL 		;转换码写入
		ADD	DI,80*2
		DEC	DL
		JNZ	L_ZX7

		POP	CX
		OR	CX,CX
		JZ	L_ZX9
		PUSH	CX

		MOV	BL,AL
		CALL	S_QSX			;取竖线属性
		AND	DH,0F0H
		MOV	CH,DH
		MOV	BL,[DI] 		;下一行字符
		CMP	BL,0A0H
		JBE	L_ZX8
		CALL	S_QSX			;取属性
		MOV	CL,4
		SHL	DH,CL
		CMP	CH,DH			;判?
		JNZ	L_ZX8
        PUSH SI
        MOV SI,DI
        CALL S_RAILEND
        POP SI
        JNZ L_ZX8
		PUSH	SI
		MOV	SI,DI
		ADD	SI,2
		MOV	AL,BL
		CALL	L_QT9			;写入
		POP	SI
L_ZX8:
		POP	CX
L_ZX9:
		RET
S_ZXSM		ENDP

;子程序:AL制表符转成西文制表符
S_ALVB		PROC	NEAR
		CMP	AL,20H
		JB	L_AV0
		CMP	AL,7FH
		JB	L_AV3			;ASCII字符
		CMP	AL,0A0H
		JA	L_AV3			;汉字内码
L_AV0:
		XOR	BX,BX
L_AV1:
		CMP	AL,CS:D_ZBFB[BX]
		JZ	L_AV2
		INC	BX
		CMP	BL,48
		JB	L_AV1
		RET
L_AV2:
		MOV	AL,BL
		ADD	AL,0B0H
L_AV3:
		RET
S_ALVB		ENDP

;子程序:显示
S_XRXS		PROC	NEAR
        IFDEF XR_CUSTOM
        CALL S_CUSTOM
        JZ L_XXSTANDARD
        MOV CS:D_PAIR,0
        JMP L_XX1A
L_XXSTANDARD:
        ENDIF
		CMP	CS:D_ZBFS,0		;=0纯西文方式
		JZ	L_XX1
		CMP	AL,0A0H 		;判汉字?
		JA	L_XX2
L_XX1:
		MOV	CS:D_PAIR,0
		CMP	CS:D_ZBFS,1		;=0纯西文方式 或1不处理制表符
		JBE	L_XX1A
		CALL	S_ALVB			;AL制表符转成ASCII制表符
L_XX1A:
	IFDEF XR_MAP
		CALL	S_XRONE
		JNZ	L_XX1B
		RET				; Already on the screen.
L_XX1B:
	ENDIF
		MOV	BL,CH			;当前字符属性(字符AL)
   ;子程序:显示字符AL,属性BL,位置SI
S_XRZF:
		MOV	CX,1
		XOR	BP,BP
		MOV	DS,BP
		JMP	S_XSZF
L_XX2:
		CMP	AL,0B7H 		;角和半块以外的字节不必问S_CORNER
		JB	L_XXPAIR
		CMP	AL,0DEH
		JA	L_XXPAIR
		CMP	CS:D_ZBFS,3
		JNE	L_XXPAIR
		PUSH	BX
		PUSH	ES
		MOV	BX,SI
		SUB	BX,2
		PUSH	DS
		POP	ES
		CALL	S_CORNER
		POP	ES
		POP	BX
		JZ	L_XX1
L_XXPAIR:
		CALL	S_PVHZ			;判整汉字?
		JZ	L_XX3
		RET	; The preceding lead already drew both halves.
L_XX3:
		CMP	AL,0F7H
		JA	L_XX1
		CMP	DL,79			;当前字符在行尾
		JAE	L_XX1
		CMP	BYTE PTR DS:[SI],0FEH
		JA	L_XX1
		CMP	BYTE PTR DS:[SI],0B7H
		JB	L_XXTRAIL
		CMP	BYTE PTR DS:[SI],0DEH
		JA	L_XXTRAIL
		CMP	CS:D_ZBFS,3
		JNE	L_XXTRAIL
		PUSH	BX
		PUSH	DX
		PUSH	ES
		PUSH	DS
		POP	ES
		MOV	BX,SI
		INC	DL
		CALL	S_CORNER
		POP	ES
		POP	DX
		POP	BX
		JZ	L_XX1
L_XXTRAIL:
        IFDEF XR_CUSTOM
        PUSH AX
        MOV AL,DS:[SI]
        CALL S_CUSTOM
        POP AX
        JNZ L_XX1
        ENDIF
		MOV	BX,DS:[SI]		;右边字符
		CMP	BL,0A0H
		JBE	L_XX1
		MOV	AL,BL			;右边字符
		MOV	BL,BH			;	 属性
		MOV	AH,CL			;当前字符
		MOV	BH,CH			;	 属性
	IFDEF XR_MAP
		CALL	S_XRPAIR
		JNZ	L_XXDRAW
		RET				; Already on the screen.
L_XXDRAW:
	ELSE
		; Keep pairing state, but do not fetch an unchanged pair wholly
        ; before the first changed cell. Direct S_XRHZ callers bypass this.
        PUSH DX
        INC DL
        CMP DL,CS:D_FIRSTCOL
        POP DX
        JAE S_XRHZ
        RET
	ENDIF
   ;子程序:显示汉字 前字节AH,属性BH,位置SI;后字节AL,属性BL
S_XRHZ:
		CMP	DL,79			;在行尾?
K_HZ1	EQU	$
		JZ	L_XRHZ1

		XOR	BP,BP
		JMP	S_XSHZ
L_XRHZ1:
		PUSH	AX
		PUSH	BX
		MOV	AL,AH
		MOV	BL,BH
		CALL	S_XRZF
		POP	BX
		POP	AX
		INC	DX
		CMP	DL,80
		JNZ	L_XRHZ2
		XOR	DL,DL
		INC	DH
L_XRHZ2:
		JMP	S_XRZF
S_XRXS		ENDP

; Row state: ZF=1 starts a pair, ZF=0 consumes its already-drawn trail.
S_PVHZ		PROC	NEAR
		MOV	BL,CS:D_PAIR
		XOR	CS:D_PAIR,0FFH
		OR	BL,BL
		RET
S_PVHZ		ENDP


