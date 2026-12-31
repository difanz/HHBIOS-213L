include TEXTGEOM.INC
include abi.inc
extrn syscall TextIsFrame:near

; ES:BX = cell, DX = row/column. Preserve registers and return ZF=1 for
; frame geometry. The upper halves are preserved in 386/Pentium builds.
S_CORNER proc near
    ; Most cells are Hanzi bytes. Answer those here: the C boundary alone
    ; costs more than this test. Every byte that can reach a nonzero answer
    ; in TextIsFrame must still go to corner_ask.
    push ax
    mov al,es:[bx]
    cmp al,0b7h
    jb corner_no
    cmp al,0ddh
    jae corner_half
    cmp al,0dah
    ja corner_no
    IFDEF XR_TRACK
    cmp dl,78                   ; stay on the page and on this row
    jae corner_near
    cmp byte ptr es:[bx+2],'['
    je corner_tree
    cmp byte ptr es:[bx+4],'['
    jne corner_near
corner_tree:
    mov cs:D_XRFAR,1            ; a branch may look along its whole column
corner_near:
    ENDIF
    cmp al,0c4h
    je corner_ask
    cmp al,0cdh
    je corner_ask
    cmp dl,79
    jae corner_left
    mov ah,es:[bx+2]
    cmp ah,0c4h
    je corner_ask
    cmp ah,0cdh
    je corner_ask
    cmp ah,12h
    je corner_ask
corner_left:
    or dl,dl
    jz corner_no
    mov ah,es:[bx-2]
    cmp ah,0c4h
    je corner_ask
    cmp ah,0cdh
    je corner_ask
corner_no:
    or al,0ffh                  ; ZF=0
    pop ax
    ret
corner_half:
    cmp al,0deh
    ja corner_no
    or dh,dh
    jz corner_no
    cmp dh,XR_LASTROW
    jae corner_no
    cmp al,es:[bx-160]
    jne corner_no
    cmp al,es:[bx+160]
    jne corner_no
    IFDEF XR_TRACK
    mov cs:D_XRFAR,1            ; its cap can be any number of rows away
    ENDIF
corner_ask:
    pop ax
    save_c_regs
    xor cx,cx
    mov cl,XR_LASTROW
    call TextIsFrame
    cmp ax,1
    restore_c_regs
    ret
S_CORNER endp
