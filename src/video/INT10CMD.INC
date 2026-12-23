; INT10CMD.INC
; INT10V和INT10K共用: INT 10入口,CHR(14)命令串分派,文本/图象命令.
; 主模块定义E_VECTOR: 1=INT10V, 0=INT10K.

;子程序:执行原INT 10
INT10		PROC	NEAR
		PUSHF
		CALL	CS:D_INT10    ;CALL FAR
		RET
INT10		ENDP

;中断入口
INT_10		PROC	FAR
		STI
		CLD
		PUSH	DS
		PUSH	AX
		PUSH	CS
		POP	DS
		CMP	AH,19H			;特显开关
		JNZ	L_AH09
		OR	AL,AL			;=0关,=1开
		JNZ	L_1910
		MOV	AX,OFFSET L_GO10-OFFSET L_AH0A
		MOV	AH,0EBH 		;JMP
L_1901:
		XCHG	AH,AL
		MOV	WORD PTR D_TXKG,AX
		JMP	L_RET2
L_1910:
		CMP	AL,1
		JNZ	L_1920
		MOV	AX,OFFSET L_AH0E-OFFSET L_AH0A
		MOV	AH,74H			;JNZ
		JMP	SHORT L_1901
L_1920:
		CMP	AL,2			;=2初始化
		JNZ	L_1930
		PUSH	BX
		PUSH	ES
		PUSH	CX
		PUSH	DX
		PUSH	SI
		PUSH	DI
		PUSH	BP
		CALL	S_0
		JMP	SHORT L_RET
L_1930:
		CMP	AL,3			;返回安装状态AL和ES
		JNZ	L_1940
IF E_VECTOR
		MOV	AL,85H
ELSE
		MOV	AL,84H
ENDIF
		PUSH	CS
		POP	ES
		POP	DS
		POP	DS
		IRET
L_1940:
		CMP	AL,4			;停止演奏音乐
		JNZ	L_RET2
		MOV	D_ADDR,OFFSET D_BUF3
		XOR	AL,AL
		MOV	YYC,AL
		CMP	D_NUM,0
		JNZ	L_1941
		MOV	AL,D_N
L_1941:
		MOV	D_NUM,AL
		IN	AL,61H
		AND	AL,0FCH 		;关闭扬声器
		OUT	61H,AL
		JMP	SHORT L_RET2
L_AH09:
		CMP	AH,9			;判调用号=9?
D_TXKG	EQU	$				;特显开关
		JZ	L_AH0E
L_AH0A:
		CMP	AH,0AH
		JZ	L_AH0E
		CMP	AH,0EH
		JNZ	L_GO10
L_AH0E:
		CMP	D_FF,0EH		;判引导符标志
		JZ	L_0E00
		CMP	AL,0EH			;判引导符
		JZ	L_AL0E
		MOV	AL,D_FD 		;指定颜色
		OR	AL,AL
		JZ	L_GO10
		AND	BL,80H
		OR	BL,AL
L_GO10:
		POP	AX
		POP	DS
		JMP	CS:D_INT10		;执行原INT 10
INT_10		ENDP

L_AL0E:
		MOV	D_FF,AL 		;置引导符标志
		JMP	SHORT L_RET2
L_RET:
		POP	BP
		POP	DI
		POP	SI
		POP	DX
		POP	CX
		POP	ES
L_RET1:
		POP	BX
L_RET2:
		POP	AX
L_RET3:
		POP	DS
		IRET
L_0E00:
		PUSH	BX
		MOV	BX,D_FE 		;取输入缓冲区指针
		MOV	[BX],AL 		;写入输入缓冲区
		INC	BX			;输入缓冲区指针加1
		CMP	BX,0FFH 		;判输入缓冲区尾
		JNZ	L_0E10
		MOV	BYTE PTR DS:[BX],']'
		JMP	SHORT L_0E20
L_0E10:
		MOV	D_FE,BX
		CMP	AL,']'                  ;判终止符
		JNZ	L_RET1
L_0E20:
		PUSH	ES
		PUSH	CX
		PUSH	DX
		PUSH	SI
		PUSH	DI
		PUSH	BP
		XOR	AX,AX
		MOV	D_FE,AX 	   ;清输入缓冲区指针
		MOV	D_FF,AL 		;清标志
		MOV	SI,AX			;置输入缓冲区指针
		CALL	S_ST			;处理
		JMP	SHORT L_RET

D_D0		DB	0	;[0D0H]:最大色号
D_D1		DW	0	;[0D1H]:X
D_D3		DW	0	;[0D3H]:Y
D_D5		DW	0	;[0D5H]:最大X坐标
D_D7		DW	0	;[0D7H]:最大Y坐标
D_D9		DW	0	;[0D9H]:X增量		输入参数1
D_DB		DW	0	;[0DBH]:Y增量			2
D_DD		DW	0	;[0DDH]:保存[0D1H]	输入参数1
D_DF		DW	0	;[0DFH]:保存[0D3H]		2
D_E1		DW	0	;[0E1H]:			3
D_E3		DW	0	;[0E3H]:			4
D_E5		DW	0	;[0E5H]:			5
D_E7		DW	0	;[0E7H]:			6
D_E9		DW	0	;[0E9H]:			7
D_EB		DW	0	;[0EBH];		       10
D_ED		DB	0	;[0EDH]:画图颜色
D_EE		DB	0	;[0EEH]:图形内色
D_EF		DB	0	;[0EFH]:位0-M命令标志,位1-N命令标志
D_F0		DB	0	;[0F0H]:字型
D_F1		DB	0	;[0F1H]:前景色
D_F2		DB	0	;[0F2H]:背景色
D_F3		DW	0	;[0F3H]:字间距
D_F5		DW	1	;[0F5H]:行间距
D_F7		DW	0	;[0F7H]:本行最大Y值
D_F9		DB	0	;[0F9H]:每屏显示行数
D_FA		DB	0	;[0FAH]:每行扫描线数
D_FB		DB	0	;[0FBH]:当前显示方式
D_FC		DB	0	;[0FCH]:每行字符数
D_FD		DB	0	;[0FDH]:指定字符颜色
D_FE		DW	0	;[0FEH]:输入码区指针
D_FF		DB	0	;[0FFH]:CHR(14)标志
D_100		DB	16	;[100H]:比例因子
D_PSP		DW	0	;保存PSP

D_SIN		DW	    0,	175,  349,  523,  698,	872, 1045
		DW	 1219, 1392, 1564, 1736, 1908, 2079, 2250
		DW	 2419, 2588, 2756, 2924, 3090, 3256, 3420
		DW	 3584, 3746, 3907, 4067, 4226, 4384, 4540
		DW	 4695, 4848, 5000, 5150, 5299, 5446, 5592
		DW	 5736, 5878, 6018, 6157, 6293, 6428, 6561
		DW	 6691, 6820, 6947, 7071, 7193, 7314, 7431
		DW	 7547, 7660, 7771, 7880, 7986, 8090, 8192
		DW	 8290, 8387, 8480, 8572, 8660, 8746, 8829
		DW	 8910, 8988, 9063, 9135, 9205, 9272, 9336
		DW	 9397, 9455, 9511, 9563, 9613, 9659, 9703
		DW	 9744, 9781, 9816, 9848, 9877, 9903, 9925
		DW	 9945, 9962, 9976, 9986, 9994, 9998,10000

D_ML		DW	OFFSET L_A
		DW	OFFSET L_B
		DW	OFFSET L_C
		DW	OFFSET L_D
		DW	OFFSET L_E
		DW	OFFSET L_F
		DW	OFFSET L_G
		DW	OFFSET L_H
		DW	OFFSET L_I
		DW	OFFSET L_J
		DW	OFFSET L_K
		DW	OFFSET L_L
		DW	OFFSET L_M
		DW	OFFSET L_N
		DW	OFFSET L_O
		DW	OFFSET L_P
		DW	OFFSET L_Q
		DW	OFFSET L_R
		DW	OFFSET L_S
		DW	OFFSET L_T
		DW	OFFSET L_U
		DW	OFFSET L_V
		DW	OFFSET L_W
		DW	OFFSET L_X
		DW	OFFSET L_Y
		DW	OFFSET L_Z
;子程序:处理
S_ST		PROC	NEAR
L_ST:
		PUSH	CS
		POP	ES
		LODSB				;取命令字符
		CMP	AL,'A'
		JB	L_ST2
		CMP	AL,'Z'
		JBE	L_ST1
		CMP	AL,'a'
		JB	L_ST2
		CMP	AL,'z'
		JA	L_ST2
		AND	AL,5FH			;小写变大写
L_ST1:
		SUB	AL,'A'
		CBW
		MOV	BX,AX
		SHL	BX,1
		JMP	D_ML[BX]		;执行A~命令
L_ST2:
		CMP	AL,'['                  ; *显示24点阵汉字*
		JNZ	L_ST3
		JMP	L_XSHZ
L_ST3:
		CMP	AL,']'                  ;终止符
		JNZ	L_YS
		RET

;※延时※--------------------------------------------------------------------
;格式:CHR(14)+"!n]"
;其中:n 为延时时间(单位:秒.0-4096)
L_YS:
		CMP	AL,'!'
		JNZ	L_GPCX
		CALL	S_Q
		OR	AX,AX
		JZ	L_YS1
		MOV	BX,AX
		MOV	DX,4240H
		MUL	DX
		MOV	CX,DX
		MOV	DX,AX
		MOV	AX,0FH
		MUL	BX
		ADD	CX,AX
		MOV	AH,86H			;设置延时
		INT	15H
L_YS1:
		JMP	L_ST

;※保存16色图象※------------------------------------------------------------
;格式:CHR(14)+"~x1,y1,x2,y2,文件名$]"
;其中:x1为左上角列(0-79),y1为行坐标(0,479)
;     x2为右下角列(1-79),y2为行坐标(1,479),文件扩展名应为PCX
D_PCX		DB	10,5,1		;PCX标志
		DB	1		;每点位数
D_BYTES 	DW	0

L_GPCX:
		CMP	AL,'~'
		JZ	L_GP0
		JMP	L_@
L_GP0:
		CALL	S_Q
		MOV	WORD PTR D_BUF1+4,AX	;左上角X
		CALL	S_Q0
		MOV	WORD PTR D_BUF1+6,AX	;      Y
		CALL	S_Q0
		MOV	WORD PTR D_BUF1+8,AX	;右下角X
		CALL	S_Q0
		MOV	WORD PTR D_BUF1+10,AX	;      Y

		INC	SI
		MOV	DX,SI
L_GP1:
		LODSB
		CMP	AL,'$'                  ;查找文件名尾
		JNZ	L_GP1
		MOV	BYTE PTR [SI-1],0	;文件名尾

		MOV	AX,350
		CMP	D_FB,10H		;EGA?
		JZ	L_GP1A
		MOV	AX,480
		CMP	D_FB,12H		;VGA?
		JZ	L_GP1A
		JMP	L_ST
L_GP1A:
		MOV	WORD PTR D_BUF1+14,AX	;D_YM
		MOV	WORD PTR D_BUF1+12,640	;D_YM
		PUSH	SI

		MOV	AH,62H			;取当前PSP
		INT	21H
		MOV	D_PSP,BX		;保存
		MOV	BX,CS
		MOV	AH,50H			;设置当前PSP
		INT	21H

		MOV	CX,20H
		MOV	AH,3CH			;建立文件
		INT	21H
		JNB	L_GP2
		MOV	AX,0E07H
		INT	10H
		JMP	L_GP9
L_GP2:
		MOV	BX,AX			;文件号
		MOV	AX,WORD PTR D_PCX	;文件头
		MOV	WORD PTR D_BUF1,AX
		MOV	AX,WORD PTR D_PCX+2
		MOV	WORD PTR D_BUF1+2,AX
		MOV	D_BUF1+41H,4		;页面数

		PUSH	CS
		POP	ES
		MOV	DX,OFFSET D_BUF1+128
		MOV	SI,DX
		MOV	AX,1009H		;取全部调色板
		INT	10H
		MOV	DI,OFFSET D_BUF1+10H	;DAC数据区
		MOV	CX,1002H		;CH=16:调色板数,CL=2移位
L_GP3:
		LODSB
		MOV	DX,3C7H 		;DAC读地址寄存器
		OUT	DX,AL
		INC	DX
		INC	DX			;DAC数据寄存器
		IN	AL,DX			;取
		SHL	AL,CL			;左移2位
		STOSB				;存
		IN	AL,DX
		SHL	AL,CL
		STOSB
		IN	AL,DX
		SHL	AL,CL
		STOSB
		DEC	CH
		JNZ	L_GP3

		MOV	AX,WORD PTR D_BUF1+6	;D_Y
		MOV	DX,80
		MUL	DX
		ADD	AX,WORD PTR D_BUF1+4	;D_X
		MOV	SI,AX			;左上角地址
		MOV	AX,WORD PTR D_BUF1+8	;D_XN
		SUB	AX,WORD PTR D_BUF1+4	;D_X
		INC	AX
		MOV	WORD PTR D_BUF1+42H,AX	;每扫描线不压缩字节数
		MOV	D_BYTES,AX
		MOV	CX,8
		MOV	AX,WORD PTR D_BUF1+4	;D_X
		MUL	CX
		MOV	WORD PTR D_BUF1+4,AX	;D_X
		MOV	AX,WORD PTR D_BUF1+8	;D_XN
		MUL	CX
		ADD	AX,7
		MOV	WORD PTR D_BUF1+8,AX	;D_XN

		MOV	DX,OFFSET D_BUF1
		MOV	CX,80H
		MOV	AH,40H			;写文件头
		INT	21H

		MOV	CX,WORD PTR D_BUF1+10	;D_YN
		SUB	CX,WORD PTR D_BUF1+6	;D_Y
		INC	CX			;窗口扫描线数(高)
		MOV	AX,0A000H
		MOV	DS,AX
		PUSH	CS
		POP	ES
L_GP4:
		PUSH	CX
		MOV	AH,0
L_GP4A:
		MOV	DX,3CEH
		MOV	AL,4
		OUT	DX,AX			;读页面
		PUSH	AX
		PUSH	SI
		MOV	DI,OFFSET D_BUF1	;缓冲区
		MOV	BP,SI
		ADD	BP,CS:D_BYTES		;BP:扫描线尾
L_GP5:
		CMP	SI,BP			;判扫描线尾?
		JZ	L_GP6
		MOV	CX,1			;DX:计数
		LODSB				;取一字节
		MOV	AH,AL			;保存
L_GP5A:
		CMP	SI,BP			;判扫描线尾?
		JZ	L_GP5C
		LODSB				;取一字节
		CMP	AL,AH			;判?
		JNZ	L_GP5B
		INC	CX			;计数+1
		CMP	CX,63			;>63?
		JB	L_GP5A
		JMP	SHORT L_GP5C
L_GP5B:
		DEC	SI
L_GP5C:
		CMP	CX,1			;只一个?
		JNZ	L_GP5E
		CMP	AH,0C0H 		;>0C0H?
		JAE	L_GP5E
L_GP5D:
		MOV	AL,AH
		STOSB				;写入
		JMP	SHORT L_GP5
L_GP5E:
		MOV	AL,CL			;计数
		ADD	AL,0C0H
		STOSB				;写入个数(-0C0H=个数)
		JMP	SHORT L_GP5D
L_GP6:
		PUSH	DS
		PUSH	CS
		POP	DS
		MOV	DX,OFFSET D_BUF1	;缓冲区
		MOV	CX,DI
		SUB	CX,DX			;字节数
		MOV	AH,40H			;写入
		INT	21H
		POP	DS

		POP	SI
		POP	AX
		INC	AH
		CMP	AH,3
		JBE	L_GP4A

		ADD	SI,80			;下一行首
		POP	CX
		LOOP	L_GP4
		PUSH	CS
		POP	DS

		MOV	AH,3EH			;关闭文件
		INT	21H
L_GP9:
		MOV	BX,D_PSP
		MOV	AH,50H			;恢复原PSP
		INT	21H
		POP	SI
		JMP	L_ST

;※显示图象※----------------------------------------------------------------
;格式:CHR(14)+"@左上角字符列,扫描线行,图象文件名@]"
L_@:
		CMP	AL,'@'
		JZ	L_@10
		JMP	L_HX
L_@10:
		CALL	S_Q
		MOV	D_DD,AX 		;横向位置
		CALL	S_Q0
		MOV	D_DF,AX 		;纵向位置
		MOV	DX,80
		MUL	DX
		ADD	AX,D_DD
		MOV	BP,AX			;开始显示地址

		MOV	AH,62H			;取当前PSP
		INT	21H
		MOV	D_PSP,BX		;保存
		MOV	BX,CS
		MOV	AH,50H			;设置当前PSP
		INT	21H

		INC	SI
		MOV	DX,SI			;文件名首址
L_@20:
		LODSB
		CMP	AL,'$'                  ;查找文件名尾
		JNZ	L_@20
		MOV	BYTE PTR [SI-1],0	;文件名尾
		PUSH	SI
		MOV	AX,3D00H		;打开
		INT	21H
		JNB	L_@40
L_@33:
		MOV	AX,0E07H
		INT	10H
		JMP	L_@90
L_@40:
		MOV	BX,AX
		MOV	DX,OFFSET D_BUF1
		MOV	DI,DX
		MOV	CX,128
		MOV	AH,3FH			;读入首部
		INT	21H

		CMP	BYTE PTR DS:[DI],0AH	;判识别码
		JZ	L_@41
		MOV	AH,3EH
		INT	21H
		JMP	SHORT L_@33
L_@41:
		MOV	AL,[DI+41H]		;位面数
		MOV	[DI],AL
		MOV	AX,[DI+42H]		;每线不压缩字节数
		MOV	[DI+1],AX

		MOV	SI,OFFSET D_BUF1+10H	;指向DAC数据
		MOV	CX,3002H
L_@42:
		SHR	BYTE PTR [SI],CL	;DAC数据处理
		INC	SI
		DEC	CH
		JNZ	L_@42

		PUSH	CS
		POP	ES
		MOV	DX,OFFSET D_BUF1+80H
		MOV	AX,1009H		;读全部调色板寄存器
		INT	10H
		MOV	DI,DX
		MOV	SI,OFFSET D_BUF1+10H
		MOV	CX,16
L_@44:
		MOV	AL,[DI]
		INC	DI
		MOV	DX,3C8H 		;DAC地址寄存器
		OUT	DX,AL
		INC	DX			;DAC数据寄存器
		LODSB
		OUT	DX,AL
		LODSB
		OUT	DX,AL
		LODSB
		OUT	DX,AL
		LOOP	L_@44

		MOV	DX,OFFSET D_BUF3
		MOV	SI,DX
		MOV	CX,512
		MOV	AH,3FH			;读文件
		INT	21H
		JB	L_@55
		OR	AX,AX
		JNZ	L_@60
L_@55:
		JMP	L_@80
L_@60:
		MOV	DI,BP			;开始地址
		MOV	BP,SI
		ADD	BP,AX			;BP:读出区尾
		MOV	AX,0A000H
		MOV	ES,AX
		MOV	CX,WORD PTR D_BUF1+10	;图象Ymax
		INC	CX
L_@70:
		CALL	S_XS			;显示一线
		ADD	DI,80
		LOOP	L_@70
L_@80:
		MOV	AH,3EH			;关闭文件
		INT	21H
L_@90:
		MOV	BX,D_PSP
		MOV	AH,50H			;恢复原PSP
		INT	21H
		POP	SI
		JMP	L_ST

;子程序:显示一行
S_XS:
		PUSH	CX
		MOV	CL,D_BUF1		;位面数
		CMP	CL,1
		JNZ	L_XXA
		CALL	S_XSYH			;显示一线
		JMP	SHORT L_XXC
L_XXA:
		MOV	AH,1
L_XXB:
		PUSH	AX
		MOV	DX,3C4H
		MOV	AL,2
		OUT	DX,AX			;选择位面
		CALL	S_XSYH			;显示一线
		POP	AX
		SHL	AH,1
		DEC	CL
		JNZ	L_XXB
		MOV	DX,3C4H
		MOV	AX,0F02H
		OUT	DX,AX
L_XXC:
		POP	CX
		RET
S_XSYH:
		PUSH	CX
		PUSH	DI
		XOR	DX,DX
L_YH1:
		LODSB				;取一字节
		CALL	S_READ
		CMP	AL,0C0H 		;判压缩?
		JA	L_YH2
		INC	DX			;计数+1
		STOSB				;写一字节
		JMP	SHORT L_YH3
L_YH2:
		SUB	AL,0C0H
		CBW
		MOV	CX,AX			;重复字节数
		ADD	DX,CX			;计数
		LODSB				;重复字节
		CALL	S_READ
		REP	STOSB			;写
L_YH3:
		CMP	DX,WORD PTR D_BUF1+1	;判写满一线?(每线不压缩字节数)
		JB	L_YH1
		POP	DI
		POP	CX
		RET
S_READ:
		CMP	SI,BP			;到读出区尾?
		JB	L_READ
		PUSH	AX
		PUSH	CX
		PUSH	DX
		MOV	DX,OFFSET D_BUF3
		MOV	SI,DX
		MOV	CX,512
		MOV	AH,3FH			;读文件
		INT	21H
		MOV	BP,SI
		ADD	BP,AX			;读出区尾
		POP	DX
		POP	CX
		POP	AX
L_READ:
