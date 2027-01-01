include TEXTGEOM.INC
include abi.inc
extrn syscall TextIsFrame:near
extrn syscall _TextCorners:byte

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
    jb corner_lines
    jmp corner_half
corner_lines:
    cmp al,0dah
    ja corner_no
    cmp dl,78                   ; stay on the page and on this row
    jae corner_near
    cmp byte ptr es:[bx+2],'['
    je corner_tree
    cmp byte ptr es:[bx+4],'['
    jne corner_near
corner_tree:
    mov cs:D_XRFAR,1            ; a branch may look along its whole column
    jmp corner_ask
corner_near:
    ; A corner needs its own bar beside it, and a bar needs such a corner.
    push cx
    push si
    call corner_kind
    jz corner_bar
    mov al,0c4h
    test ah,4                   ; kDoubleBar
    jz corner_side
    mov al,0cdh
corner_side:
    test ah,1                   ; kBarRight
    jz corner_bar_left
    cmp dl,79
    jae corner_alone
    cmp al,es:[bx+2]
    je corner_joined
    jmp short corner_alone
corner_bar_left:
    or dl,dl
    jz corner_alone
    cmp al,es:[bx-2]
    je corner_joined
    jmp short corner_alone
corner_bar:
    mov cl,8                    ; kCorner
    cmp al,0c4h
    je corner_bar_ends
    mov cl,8+4
    cmp al,0cdh
    jne corner_alone
corner_bar_ends:
    cmp dl,79
    jae corner_bar_start
    mov al,es:[bx+2]
    call corner_kind
    and ah,8+4+1
    cmp ah,cl
    je corner_joined
corner_bar_start:
    or dl,dl
    jz corner_alone
    inc cx                      ; kBarRight
    mov al,es:[bx-2]
    call corner_kind
    and ah,8+4+1
    cmp ah,cl
    je corner_joined
corner_alone:
    pop si
    pop cx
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
    mov cs:D_XRFAR,1            ; its cap can be any number of rows away
    jmp short corner_ask
corner_joined:
    pop si
    pop cx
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

; AH = flags of the corner AL, and ZF=1 if it is none. Uses SI.
corner_kind proc near
    xor ah,ah
    cmp al,0b7h
    jb corner_kind_done
    cmp al,0dah
    ja corner_kind_done
    mov si,ax
    mov ah,cs:_TextCorners[si-0b7h]
corner_kind_done:
    or ah,ah
    ret
corner_kind endp
