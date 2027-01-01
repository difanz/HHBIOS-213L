; Index immutable two-character phrase groups by their first Hanzi's double
; pinyin. Entries retain dictionary order: {double pinyin, group offset}.
; Longer phrases follow in the same block: {first three initials, offset},
; first those of three characters, then the rest. An initial takes 5 bits.
; The mutable extension is still scanned.
P_HANDLE        DW      0
P_LENGTH        DW      0
P_CURSOR        DW      0
P_PAGE          DW      -1
P_END           DW      0
P_SEG           DW      0
P_THREE         DW      0               ; end of the three-character entries
P_LONG          DW      0               ; end of the index, 0 = no long phrases
P_LIMIT         DW      0

S_PHRASE_MOVE   PROC    NEAR
                PUSH    DX
                MOV     DX,CS:P_HANDLE
                CALL    S_EXTERNAL_MOVE
                POP     DX
                RET
S_PHRASE_MOVE   ENDP

; Add the entry {AX, DI} to the staging buffer. CF=1 if XMS failed.
S_PHRASE_PUT    PROC    NEAR
                MOV     BX,CS:P_CURSOR
                MOV     WORD PTR CS:T_CACHE[BX],AX
                MOV     WORD PTR CS:T_CACHE[BX+2],DI
                ADD     BX,4
                MOV     CS:P_CURSOR,BX
                CMP     BX,1024
                JAE     S_PHRASE_FLUSH
                CLC
                RET
S_PHRASE_FLUSH:
                MOV     CX,CS:P_CURSOR
                JCXZ    L_PF_DONE
                PUSH    SI
                MOV     SI,OFFSET T_CACHE
                MOV     DI,CS:P_LONG
                MOV     AX,1
                CALL    S_PHRASE_MOVE
                POP     SI
                ADD     CS:P_LONG,CX
                MOV     CS:P_CURSOR,0
                CMP     AX,1
                JNE     L_PF_FAILED
                CMP     CS:T_FAULT,0
                JNE     L_PF_FAILED
L_PF_DONE:
                CLC
                RET
L_PF_FAILED:
                STC
                RET
S_PHRASE_PUT    ENDP

; Index the phrase at SI by its first three characters, and pass them.
S_LONG_PUT      PROC    NEAR
                MOV     DI,SI
                XOR     DX,DX
                MOV     CX,3
L_LP_NEXT:
                LODSW
                CALL    S_A9C0
                AND     AX,1FH
                OR      DX,AX
                PUSH    CX
                MOV     CL,5
                ROR     DX,CL
                POP     CX
                LOOP    L_LP_NEXT
                MOV     AX,DX                   ; bits 1-15, first lowest
                JMP     S_PHRASE_PUT
S_LONG_PUT      ENDP

; Add the size of the long entries to CX and set P_THREE, if both sections
; are well formed and the whole index keeps clear of the 64 KiB boundary.
S_LONG_COUNT    PROC    NEAR
                PUSH    CX
                MOV     SI,DS:[2]
                MOV     AX,SI
                SUB     AX,CS:P_END
                JC      L_LC_DONE
                XOR     DX,DX
                MOV     BX,6
                DIV     BX
                OR      DX,DX
                JNZ     L_LC_DONE
                SHL     AX,1
                SHL     AX,1
                ADD     CX,AX
                MOV     BX,DS:[4]
                CMP     BX,DS:[6]
                JA      L_LC_DONE
L_LC_PHRASE:
                CMP     SI,BX
                JE      L_LC_GOOD
                JA      L_LC_DONE
                MOV     DX,SI
L_LC_BYTE:
                CMP     SI,BX
                JAE     L_LC_DONE
                LODSB
                CMP     AL,','
                JNE     L_LC_BYTE
                SUB     DX,SI
                CMP     DX,-7                   ; three characters and a comma
                JG      L_LC_DONE
                ADD     CX,4
                CMP     CX,0F000H
                JB      L_LC_PHRASE
L_LC_DONE:
                POP     CX
                RET
L_LC_GOOD:
                CMP     CX,0F000H
                JAE     L_LC_DONE
                MOV     CS:P_THREE,1
                POP     DX
                RET
S_LONG_COUNT    ENDP

; Find the entry AX from P_CURSOR on. CF=0: DI is its offset, and the cursor
; is behind it. CF=1: none is left, or T_FAULT is set. T_BUSY must be held.
S_PHRASE_SCAN   PROC    NEAR
                PUSH    BX
                PUSH    CX
                PUSH    SI
L_PC_PAGE:
                MOV     BX,CS:P_CURSOR
                MOV     CX,CS:P_LIMIT
                CMP     BX,CX
                JAE     L_PC_NONE
                MOV     DI,BX
                AND     DI,0FC00H
                SUB     CX,DI
                CMP     CX,1024
                JBE     L_PC_SIZE
                MOV     CX,1024
L_PC_SIZE:
                CMP     DI,CS:P_PAGE
                JE      L_PC_CACHED
                PUSH    AX
                XOR     AX,AX
                MOV     SI,OFFSET T_CACHE
                CALL    S_PHRASE_MOVE
                CMP     AX,1
                POP     AX
                JNE     L_PC_FAILED
                MOV     CS:P_PAGE,DI
L_PC_CACHED:
                AND     BX,3FFH
L_PC_ENTRY:
                CMP     AX,WORD PTR CS:T_CACHE[BX]
                JE      L_PC_FOUND
                ADD     BX,4
                CMP     BX,CX
                JB      L_PC_ENTRY
                ADD     DI,1024
                MOV     CS:P_CURSOR,DI
                JMP     SHORT L_PC_PAGE
L_PC_FOUND:
                LEA     CX,[BX+DI+4]
                MOV     CS:P_CURSOR,CX
                MOV     DI,WORD PTR CS:T_CACHE[BX+2]
                CLC
                JMP     SHORT L_PC_DONE
L_PC_FAILED:
                MOV     CS:T_FAULT,1
L_PC_NONE:
                STC
L_PC_DONE:
                POP     SI
                POP     CX
                POP     BX
                RET
S_PHRASE_SCAN   ENDP

; Called after SPCZ.DAT is loaded. Borrow the table cache only during setup;
; raw pinyin lookups then use private stack words, not the staging buffer.
S_PHRASE_OPEN   PROC    NEAR
                PUSHF
                PUSH    AX
                PUSH    BX
                PUSH    CX
                PUSH    DX
                PUSH    SI
                PUSH    DI
                PUSH    BP
                PUSH    DS
                CLD
                CMP     CS:T_HANDLE,0
                JE      L_PO_DONE
                CMP     CS:D_PY,0
                JE      L_PO_DONE
                MOV     AX,CS:D_SPCZ
                OR      AX,AX
                JZ      L_PO_DONE
                MOV     DS,AX
                CMP     BYTE PTR DS:[0FH],0FFH
                JNE     L_PO_DONE
                MOV     AX,DS:[0]
                CMP     AX,16
                JBE     L_PO_DONE
                CMP     AX,DS:[6]
                JA      L_PO_DONE
                TEST    AX,1
                JNZ     L_PO_DONE
                MOV     CS:P_END,AX
                MOV     SI,16
                XOR     CX,CX
L_PO_COUNT:
                ADD     CX,4
                JC      L_PO_DONE
                ADD     SI,2
                CALL    S_PHRASE_NEXT
                CMP     SI,CS:P_END
                JB      L_PO_COUNT
                CALL    S_LONG_COUNT
                MOV     DX,CX
                DEC     DX
                MOV     CL,10
                SHR     DX,CL
                INC     DX
                MOV     AH,9
                CALL    CS:T_XMS
                CMP     AX,1
                JNE     L_PO_DONE
                MOV     CS:P_HANDLE,DX
                MOV     CS:T_BUSY,1
                MOV     CS:T_PAGE,-1
                MOV     SI,16
L_PO_GROUP:
                MOV     DI,SI
                LODSW
                CALL    S_A9A0
                CALL    S_PHRASE_PUT
                JC      L_PO_FREE
                CALL    S_PHRASE_NEXT
                CMP     SI,CS:P_END
                JB      L_PO_GROUP
                MOV     AX,CS:P_LONG
                ADD     AX,CS:P_CURSOR
                MOV     CS:P_LENGTH,AX
                CMP     CS:P_THREE,0
                JE      L_PO_LAST
                MOV     SI,CS:P_END
L_PO_THREE:
                CMP     SI,DS:[2]
                JAE     L_PO_MULTI
                CALL    S_LONG_PUT
                JC      L_PO_FREE
                JMP     SHORT L_PO_THREE
L_PO_MULTI:
                MOV     AX,CS:P_LONG
                ADD     AX,CS:P_CURSOR
                MOV     CS:P_THREE,AX
L_PO_LONG:
                CMP     SI,DS:[4]
                JAE     L_PO_LAST
                CALL    S_LONG_PUT
                JC      L_PO_FREE
L_PO_COMMA:
                LODSB
                CMP     AL,','
                JNE     L_PO_COMMA
                JMP     SHORT L_PO_LONG
L_PO_LAST:
                CALL    S_PHRASE_FLUSH
                JC      L_PO_FREE
                CMP     CS:P_THREE,0
                JNE     L_PO_UNLOCK
                MOV     CS:P_LONG,0
                JMP     SHORT L_PO_UNLOCK
L_PO_FREE:
                MOV     DX,CS:P_HANDLE
                MOV     AH,0AH
                CALL    CS:T_XMS
                MOV     CS:P_HANDLE,0
                MOV     CS:P_LONG,0
L_PO_UNLOCK:
                MOV     CS:T_BUSY,0
                MOV     CS:T_FAULT,0
L_PO_DONE:
                CMP     CS:P_HANDLE,0
                JE      L_PO_RESTORE
                MOV     AX,CS:D_SPCZ
                MOV     CS:P_SEG,AX
L_PO_RESTORE:
                POP     DS
                POP     BP
                POP     DI
                POP     SI
                POP     DX
                POP     CX
                POP     BX
                POP     AX
                POPF
                RET
S_PHRASE_OPEN   ENDP

; Enter where the original basic dictionary scanner starts. CF=0 completed
; two-character groups; CF=1 selects the original linear scanner.
; DS remains the dictionary; SI points to its three-character section.
S_PHRASE_SEARCH PROC    NEAR
                CMP     CS:P_HANDLE,0
                JE      L_PS_FALLBACK
                MOV     AX,DS
                CMP     AX,CS:P_SEG
                JNE     L_PS_FALLBACK
                CMP     CS:T_BUSY,0
                JNE     L_PS_FALLBACK
                MOV     AX,DS:[0]
                CMP     AX,CS:P_END
                JNE     L_PS_FALLBACK
                MOV     AX,CS:P_LENGTH
                MOV     CS:P_LIMIT,AX
                XOR     AX,AX
                CALL    S_PHRASE_LOCK
L_PS_ENTRY:
                MOV     AX,WORD PTR CS:D_2CC1
                CALL    S_PHRASE_SCAN
                JC      L_PS_DONE
                LEA     SI,[DI+2]
                MOV     BP,4
                XOR     DL,DL
L_PS_SECOND:
                CMP     SI,CS:P_END
                JAE     L_PS_ENTRY
                CALL    S_DICT_LODSW
                CMP     CS:T_FAULT,0
                JNE     L_PS_DONE
                TEST    AX,8080H
                JZ      L_PS_ENTRY
                CALL    S_A9A0
                CMP     AL,CS:D_2CC1+2
                JNE     L_PS_SKIP
                CMP     CS:D_2CC1+3,'?'
                JE      L_PS_MATCH
                CMP     AH,CS:D_2CC1+3
                JNE     L_PS_SKIP
L_PS_MATCH:
                CALL    S_A990
L_PS_SKIP:
                ADD     DL,2
                JMP     SHORT L_PS_SECOND
L_PS_DONE:
                MOV     SI,CS:P_END
                MOV     BP,4
                XOR     DL,DL
                MOV     CS:T_BUSY,0
                CLC
                RET
L_PS_FALLBACK:
                STC
                RET
S_PHRASE_SEARCH ENDP

; Borrow the table cache for a scan that starts at the entry AX.
S_PHRASE_LOCK   PROC    NEAR
                MOV     CS:P_CURSOR,AX
                MOV     CS:T_BUSY,1
                MOV     AX,-1
                MOV     CS:T_PAGE,AX
                MOV     CS:P_PAGE,AX
                RET
S_PHRASE_LOCK   ENDP

; The sections of three and more characters. CF=1 selects the linear scanner.
S_LONG_SEARCH   PROC    NEAR
                MOV     AX,CS:P_LONG
                OR      AX,AX
                JZ      L_LS_FALLBACK
                MOV     CX,DS
                CMP     CX,CS:P_SEG
                JNE     L_LS_FALLBACK
                CMP     CS:T_BUSY,0
                JNE     L_LS_FALLBACK
                MOV     CS:P_LIMIT,AX
                MOV     AX,CS:P_THREE
                CMP     CS:D_2CC1+3,'`'         ; only three characters
                JNE     L_LS_START
                MOV     CS:P_LIMIT,AX
                MOV     AX,CS:P_LENGTH
L_LS_START:
                CALL    S_PHRASE_LOCK
                XOR     BX,BX
                XOR     SI,SI
                MOV     CL,5
L_LS_KEY:
                MOV     AL,CS:D_2CC1[SI]
                XOR     AL,60H                  ; an initial is 60h-7Fh
                TEST    AL,0E0H
                JNZ     L_LS_DONE
                OR      BL,AL
                ROR     BX,CL
                INC     SI
                CMP     SI,3
                JB      L_LS_KEY
L_LS_NEXT:
                MOV     AX,BX
                CALL    S_PHRASE_SCAN
                JC      L_LS_DONE
                LEA     SI,[DI+6]
                MOV     BP,6
                PUSH    BX
                CMP     CS:D_2CC1+3,'`'
                JE      L_LS_MATCH
                CALL    S_A980                  ; to the comma
                LEA     BX,[SI-2]
                CALL    S_DICT_WORD
                CALL    S_A9B0
                CMP     AL,CS:D_2CC1+3
                JNE     L_LS_SKIP
L_LS_MATCH:
                CALL    S_A990
L_LS_SKIP:
                POP     BX
                CMP     CS:T_FAULT,0
                JE      L_LS_NEXT
L_LS_DONE:
                MOV     CS:T_BUSY,0
                CLC
                RET
L_LS_FALLBACK:
                STC
                RET
S_LONG_SEARCH   ENDP
