; Bank selection stays in C. These USE16 loops operate entirely within one
; mapped window and retain the near cdecl ABI of the resident driver.
.model tiny,c
.code
.386
extrn display_pitch:word, framebuffer:word

; Text and shadow memory use ordinary loads/stores, not VGA latch copies.
; Move pairs of cells together, choosing direction for overlapping ranges.
public move_cells
move_cells proc near
    push bp
    mov bp,sp
    pushad
    push ds
    push es
    pushf
    les bx,[bp+4]
    mov ax,es
    mov ds,ax
    mov di,[bp+8]
    shl di,1
    add di,bx
    mov si,[bp+10]
    shl si,1
    add si,bx
    mov cx,[bp+12]
    jcxz move_cells_done
    cmp di,si
    je move_cells_done
    jb move_cells_forward
    mov ax,cx
    shl ax,1
    add si,ax
    add di,ax
    sub si,2
    sub di,2
    std
    shr cx,1
    jnc move_cells_backward
    movsw
move_cells_backward:
    sub si,2
    sub di,2
    rep movsd
    jmp short move_cells_done
move_cells_forward:
    cld
    shr cx,1
    rep movsd
    jnc move_cells_done
    movsw
move_cells_done:
    popf
    pop es
    pop ds
    popad
    pop bp
    ret
move_cells endp

public fill_cells
fill_cells proc near
    push bp
    mov bp,sp
    pushad
    push es
    pushf
    les di,[bp+4]
    mov ax,[bp+8]
    movzx eax,ax
    mov edx,eax
    shl eax,16
    or eax,edx
    mov cx,[bp+10]
    cld
    shr cx,1
    rep stosd
    jnc fill_cells_done
    stosw
fill_cells_done:
    popf
    pop es
    popad
    pop bp
    ret
fill_cells endp

; One strip collects a run of cells as packed 1-bpp rows, then reaches the
; screen once. Glyph bits therefore never read video memory.
;
; raster_compose(source, pitch, bit, destination, stride, bit, width, rows)
; ORs WIDTH pixels per row into a cleared strip. Both bit offsets are 0..7 and
; WIDTH is at most 24, so a rotated row stays inside one dword.
public raster_compose
raster_compose proc near
    push bp
    mov bp,sp
    push si
    push di
    push bx
    mov si,[bp+4]
    mov di,[bp+10]
    mov cx,32
    sub cx,[bp+16]
    or edx,-1
    shl edx,cl
    mov cx,[bp+8]
    shr edx,cl                  ; source pixels, leftmost in bit 31
    mov ax,cx
    mov cx,[bp+14]
    cmp ax,cx
    ja compose_measure
    mov ax,cx
compose_measure:
    sub cx,[bp+8]               ; ROR count; negative wraps modulo the size
    mov ch,[bp+18]              ; rows; ROR uses only CL
    mov bx,[bp+12]
    add ax,[bp+16]
    mov bp,[bp+6]
    cmp ax,16
    jbe compose_words
compose_dword:
    mov eax,[si]
    add si,bp
    xchg al,ah
    rol eax,16
    xchg al,ah
    and eax,edx
    jz compose_dword_blank
    ror eax,cl
    xchg al,ah
    rol eax,16
    xchg al,ah
    or [di],eax
compose_dword_blank:
    add di,bx
    dec ch
    jnz compose_dword
    jmp short compose_done
compose_words:
    shr edx,16
    xchg dl,dh                  ; mask in memory order
    and cl,15
compose_word:
    mov ax,[si]
    add si,bp
    and ax,dx
    jz compose_word_blank
    xchg al,ah
    ror ax,cl
    xchg al,ah
    or [di],ax
compose_word_blank:
    add di,bx
    dec ch
    jnz compose_word
compose_done:
    pop bx
    pop di
    pop si
    pop bp
    ret
raster_compose endp

; Planar store for one strip rectangle inside the mapped window:
; raster_store(source, offset, rows, bytes, edge masks, attribute, stride).
; Planes whose ink and paper agree take the set/reset color. The others take
; the bits or their complement, so most color pairs need one pass and only
; partial edge bytes load the latches.
public raster_store
raster_store proc near
    push bp
    mov bp,sp
    sub sp,8
    push si
    push di
    push bx
    push es
    mov es,framebuffer
    cld
    mov cl,[bp+14]
    mov ch,cl
    and cl,15                   ; ink
    shr ch,4                    ; paper
    mov dx,3ceh
    mov ah,cl
    xor al,al
    out dx,ax
    mov ah,cl
    xor ah,ch
    not ah
    and ah,15
    mov bl,ah                   ; planes with one color
    mov al,1
    out dx,ax
    mov al,ch
    not al
    and al,cl                   ; planes that take the bits
    not cl
    and ch,cl                   ; planes that take their complement
    mov [bp-2],ch
    or al,al
    jnz store_bits
    or ch,ch
    jnz store_inverse_only
store_bits:
    or al,bl
    xor bl,bl
    mov ah,al
    push bx
    xor ebx,ebx
    call store_pass
    pop bx
store_inverse_only:
    mov ah,[bp-2]
    or ah,ah
    jz store_done
    or ah,bl
    or ebx,-1
    call store_pass
store_done:
    mov dx,3ceh
    mov ax,1
    out dx,ax
    mov dx,3c4h
    mov ax,0f02h
    out dx,ax
    pop es
    pop bx
    pop di
    pop si
    mov sp,bp
    pop bp
    ret

; AH = map mask, EBX = 0 or -1 to exclusive-or with the bits.
store_pass:
    mov dx,3c4h
    mov al,2
    out dx,ax
    mov dx,3ceh
    mov si,[bp+4]
    mov di,[bp+6]
    mov cx,[bp+10]
    mov ah,[bp+12]
    cmp ah,0ffh
    je store_left_done
    call store_edge
    inc si
    inc di
    dec cx
store_left_done:
    mov ah,[bp+13]
    cmp ah,0ffh
    je store_middle
    dec cx
    push si
    push di
    add si,cx
    add di,cx
    call store_edge
    pop di
    pop si
store_middle:
    or cx,cx
    jz store_pass_done
    mov ax,[bp+16]
    sub ax,cx
    mov [bp-4],ax               ; source and destination row steps
    mov ax,display_pitch
    sub ax,cx
    mov [bp-6],ax
    mov dx,cx
    and dx,3
    shr cx,2
    mov [bp-8],cx
    mov ax,[bp+8]
    or bl,bl
    jnz store_not_row
store_row:
    mov cx,[bp-8]
    rep movsd
    mov cx,dx
    rep movsb
    add si,[bp-4]
    add di,[bp-6]
    dec ax
    jnz store_row
    jmp short store_pass_done
store_not_row:
    push ax
    mov cx,[bp-8]
    jcxz store_not_tail
store_not_dword:
    lodsd
    xor eax,ebx
    stosd
    dec cx
    jnz store_not_dword
store_not_tail:
    mov cx,dx
    jcxz store_not_next
store_not_byte:
    lodsb
    xor al,bl
    stosb
    dec cx
    jnz store_not_byte
store_not_next:
    pop ax
    add si,[bp-4]
    add di,[bp-6]
    dec ax
    jnz store_not_row
store_pass_done:
    ret

; One partial column. AH = bit mask, DX = 3CEh. Restores the full mask.
store_edge:
    push cx
    push si
    push di
    mov al,8
    out dx,ax
    mov cx,[bp+8]
store_edge_row:
    mov al,[si]
    xor al,bl
    mov ah,es:[di]
    mov es:[di],al
    add si,[bp+16]
    add di,display_pitch
    dec cx
    jnz store_edge_row
    mov ax,0ff08h
    out dx,ax
    pop di
    pop si
    pop cx
    ret
raster_store endp

; Forward, non-overlapping spans, at most 64 KiB. Plane selection is owned
; by the caller. Wide accesses are safe in VGA write mode zero only.
public raster_copy
raster_copy proc near
    push bp
    mov bp,sp
    pushad
    push ds
    push es
    les di,[bp+4]
    lds si,[bp+8]
    mov cx,[bp+12]
    mov bx,cx
    shr cx,2
    cld
    rep movsd
    mov cx,bx
    and cx,3
    rep movsb
    pop es
    pop ds
    popad
    pop bp
    ret
raster_copy endp

; VGA write mode one copies all four latches together. Each byte read must
; be immediately followed by its byte write; MOVSW/MOVSD would lose latches.
public raster_latches
raster_latches proc near
    push bp
    mov bp,sp
    pushad
    push ds
    push es
    mov ax,framebuffer
    mov ds,ax
    mov es,ax
    mov di,[bp+4]
    mov si,[bp+6]
    mov cx,[bp+8]
    mov dx,3c4h
    mov ax,0f02h
    out dx,ax
    mov dx,3ceh
    mov ax,0105h
    out dx,ax
    cld
    rep movsb
    mov ax,0005h
    out dx,ax
    pop es
    pop ds
    popad
    pop bp
    ret
raster_latches endp
_TEXT ends

DIRECT_TEXT segment para public 'DIRECT'
DGROUP group DIRECT_TEXT
assume cs:DGROUP,ds:DGROUP,ss:DGROUP
; Direct color. raster_lut holds four 16-bit pixels for a nibble, or two
; 32-bit pixels for a bit pair, in eight bytes each.
;
; raster_expand(source, destination, bytes): eight 32-bit pixels per strip byte.
public raster_lut, raster_lut_key, line_pixels
raster_lut_key dw 0ffffh
raster_lut db 128 dup (0)
; One expanded scanline of 1280 bytes, plus the unused end of its last byte.
; The windowed copy of vesa_lfb.asm borrows it between lines.
line_pixels db 1308 dup (0)
public raster_expand
raster_expand proc near
    push bp
    mov bp,sp
    push si
    push di
    push bx
    mov si,[bp+4]
    mov di,[bp+6]
    mov cx,[bp+8]
    xor bx,bx
expand_32:
    mov ah,4
    mov al,[si]
    inc si
expand_pair:
    rol al,2
    mov bl,al
    and bl,3
    shl bl,3
    mov edx,dword ptr raster_lut[bx]
    mov [di],edx
    mov edx,dword ptr raster_lut[bx+4]
    mov [di+4],edx
    add di,8
    dec ah
    jnz expand_pair
    dec cx
    jnz expand_32
    pop bx
    pop di
    pop si
    pop bp
    ret
raster_expand endp

; raster_expand16(source, far destination, width, rows, source stride, pitch):
; 16-bit pixels, straight into the mapped window or into line_pixels. Rows
; without ink, common in and between lines of text, are one REP STOSD.
expand_source dw 0
expand_line dw 0
expand_rows dw 0
public raster_expand16
raster_expand16 proc near
    push bp
    mov bp,sp
    pushad
    push es
    cld
    mov ax,[bp+12]
    mov expand_rows,ax
    mov si,[bp+4]
    les di,[bp+6]
    xor ebx,ebx
expand_row:
    mov expand_source,si
    mov expand_line,di
    mov cx,[bp+10]
    add cx,31
    shr cx,5
expand_scan:
    cmp dword ptr [si],0
    jne expand_ink
    add si,4
    dec cx
    jnz expand_scan
    mov cx,[bp+10]
    mov eax,dword ptr raster_lut
    shr cx,1
    rep stosd
    jnc expand_blank_done
    stosw
expand_blank_done:
    jmp expand_next
expand_ink:
    mov si,expand_source
    mov cx,[bp+10]
    push bp
    xor ebp,ebp
    mov bp,offset raster_lut
    mov dx,cx
    and dx,7                    ; pixels in a last, partial byte
    push dx
    xor edx,edx
    shr cx,3
    jz expand_tail
expand_byte:
    mov bl,[si]
    inc si
    mov dl,bl
    shr dl,4
    and bl,15
    mov eax,ds:[ebp+edx*8]
    stosd
    mov eax,ds:[ebp+edx*8+4]
    stosd
    mov eax,ds:[ebp+ebx*8]
    stosd
    mov eax,ds:[ebp+ebx*8+4]
    stosd
    dec cx
    jnz expand_byte
expand_tail:
    pop cx
    jcxz expand_row_done
    mov bl,[si]
    mov dl,bl
    shr dl,4
    and bl,15
    test cl,4
    jz expand_tail_nibble
    mov eax,ds:[ebp+edx*8]
    stosd
    mov eax,ds:[ebp+edx*8+4]
    stosd
    mov dl,bl
expand_tail_nibble:
    mov eax,ds:[ebp+edx*8]
    test cl,2
    jz expand_tail_pixel
    stosd
    mov eax,ds:[ebp+edx*8+4]
expand_tail_pixel:
    test cl,1
    jz expand_row_done
    stosw
expand_row_done:
    pop bp
expand_next:
    mov si,expand_source
    add si,[bp+14]
    mov di,expand_line
    add di,[bp+16]
    dec expand_rows
    jnz expand_row
    pop es
    popad
    pop bp
    ret
raster_expand16 endp
DIRECT_TEXT ends
end
