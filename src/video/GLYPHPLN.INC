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

;子程序:字模送显示缓冲区
; DS:SI=16字节字模, ES:DI=显示地址, BL=属性, BP=非0异或. 出口SI+16, 用AX.
S_ZMXS		PROC	NEAR
		PUSH	DI
		PUSH	BX
		PUSH	CX
		PUSH	DX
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
		CMP	CS:D_0054,' '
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
		JZ	L_ZMFILL
		NOT	BH
		AND	BH,BL			;BH=写字模的位面
		MOV	BL,AH
		XOR	BL,BH			;BL=写反相字模的位面
		MOV	DX,3C4H
		MOV	AX,0F02H
		OR	BL,BL
		JZ	L_ZM3
		OR	BH,BH
		MOV	BH,0FFH
		JZ	L_ZM4
		XOR	AH,BL			;两遍: 先写其余位面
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
L_ZMFILL:					;空格或前景背景同色: 不必读字模
		MOV	DX,3C4H
		MOV	AX,0F02H
		OR	BP,BP
		JNZ	L_ZM3
		CMP	CS:D_K,2
		JZ	L_ZM3
		OUT	DX,AX
		MOV	CX,E_LINES
	IF E_LINES EQ 18
		MOV	CX,CS:D_5D16
	ENDIF
		MOV	DX,79
L_ZMF1:
		STOSB				;值由固定位面决定
		ADD	DI,DX
		LOOP	L_ZMF1
		ADD	SI,16
		JMP	SHORT L_ZM5
L_ZM3:
		XOR	BH,BH
L_ZM4:
		OUT	DX,AX
		CALL	S_ZMPASS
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

;子程序:写一遍字模 BH=反相屏蔽. 保留DI,BX
S_ZMPASS	PROC	NEAR
		PUSH	DI
		CMP	CS:D_K,2		;加宽?
		JZ	L_ZMP1
		OR	BP,BP
		JNZ	L_ZMP1
		MOV	DX,79
		ZMPASS	ZMFAST
		POP	DI
		RET
L_ZMP1:
		ZMPASS	ZMSLOW
		POP	DI
		RET
S_ZMPASS	ENDP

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
