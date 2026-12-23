; SCROLRNG.INC
; EGA,HGA,VGA共用: 滚动范围. E_ROW=一字符行在实屏的字节数.

;子程序:滚动范围
S_GDFW		PROC	NEAR
		SUB	DX,CX
		ADD	DX,101H 		;DH=窗口行,DL=宽

		PUSH	CS
		POP	DS			;CS→DS
		PUSH	CS
		POP	ES			;CS→ES

		PUSH	DX
		PUSH	AX
		MOV	CL,AL			;列
		MOV	AL,AH			;行
		CBW
		MOV	DX,E_ROW		;每行14*80字节
		MUL	DX
		XOR	CH,CH
		ADD	AX,CX
		MOV	D_SI,AX 		;起点在显示缓冲区地址
		MOV	D_DI,AX
		POP	AX
		POP	DX

		MOV	CL,AL			;列
		MOV	AL,80
		MUL	AH			;行*80
		XOR	CH,CH
		ADD	AX,CX			;+列
		SHL	AX,1
		ADD	AX,OFFSET D_XPQ
		MOV	SI,AX			;虚屏区地址
		MOV	DI,AX

		PUSH	DX
		MOV	AL,BL			;滚动行数
		CBW
		MOV	DX,E_ROW		;每行14*80字节
		MUL	DX
		MOV	BP,AX			;滚动字节数
		POP	DX

		MOV	AL,80
		MUL	BL			;滚动行
		SHL	AX,1			;虚屏滚动区大小

		XOR	CH,CH
		RET
S_GDFW		ENDP
