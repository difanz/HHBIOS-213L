; GLYPHPLN.INC
; EGA,VGA共用: 字模送显示缓冲区. E_LINES=字符行扫描线数.

; One pass over the glyph for each color class, instead of clearing the cell,
; drawing the ink and drawing the paper separately. For every plane the cell
; is one of: constant (ink and paper have the same bit), the glyph, or the
; inverted glyph. Set/reset supplies the constant planes. Only colors that
; need both the glyph and its inverse, such as 3EH, take a second pass.
; Nothing is read back, so the latches do not matter, except to XOR.
; The row loop stays in assembly: WCC -0 reloads ES twice for every scan line,
; because the font and the screen are both far.

; 取字模一行→AL
ZMROW	MACRO	put
		LODSB
		put
		ENDM

; 写一行: AL=字模, BH=反相屏蔽, DX=79
ZMFAST	MACRO
		XOR	AL,BH
		STOSB
		ADD	DI,DX
		ENDM

ZMSLOW	MACRO
		CALL	S_ZMPUT
		ENDM

; 写一遍字模 DS:SI→ES:DI, 结束时SI+16
ZMPASS	MACRO	put
		LOCAL	L_1,L_2,L_3,L_4
	IF E_LINES EQ 14
		LODSW				;首尾两行各并为一行
		OR	AL,AH
		put
		MOV	CX,12
L_1:
		ZMROW	put
		LOOP	L_1
		LODSW
		OR	AL,AH
		put
	ELSE
		MOV	CX,16
L_1:
		ZMROW	put
		LOOP	L_1
		CMP	BYTE PTR CS:D_5D16,16
		JBE	L_4
		MOV	CL,2			;17,18行
		CMP	CS:D_KZASC,1		;判西文制表符?
		JZ	L_3
		CMP	CS:D_0050,0A9H		;判九区制表符?
		JZ	L_3
L_2:
		XOR	AL,AL
		put
		LOOP	L_2
		JMP	SHORT L_4
L_3:
		SUB	SI,CX
		ZMROW	put
		ZMROW	put
L_4:
	ENDIF
		ENDM

ZM_KEEP		EQU	1			;S_XR 显示期间保留颜色设置
D_ZMW		DB	0			;=1 DS:SI为整个汉字, 一次写一个字
D_ZMRUN		DW	1			;同一字符连续个数
D_ZMKEEP	DB	0			;=1 写完后保留颜色设置
D_ZMSET		DB	0			;=1 保留的颜色设置有效
D_ZMBL		DB	0			;    其属性
D_ZMBH		DB	0			;    其反相屏蔽

;子程序:字模送显示缓冲区
; DS:SI=16字节字模, ES:DI=显示地址, BL=属性, BP=非0异或. 出口SI+16, 用AX.
S_ZMXS		PROC	NEAR
		PUSH	DI
		PUSH	BX
		PUSH	CX
		PUSH	DX
		CMP	CS:D_ZMSET,0
		JZ	L_ZMNEW
		CMP	BL,CS:D_ZMBL
		JNZ	L_ZMNEW
		OR	BP,BP
		JNZ	L_ZMNEW
		MOV	BH,CS:D_ZMBH		;颜色与前一字相同
		CALL	S_ZMPASS
		JMP	L_ZM6
L_ZMNEW:
		MOV	CS:D_ZMSET,0
		MOV	CS:D_ZMBL,BL
		MOV	BH,BL
		MOV	CL,4
		SHR	BH,CL			;背景色
		AND	BL,0FH			;前景色
		MOV	DX,3CEH
		OR	BP,BP			;异或方式?
		JZ	L_ZM1
		XOR	BL,BH			;笔划处异或两次
		MOV	AX,1803H
		OUT	DX,AX
L_ZM1:
	IF E_LINES EQ 18
		CALL	S_ZMBLANK
		JNZ	L_ZM2
		CMP	CS:D_ZMKEEP,0		;保留时按字模设置颜色, 供后面的字使用
		JNZ	L_ZM2
		MOV	BL,BH
L_ZM2:
	ENDIF
		MOV	AX,5			;写方式0
		OUT	DX,AX
		MOV	AX,0FF08H		;位屏蔽
		OUT	DX,AX
		XOR	AL,AL
		MOV	AH,BL			;固定位面的值
		OUT	DX,AX
		MOV	AH,BL
		XOR	AH,BH
		XOR	AH,0FH
		MOV	AL,1			;前景背景相同的位面固定
		OUT	DX,AX

		XOR	AH,0FH			;AH=不固定的位面
		JZ	L_ZM3
		NOT	BH
		AND	BH,BL			;BH=写字模的位面
		MOV	BL,AH
		XOR	BL,BH			;BL=写反相字模的位面
		JZ	L_ZM3
		OR	BH,BH
		MOV	BH,0FFH
		JZ	L_ZM4
		MOV	DX,3C4H 		;两遍: 先写其余位面
		MOV	AX,0F02H
		XOR	AH,BL
		OUT	DX,AX
		XOR	BH,BH
		PUSH	SI
		CALL	S_ZMPASS
		POP	SI
		MOV	AH,BL
		MOV	AL,2
		MOV	DX,3C4H
		OUT	DX,AX
		MOV	BH,0FFH
		CALL	S_ZMPASS
		MOV	AX,0F02H
		MOV	DX,3C4H
		OUT	DX,AX
		JMP	SHORT L_ZM5
L_ZM3:
		XOR	BH,BH
L_ZM4:
		MOV	DX,3C4H
		MOV	AX,0F02H
		OUT	DX,AX
		CALL	S_ZMPASS
		OR	BP,BP
		JNZ	L_ZM5
		CMP	CS:D_ZMKEEP,0
		JZ	L_ZM5
		MOV	CS:D_ZMBH,BH
		MOV	CS:D_ZMSET,1
		JMP	SHORT L_ZM6
L_ZM5:
		MOV	DX,3CEH
		MOV	AX,1			;恢复正常值
		OUT	DX,AX
		OR	BP,BP
		JZ	L_ZM6
		MOV	AX,3
		OUT	DX,AX
L_ZM6:
		POP	DX
		POP	CX
		POP	BX
		POP	DI
		RET
S_ZMXS		ENDP

;子程序:结束保留颜色设置
S_ZMEND 	PROC	NEAR
		MOV	CS:D_ZMKEEP,0
		CMP	CS:D_ZMSET,0
		JZ	L_ZME1
		MOV	CS:D_ZMSET,0
		MOV	DX,3CEH
		MOV	AX,1
		OUT	DX,AX
L_ZME1:
		RET
S_ZMEND 	ENDP

	IF E_LINES EQ 18
;子程序:空格? ZF=1是
S_ZMBLANK	PROC	NEAR
		CMP	CS:D_0054,' '
		RET
S_ZMBLANK	ENDP
	ENDIF

;子程序:写一遍字模 BH=反相屏蔽. 保留DI,BX
S_ZMPASS	PROC	NEAR
		PUSH	DI
		CMP	CS:D_ZMW,0
		JNZ	L_ZMWORD
		CMP	CS:D_K,2		;加宽?
		JZ	L_ZMP1
		OR	BP,BP
		JNZ	L_ZMP1
	IF E_LINES EQ 18
		CALL	S_ZMBLANK
		JZ	L_ZMBL
	ENDIF
		PUSH	CS:D_ZMRUN
L_ZMP0:
		PUSH	DI
		PUSH	SI
		MOV	DX,79
		ZMPASS	ZMFAST
		POP	SI
		POP	DI
		INC	DI
		DEC	CS:D_ZMRUN
		JNZ	L_ZMP0
		POP	CS:D_ZMRUN
		ADD	SI,16
		POP	DI
		RET
L_ZMP1:
		ZMPASS	ZMSLOW
		POP	DI
		RET
	IF E_LINES EQ 18
L_ZMBL: 				;空格: 整行填背景
		MOV	AL,BH
		MOV	AH,BYTE PTR CS:D_5D16
		MOV	DX,80
		SUB	DX,CS:D_ZMRUN
L_ZMBL1:
		MOV	CX,CS:D_ZMRUN
		REP STOSB
		ADD	DI,DX
		DEC	AH
		JNZ	L_ZMBL1
		ADD	SI,16
		POP	DI
		RET
	ENDIF
L_ZMWORD:				;整个汉字, 左右同色
		PUSH	BX
		MOV	BL,BH
		MOV	DX,78
	IF E_LINES EQ 14
		CALL	S_ZMMERGE
		MOV	CX,12
		CALL	S_ZMWROWS
		CALL	S_ZMMERGE
	ELSE
		MOV	CX,16
		CALL	S_ZMWROWS
		CMP	BYTE PTR CS:D_5D16,16
		JBE	L_ZMW3
		MOV	CL,2			;17,18行
		CMP	CS:D_0050,0A9H		;判九区制表符?
		JNZ	L_ZMW1
		SUB	SI,4
		CALL	S_ZMWROWS
		JMP	SHORT L_ZMW3
L_ZMW1:
		MOV	AX,BX
L_ZMW2:
		STOSW
		ADD	DI,DX
		LOOP	L_ZMW2
L_ZMW3:
	ENDIF
		POP	BX
		POP	DI
		RET
S_ZMPASS	ENDP

;子程序:写CX行, 每行一字
S_ZMWROWS	PROC	NEAR
		LODSW
		XOR	AX,BX
		STOSW
		ADD	DI,DX
		LOOP	S_ZMWROWS
		RET
S_ZMWROWS	ENDP

	IF E_LINES EQ 14
;子程序:两行并为一行
S_ZMMERGE	PROC	NEAR
		LODSW
		OR	AX,[SI]
		INC	SI
		INC	SI
		XOR	AX,BX
		STOSW
		ADD	DI,DX
		RET
S_ZMMERGE	ENDP
	ENDIF

;子程序:显示左右同色的汉字AX, 属性BX, 位置DX. ZF=0: 须分两半显示, 寄存器不变
S_ZMPAIR	PROC	NEAR
		CMP	BL,BH
		JNZ	L_ZMQ1
		OR	BP,BP
		JNZ	L_ZMQ1
		CMP	CS:D_K,1
		JNZ	L_ZMQ1
		PUSH	DX
		MOV	DX,AX
		MOV	AH,CS:D_0069		;简-繁
		INT	7FH			;读字库: 每行左字节,右字节
		MOV	DS,DX
		POP	DX
		XOR	SI,SI
		CALL	S_SPDZ
		MOV	CS:D_ZMW,1
		CALL	S_ZMXS
		MOV	CS:D_ZMW,0
		PUSH	CS
		POP	DS
		CMP	AL,AL
L_ZMQ1:
		RET
S_ZMPAIR	ENDP

;子程序:显示CX个字符 DS:SI=字模, DX=位置, ES:DI=显示地址, BL=属性
; One color setup serves all of them up to the end of the row.
S_ZMCHARS	PROC	NEAR
		CMP	CS:D_K,1
		JNZ	L_ZMC1
		OR	BP,BP
		JNZ	L_ZMC1
		MOV	AX,80
		SUB	AL,DL
		JBE	L_ZMC1
		CMP	AX,CX
		JBE	L_ZMC0
		MOV	AX,CX
L_ZMC0:
		MOV	CS:D_ZMRUN,AX
L_ZMC1:
		PUSH	SI
		CALL	S_ZMXS
		POP	SI
		MOV	AX,1
		XCHG	AX,CS:D_ZMRUN
		SUB	CX,AX
		ADD	DL,AL			;光标右移
	IF E_LINES EQ 18
		ADD	DL,BYTE PTR CS:D_K	;加宽时移两格
		DEC	DL
	ENDIF
		CMP	DL,80
		JB	L_ZMC2
		XOR	DL,DL
		CMP	DH,18H
		JZ	L_ZMC2
		INC	DH
L_ZMC2:
		JCXZ	L_ZMC3
		CALL	S_SPDZ
		JMP	S_ZMCHARS
L_ZMC3:
		RET
S_ZMCHARS	ENDP

;子程序:写一行,可加宽,可异或
S_ZMPUT 	PROC	NEAR
		XOR	AL,BH
		CMP	CS:D_K,2
		JNZ	L_ZMU2
		PUSH	BX
		PUSH	CX
		MOV	CX,8
L_ZMU1: 					;每点扩为两点
		SHL	AL,1
		LAHF
		RCL	BX,1
		SAHF
		RCL	BX,1
		LOOP	L_ZMU1
		MOV	AL,BL
		XCHG	AL,ES:[DI+1]		;异或时须先读
		MOV	AL,BH
		POP	CX
		POP	BX
L_ZMU2:
		XCHG	AL,ES:[DI]
		ADD	DI,80
		RET
S_ZMPUT 	ENDP
