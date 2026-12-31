; SCROLDEF.INC
; EGA,VGA,HGA: 合并连续上滚. 仅用于直接写屏方式.

; Copying up to 34 KB of video memory is the main cost of console output. The
; first scroll after a quiet refresh period moves the pixels at once. Later
; ones move only the B800 text and count the lines. The timer refresh then
; moves the pixels and the shadow page once, by the whole count, and paints
; what still differs. A line that has already left the screen is never drawn.
;
; Meanwhile (D_SCN<>0):
;   - D_XPQ still describes the pixels. B800 holds the current text;
;   - characters go to B800 only, and the cursor is hidden;
;   - S_SCSYNC brings the pixels up to date before any other INT 10H function
;     that paints or gives access to them.

D_SCN		DB	0		;未画出的上滚行数
D_SCTICK	DB	0		;=1 本刷新周期已立即滚过
D_SCPIX 	DB	0		;=1 只滚虚屏区和象点
D_SCBH		DB	0		;填充属性
D_SCCX		DW	0		;窗口左上角
D_SCDX		DW	0		;窗口右下角

;子程序:上滚推迟到刷新时画出 AL,BH,CX,DX同AH=6. CF=1:已处理
; Changes no register when CF=0.
S_SCPOST	PROC	NEAR
		CMP	CS:D_005A,1
		JNZ	L_SCP1			;图形方式
		CMP	BYTE PTR CS:K_INT8,75H	;刷新关闭?
		JNZ	L_SCP1
		PUSH	AX
		PUSH	BX
		PUSH	CX
		PUSH	DX
		CALL	S_GDHS			;限制窗口, BL=行数,0为清窗口
		CMP	CS:D_SCN,0
		JZ	L_SCP2
		CMP	CX,CS:D_SCCX
		JNZ	L_SCP3
		CMP	DX,CS:D_SCDX
		JZ	L_SCP5
L_SCP3:
		CALL	S_SCFLUSH		;另一窗口: 先画出
L_SCP2:
		CMP	CS:D_SCTICK,0
		JNZ	L_SCP4
		MOV	CS:D_SCTICK,1
		POP	DX
		POP	CX
		POP	BX
		POP	AX
L_SCP1:
		CLC
		RET
L_SCP4:
		MOV	CS:D_SCCX,CX
		MOV	CS:D_SCDX,DX
L_SCP5:
		MOV	CS:D_SCBH,BH
		MOV	AL,DH
		SUB	AL,CH
		INC	AX			;AL=窗口行数
		MOV	AH,BL
		OR	AH,AH
		JNZ	L_SCP6
		MOV	AH,AL
L_SCP6:
		ADD	AH,CS:D_SCN		;两数都不大于25
		CMP	AH,AL
		JBE	L_SCP7
		MOV	AH,AL
L_SCP7:
		MOV	CS:D_SCN,AH

		SUB	DL,CL
		INC	DX			;DL=宽
		MOV	DH,AL			;DH=窗口行数
		MOV	AL,80
		MUL	CH
		XOR	CH,CH
		ADD	AX,CX
		SHL	AX,1
		MOV	DI,AX			;窗口左上角
		MOV	AL,160
		MUL	BL
		MOV	SI,AX
		ADD	SI,DI
		MOV	DS,CS:D_B800
		MOV	ES,CS:D_B800
		MOV	AH,BH
		OR	AH,AH
		JNZ	L_SCP8
		MOV	AH,7
L_SCP8:
		OR	BL,BL
		JZ	L_SCPB
		SUB	DH,BL			;DH=要移动的行数
		CMP	DL,80
		JNZ	L_SCP9
		MOV	AL,80			;整行宽时一次移动
		PUSH	AX
		MUL	DH
		MOV	CX,AX
		POP	AX
		REP	MOVSW
		JMP	SHORT L_SCPC
L_SCP9:
		MOV	CL,DL
		PUSH	SI
		PUSH	DI
		REP	MOVSW
		POP	DI
		POP	SI
		ADD	SI,160
		ADD	DI,160
		DEC	DH
		JNZ	L_SCP9
		JMP	SHORT L_SCPC
L_SCPB:
		MOV	BL,DH
L_SCPC:
		MOV	AL,' '
		XOR	CH,CH
L_SCPD:
		MOV	CL,DL
		PUSH	DI
		REP	STOSW
		POP	DI
		ADD	DI,160
		DEC	BL
		JNZ	L_SCPD
		POP	DX
		POP	CX
		POP	BX
		POP	AX
		STC
		RET
S_SCPOST	ENDP

;子程序:画出推迟的上滚. 保留各寄存器
S_SCFLUSH	PROC	NEAR
		PUSH	DS
		PUSH	ES
		PUSH	AX
		PUSH	BX
		PUSH	CX
		PUSH	DX
		PUSH	SI
		PUSH	DI
		PUSH	BP
		CLD
		CALL	S_QGB
		MOV	CS:D_67,6
		XOR	AL,AL
		XCHG	AL,CS:D_SCN
		MOV	BH,CS:D_SCBH
		MOV	CX,CS:D_SCCX
		MOV	DX,CS:D_SCDX
		MOV	CS:D_SCPIX,1
		CALL	S_SCUP
		MOV	CS:D_SCPIX,0
		MOV	CS:D_XRALL,1
		POP	BP
		POP	DI
		POP	SI
		POP	DX
		POP	CX
		POP	BX
		POP	AX
		POP	ES
		POP	DS
		RET
S_SCFLUSH	ENDP

;子程序:INT10入口处. AX=调用者的AX, 保留各寄存器
S_SCSYNC	PROC	NEAR
		CMP	CS:D_SCN,0
		JZ	L_SCS3
		OR	AH,AH
		JZ	L_SCS2			;设置方式: 不必再画
		CMP	AH,3			;光标
		JBE	L_SCS3
		CMP	AH,6
		JZ	L_SCS3
		CMP	AH,8
		JB	L_SCS1
		CMP	AH,0AH			;读写字符
		JBE	L_SCS3
		CMP	AH,0EH
		JB	L_SCS1
		CMP	AH,0FH
		JBE	L_SCS3
		CMP	AH,13H
		JZ	L_SCS3
		CMP	AH,15H
		JZ	L_SCS3
		CMP	AH,17H
		JZ	L_SCS3
	IFDEF SC_STRIP
		CMP	AH,14H
		JNZ	L_SCS1
		CMP	AL,8			;提示行在文本区以外
		JB	L_SCS3
		CMP	AL,10H
		JAE	L_SCS3
	ENDIF				;否则提示行盖住文本行, 打开时要保存其象点
L_SCS1:
		INC	CS:IN_INT10		;S_0800返回时减1并关中断
		CALL	S_0800			;滚动并画出其后写入的文字
		STI
		RET
L_SCS2:
		MOV	CS:D_SCN,0
L_SCS3:
		RET
S_SCSYNC	ENDP

;子程序:推迟显示字符AL时记下汉字前字节, 与S_XS相同
; The refresh can paint this byte before the next one arrives.
S_SCLEAD	PROC	NEAR
		CMP	AL,0A0H
		JBE	L_SCL2
		CMP	CX,1
		JNZ	L_SCL2
		CMP	CS:D_0050,0
		JZ	L_SCL1
		PUSH	DX
		OR	DL,DL
		JZ	L_SCL3
		DEC	DX
		CMP	DX,CS:D_0052
		POP	DX
		JZ	L_SCL2			;后字节: 汉字已完整
L_SCL1:
		MOV	CS:D_0050,AL
		MOV	CS:D_0051,BL
		MOV	CS:D_0052,DX
		RET
L_SCL3: 					;行首: 前字节在上一行尾
		CMP	BYTE PTR CS:D_0052,79
		POP	DX
		JNZ	L_SCL1
L_SCL2:
		MOV	CS:D_0050,0
		RET
S_SCLEAD	ENDP
