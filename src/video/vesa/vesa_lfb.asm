; Direct-color framebuffer for a resident 16-bit TSR.
; Everything the console draws is built in conventional memory and stored
; through the 64 KiB window in real mode. A flat 4 GB data segment is entered
; for one copy or fill only where that window cannot serve: a mode without
; one, and the long video-to-video moves of a scroll. Copies stay at or below
; 4096 bytes so interrupts are off for one chunk. With CR0.PE already set
; (EMM386, JEMM) the window serves those moves too.
; Real-mode callers run with DS = CS. Protected-mode code uses CS overrides.
.model tiny,c
.386p
.code
; Queried in every mode; the rest is resident only for direct color.
public lfb_bytes
lfb_bytes dd 0
_TEXT ends
DIRECT_TEXT segment para public 'DIRECT'
DGROUP group DIRECT_TEXT
assume cs:DGROUP,ds:DGROUP,ss:DGROUP

public lfb_load, lfb_a20, linear_prepare, linear_use_bank
public linear_row, linear_hline, linear_palette, linear_bpp_bytes, cur_bank
public linear_move, linear_window, linear_cursor, linear_pixel, linear_read
public linear_text_isolated, linear_bind_text
public note_direct_window, direct_lfb_ok
public have_bank, linear_bind_v86

extrn active:byte, display_pitch:word, viewport_x:word, viewport_y:word
extrn font_width:word, pixel_scale:word, raster_height:word, text_rows:word
extrn font_body_height:word, screen:byte, begin_draw:near, end_draw:near
extrn banked_text:byte, page_bytes:word, page_count:word, plane_bytes:dword
extrn raster_lut_key:word, pan_line:word, line_pixels:byte
extrn old10:dword, bank_step:word

op     dw 0
dest   dd 0
src    dd 0
cnt    dw 0
nbytes dw 0
color  dd 0
pixsz  dw 2
counting db 0
probe  dd 0
line_bytes dw 0
origin dd 0
pix    dd 0
text_saved dw 0
linear_bpp_bytes db 2
linear_xor_mask dd 0
linear_palette dd 16 dup (0)
win_far dd 0
have_bank db 0
have_lfb db 0
cur_bank dw 0ffffh
boff dd 0
soff dd 0
rgb db 000h,000h,000h, 000h,000h,0aah, 000h,0aah,000h, 000h,0aah,0aah
    db 0aah,000h,000h, 0aah,000h,0aah, 0aah,055h,000h, 0aah,0aah,0aah
    db 055h,055h,055h, 055h,055h,0ffh, 055h,0ffh,055h, 055h,0ffh,0ffh
    db 0ffh,055h,055h, 0ffh,055h,0ffh, 0ffh,0ffh,055h, 0ffh,0ffh,0ffh

gdt       dq 0
gdt_code  dw 0ffffh, 0, 9a00h, 0
gdt_data  dw 0ffffh, 0, 9200h, 00cfh
gdt_end   label byte
gdtr      dw gdt_end - gdt - 1
          dd 0

; ESI/EDI/ECX are set by flat_pm. DF is clear.
pm_copy:
    mov edx,ecx
    shr ecx,2
    jz pm_tail
    db 67h,66h,0f3h,0a5h
pm_tail:
    mov ecx,edx
    and ecx,3
    jz pm_done
    db 67h,0f3h,0a4h
pm_done:
    jmp pm_exit

; BL is 3 to store or 5 to xor. EDI/ECX preset. Pixels are packed.
pm_paint:
    mov eax,cs:color
    jecxz pm_done
    cmp bl,5
    je pm_xor
    cmp byte ptr cs:pixsz,2
    jne pm_stosd
    db 67h,0f3h,0abh
    jmp pm_exit
pm_stosd:
    db 67h,66h,0f3h,0abh
    jmp pm_exit
pm_xor:
    movzx edx,word ptr cs:pixsz
pm_xloop:
    jecxz pm_done
    cmp dl,2
    jne pm_x32
    xor [edi],ax
    jmp short pm_xstep
pm_x32:
    xor [edi],eax
pm_xstep:
    add edi,edx
    dec ecx
    jmp pm_xloop

flat_pm:
    mov ax,10h
    mov ds,ax
    mov es,ax
    cld
    mov bx,cs:op
    mov edi,cs:dest
    mov esi,cs:src
    movzx ecx,word ptr cs:cnt
    cmp bx,1
    je pm_copy
    cmp bx,3
    je pm_paint
    cmp bx,5
    je pm_paint
    jmp pm_exit

pm_exit:
    mov eax,cr0
    and al,0feh
    mov cr0,eax
    db 0eah
    dw offset flat_back
flat_cs_slot dw 0
saved_ss dw 0

flat_run proc near
    push si
    push di
    push ds
    pushf
    cli
    mov cs:saved_ss,ss
    smsw ax
    test al,1
    jnz flat_denied
    pushad
    mov ax,cs
    mov word ptr cs:flat_cs_slot,ax
    movzx ebx,ax
    shl ebx,4
    mov eax,ebx
    add eax,offset gdt
    mov dword ptr cs:gdtr+2,eax
    mov word ptr cs:gdt_code+2,bx
    shr ebx,16
    mov byte ptr cs:gdt_code+4,bl
    mov byte ptr cs:gdt_code+7,bh
    lgdt fword ptr cs:gdtr
    mov eax,cr0
    or al,1
    mov cr0,eax
    db 0eah
    dw offset flat_pm
    dw 8
flat_back:
    mov ax,cs
    mov ds,ax
    mov ax,cs:saved_ss
    mov ss,ax
    mov ax,cs:nbytes
    add word ptr cs:lfb_bytes,ax
    adc word ptr cs:lfb_bytes+2,0
    popad
    mov ax,1
    jmp short flat_leave
flat_denied:
    xor ax,ax
flat_leave:
    popf
    pop ds
    pop di
    pop si
    ret
flat_run endp

lfb_load proc near
    push bp
    mov bp,sp
    cmp word ptr [bp+10],4096
    ja load_no
    mov eax,[bp+4]
    mov src,eax
    movzx eax,word ptr [bp+8]
    mov edx,cs
    shl edx,4
    add eax,edx
    mov dest,eax
    mov ax,[bp+10]
    mov cnt,ax
    mov nbytes,0
    mov op,1
    call flat_run
    jmp short load_out
load_no:
    xor ax,ax
load_out:
    pop bp
    ret
lfb_load endp

lfb_a20 proc near
    pushf
    cli
    mov ax,2401h
    int 15h
    in al,92h
    or al,2
    and al,0feh
    out 92h,al
    popf
    ret
lfb_a20 endp

; AL = value, BL = field size, BH = position. Result in EAX.
pack_ch proc near
    push cx
    mov cl,8
    sub cl,bl
    jbe pack_full
    shr al,cl
pack_full:
    movzx eax,al
    mov cl,bl
    mov edx,1
    shl edx,cl
    dec edx
    and eax,edx
    mov cl,bh
    shl eax,cl
    pop cx
    ret
pack_ch endp

linear_prepare proc near
    push si
    push di
    push bp
    mov al,2
    cmp byte ptr screen+16,32
    jne prep_bpp
    mov al,4
prep_bpp:
    mov linear_bpp_bytes,al
    mov si,offset rgb
    xor di,di
prep_color:
    mov dword ptr pix,0
    xor bp,bp
prep_channel:
    mov al,[si]
    inc si
    mov bl,byte ptr screen+18[bp]
    mov bh,byte ptr screen+19[bp]
    call pack_ch
    or pix,eax
    add bp,2
    cmp bp,6
    jb prep_channel
    mov bx,di
    shl bx,2
    mov eax,pix
    mov linear_palette[bx],eax
    inc di
    cmp di,16
    jb prep_color
    mov eax,dword ptr linear_palette+60
    mov linear_xor_mask,eax
    mov eax,dword ptr screen+24
    mov edx,eax
    add edx,plane_bytes
    or eax,edx
    test eax,100000h
    jz prep_done
    call lfb_a20
prep_done:
    mov raster_lut_key,0ffffh
    pop bp
    pop di
    pop si
    ret
linear_prepare endp

linear_use_bank proc near
    mov banked_text,1
    mov ax,32768
    xor dx,dx
    div page_bytes
    or ax,ax
    jnz use_pages
    mov ax,1
use_pages:
    mov page_count,ax
    cmp text_rows,25
    jbe use_read
    cmp ax,2
    jae use_read
    xor ax,ax
    ret
use_read:
    call direct_lfb_ok
    or ax,ax
    jnz use_linear
    inc ax                      ; the window serves everything
    ret
use_linear:
    push 4
    push offset pix
    push dword ptr screen+24
    call lfb_load
    add sp,8
    ret
linear_use_bank endp

; AX = 1 when PhysBasePtr is usable: recorded at install and PE still clear.
direct_lfb_ok proc near
    cmp have_lfb,0
    je dlo_no
    smsw ax
    test al,1
    jnz dlo_no
    mov ax,1
    ret
dlo_no:
    xor ax,ax
    ret
direct_lfb_ok endp

; far_off, far_seg, bank, lfb. PE at install drops the linear map.
note_direct_window proc near
    push bp
    mov bp,sp
    mov dword ptr win_far,0
    cmp word ptr [bp+8],0
    je ndw_flag
    mov ax,[bp+4]
    mov word ptr win_far,ax
    mov ax,[bp+6]
    mov word ptr win_far+2,ax
ndw_flag:
    mov al,byte ptr [bp+8]
    mov have_bank,al
    mov al,byte ptr [bp+10]
    mov have_lfb,al
    smsw ax
    test al,1
    jz ndw_only
    mov have_lfb,0
ndw_only:
    mov cur_bank,0ffffh
    pop bp
    ret
note_direct_window endp

; Sticky B800, no linear alias read. 43/50 rows still need that read.
linear_bind_v86 proc near
    cmp have_bank,0
    je lbv_no
    call text_ram
    jc lbv_no
    mov banked_text,0
    mov page_count,1
    cmp text_rows,25
    ja lbv_no
    mov ax,1
    ret
lbv_no:
    xor ax,ax
    ret
linear_bind_v86 endp

; AX = 0 linear, 1 bank, 2 fail. Fills always prefer the window. PE is
; checked on every move so a later V86 entry cannot take the flat selector.
route_mem proc near
    cmp have_bank,0
    je rm_lin
    cmp op,1
    jne rm_bank
    cmp have_lfb,0
    je rm_bank
    smsw ax
    test al,1
    jnz rm_bank
rm_flat:
    xor ax,ax
    ret
rm_bank:
    mov ax,1
    ret
rm_lin:
    smsw ax
    test al,1
    jz rm_flat
    mov ax,2
    ret
route_mem endp

; DX = granularity position. Far-call WinFuncPtr, else the saved INT 10h.
set_win proc near
    cmp dx,cur_bank
    je sw_ok
    pusha
    push ds
    push es
    mov ax,word ptr win_far
    or ax,word ptr win_far+2
    pushf
    mov ax,4f05h
    xor bx,bx
    mov bl,byte ptr screen+14
    popf
    jz sw_bios
    call dword ptr win_far
    jmp short sw_cmp
sw_bios:
    pushf
    call dword ptr old10
sw_cmp:
    cmp ax,004fh
    pop es
    pop ds
    popa
    jne sw_bad
    mov cur_bank,dx
sw_ok:
    clc
    ret
sw_bad:
    stc
    ret
set_win endp

; boff is the byte offset from PhysBasePtr. ES:DI addresses that byte.
bank_place proc near
    push eax
    push dx
    mov ax,word ptr boff+2
    mul bank_step
    test dx,dx
    jnz bpl_bad
    mov dx,ax
    call set_win
    jc bpl_bad
    mov es,word ptr screen+6
    mov di,word ptr boff
    pop dx
    pop eax
    clc
    ret
bpl_bad:
    pop dx
    pop eax
    stc
    ret
bank_place endp

; CX = pixels of `color`. Does not add lfb_bytes or clobber SI.
bank_fill_px proc near
    push bx
    push dx
bf_loop:
    jcxz bf_ok
    push cx
    call bank_place
    pop cx
    jc bf_bad
    mov ax,di
    neg ax
    cmp byte ptr pixsz,2
    jne bf_p4
    shr ax,1
    jnz bf_lim
    mov ax,32768
    jmp short bf_lim
bf_p4:
    shr ax,2
    jnz bf_lim
    test di,di
    jnz bf_bad
    mov ax,16384
bf_lim:
    test ax,ax
    jz bf_bad
    cmp ax,cx
    jbe bf_use
    mov ax,cx
bf_use:
    mov bx,ax
    sub cx,bx
    push cx
    movzx ecx,bx
    cld
    cmp byte ptr pixsz,2
    jne bf_d32
    mov ax,word ptr color
    rep stosw
    jmp short bf_add
bf_d32:
    mov eax,color
    rep stosd
bf_add:
    movzx eax,bx
    movzx edx,pixsz
    mul edx
    add boff,eax
    pop cx
    jmp bf_loop
bf_ok:
    pop dx
    pop bx
    clc
    ret
bf_bad:
    pop dx
    pop bx
    stc
    ret
bank_fill_px endp

bank_xor_px proc near
    push dx
bx_loop:
    jcxz bx_ok
    push cx
    call bank_place
    pop cx
    jc bx_bad
    mov ax,di
    neg ax
    jnz bx_room
    mov ax,0ffffh
bx_room:
    cmp ax,pixsz
    jb bx_bad
    cmp byte ptr pixsz,2
    jne bx_32
    mov ax,word ptr color
    xor es:[di],ax
    add word ptr boff,2
    adc word ptr boff+2,0
    jmp short bx_next
bx_32:
    mov eax,color
    xor dword ptr es:[di],eax
    add dword ptr boff,4
bx_next:
    dec cx
    jmp bx_loop
bx_ok:
    pop dx
    clc
    ret
bx_bad:
    pop dx
    stc
    ret
bank_xor_px endp

; AX = request, DI = window offset (0 means a full 64 KiB). AX = bytes that fit.
win_room proc near
    mov bx,di
    neg bx
    jnz wr_lim
    mov bx,ax
    jmp short wr_min
wr_lim:
    cmp ax,bx
    jbe wr_min
    mov ax,bx
wr_min:
    test ax,ax
    jz wr_no
    clc
    ret
wr_no:
    stc
    ret
win_room endp

; CX = bytes. counting = 0 reads the window into the linear dest buffer.
; Otherwise both ends are framebuffer offsets, and line_pixels carries the
; bytes between two window positions. Selecting them is a BIOS call, trapped
; under EMM386, so a chunk is as long as that buffer allows.
MOVE_BYTES equ 1280
bank_move proc near
    push bx
    push si
    push di
    push es
    push bp
    mov eax,src
    sub eax,dword ptr screen+24
    mov soff,eax
    mov eax,dest
    mov pix,eax                 ; a read stores through a copy of dest
    cmp counting,0
    je bm_read
    sub eax,dword ptr screen+24
    mov boff,eax
bm_pair:
    test cx,cx
    jz bm_ok
    push cx
    mov ax,cx
    cmp ax,MOVE_BYTES
    jbe bm_pa
    mov ax,MOVE_BYTES
bm_pa:
    mov di,word ptr soff
    call win_room
    jc bm_pop
    mov di,word ptr boff
    call win_room
    jc bm_pop
    mov bp,ax
    mov eax,boff
    mov pix,eax
    mov eax,soff
    mov boff,eax
    call bank_place
    mov eax,pix
    mov boff,eax
    jc bm_pop
    push ds
    push es
    pop ds
    push cs
    pop es
    mov si,di
    mov di,offset line_pixels
    call bank_copy
    pop ds
    call bank_place
    jc bm_pop
    mov si,offset line_pixels
    call bank_copy
    movzx eax,bp
    add soff,eax
    add boff,eax
    pop cx
    sub cx,bp
    jmp bm_pair
bm_read:
    test cx,cx
    jz bm_ok
    mov eax,soff
    mov boff,eax
    call bank_place
    jc bm_bad
    mov ax,cx
    call win_room
    jc bm_bad
    mov bp,ax
    push cx
    push ds
    mov si,di
    mov eax,pix                 ; before DS leaves the driver
    push es
    pop ds
    mov di,ax
    and di,0fh
    shr eax,4
    mov es,ax
    call bank_copy
    pop ds
    movzx eax,bp
    add soff,eax
    add pix,eax
    pop cx
    sub cx,bp
    jmp bm_read
bm_pop:
    pop cx
bm_bad:
    pop bp
    pop es
    pop di
    pop si
    pop bx
    xor ax,ax
    ret
bm_ok:
    pop bp
    pop es
    pop di
    pop si
    pop bx
    mov ax,1
    ret
bank_move endp

; DS:SI to ES:DI, BP bytes. Uses CX.
bank_copy proc near
    cld
    mov cx,bp
    shr cx,2
    rep movsd
    mov cx,bp
    and cx,3
    rep movsb
    ret
bank_copy endp

bank_chunk proc near
    mov eax,dest
    sub eax,dword ptr screen+24
    mov boff,eax
    mov cx,cnt
    cmp op,5
    je bk_xor
    call bank_fill_px
    jmp short bk_flag
bk_xor:
    call bank_xor_px
bk_flag:
    jc bk_no
    mov ax,nbytes
    add word ptr lfb_bytes,ax
    adc word ptr lfb_bytes+2,0
    mov ax,1
    ret
bk_no:
    xor ax,ax
    ret
bank_chunk endp

chunk_pix proc near
    push si
cp_loop:
    jcxz cp_ok
    mov ax,cx
    cmp ax,1024
    jbe cp_n
    mov ax,1024
cp_n:
    mov cnt,ax
    mul pixsz
    jc cp_bad
    cmp ax,4096
    ja cp_bad
    mov nbytes,ax
    mov si,ax
    push cx
    call route_mem
    cmp ax,2
    je cp_popbad
    cmp ax,1
    jne cp_flat
    call bank_chunk
    jmp short cp_after
cp_flat:
    call flat_run
cp_after:
    pop cx
    or ax,ax
    jz cp_bad
    sub cx,cnt
    add word ptr dest,si
    adc word ptr dest+2,0
    jmp cp_loop
cp_ok:
    pop si
    mov ax,1
    ret
cp_popbad:
    pop cx
cp_bad:
    mov active,0
    pop si
    xor ax,ax
    ret
chunk_pix endp

copy_bytes proc near
    push si
cb_loop:
    jcxz cb_ok
    mov ax,cx
    cmp ax,4096
    jbe cb_n
    mov ax,4096
cb_n:
    mov cnt,ax
    mov nbytes,0
    cmp counting,0
    je cb_go
    mov nbytes,ax
cb_go:
    mov si,ax
    mov op,1
    push cx
    call route_mem
    cmp ax,2
    je cb_popbad
    cmp ax,1
    jne cb_flat
    mov cx,si
    call bank_move
    or ax,ax
    jz cb_after
    mov ax,nbytes
    add word ptr lfb_bytes,ax
    adc word ptr lfb_bytes+2,0
    mov ax,1
    jmp short cb_after
cb_flat:
    call flat_run
cb_after:
    pop cx
    or ax,ax
    jz cb_bad
    sub cx,si
    add word ptr dest,si
    adc word ptr dest+2,0
    add word ptr src,si
    adc word ptr src+2,0
    jmp cb_loop
cb_ok:
    pop si
    mov ax,1
    ret
cb_popbad:
    pop cx
cb_bad:
    mov active,0
    pop si
    xor ax,ax
    ret
copy_bytes endp

; AX = x, BX = y. Writes dest as physical + y * pitch + x * bytes per pixel.
xy_dest proc near
    push cx
    push ax
    mov ax,bx
    add ax,pan_line
    mul display_pitch
    add ax,word ptr screen+24
    adc dx,word ptr screen+26
    mov cx,ax
    mov bx,dx
    pop ax
    push bx
    push cx
    mov cl,linear_bpp_bytes
    xor ch,ch
    mul cx
    pop cx
    pop bx
    add cx,ax
    adc bx,dx
    mov word ptr dest,cx
    mov word ptr dest+2,bx
    pop cx
    ret
xy_dest endp

; BL = column, BH = row, CX = scale. Returns AX = x, BX = y. Preserves CX, SI.
cell_xy proc near
    push cx
    push si
    mov al,bl
    xor ah,ah
    mul font_width
    mul cx
    add ax,viewport_x
    mov si,ax
    mov al,bh
    xor ah,ah
    mul raster_height
    mul cx
    add ax,viewport_y
    mov bx,ax
    mov ax,si
    pop si
    pop cx
    ret
cell_xy endp

; linear_row(x, y, near pixels, bytes): store one prepared scanline.
linear_window proc near
    push bp
    mov bp,sp
    push si
    push di
    push es
    cmp have_bank,0
    je window_none
    mov ax,[bp+4]
    mov bx,[bp+6]
    call xy_dest
    mov eax,dest
    sub eax,dword ptr screen+24
    mov boff,eax
    call bank_place
    jc window_none
    mov ax,di
    add ax,[bp+8]
    jz window_one               ; ends with the window
    jc window_none
    neg ax                      ; bytes behind the first line
    xor dx,dx
    div display_pitch
    inc ax
    jmp short window_rows
window_one:
    mov ax,1
window_rows:
    mov bx,[bp+10]
    mov [bx],ax
    mov ax,di
    mov dx,es
    jmp short window_done
window_none:
    xor ax,ax
    xor dx,dx
window_done:
    pop es
    pop di
    pop si
    pop bp
    ret
linear_window endp

linear_row proc near
    push bp
    mov bp,sp
    push si
    push di
    push es
    mov ax,[bp+4]
    mov bx,[bp+6]
    call xy_dest
    mov cx,[bp+10]
    movzx eax,cx
    add lfb_bytes,eax
    cmp have_bank,0
    je row_flat
    mov eax,dest
    sub eax,dword ptr screen+24
    mov boff,eax
    mov si,[bp+8]
    cld
row_part:
    push cx
    call bank_place
    pop cx
    jc row_bad
    mov ax,di
    neg ax                      ; bytes left in the window, 0 = all of it
    jz row_fits
    cmp ax,cx
    jb row_move
row_fits:
    mov ax,cx
row_move:
    sub cx,ax
    push cx
    movzx ecx,ax
    add boff,ecx
    mov dx,cx
    shr cx,2
    rep movsd
    mov cx,dx
    and cx,3
    rep movsb
    pop cx
    or cx,cx
    jnz row_part
row_ok:
    mov ax,1
row_done:
    pop es
    pop di
    pop si
    pop bp
    ret
row_flat:
    mov cnt,cx
    mov nbytes,0
    movzx eax,word ptr [bp+8]
    mov dx,cs
    movzx edx,dx
    shl edx,4
    add eax,edx
    mov src,eax
    mov op,1
    call flat_run
    or ax,ax
    jnz row_ok
row_bad:
    mov active,0
    xor ax,ax
    jmp row_done
linear_row endp

linear_hline proc near
    push bp
    mov bp,sp
    push si
    mov ax,[bp+4]
    mov bx,[bp+6]
    mov cx,[bp+8]
    mov dx,[bp+10]
    cmp linear_bpp_bytes,0
    je hl_done
    cmp bx,word ptr screen+2
    jae hl_done
    cmp ax,word ptr screen
    jae hl_done
    jcxz hl_done
    mov si,word ptr screen
    sub si,ax
    cmp cx,si
    jbe hl_clip
    mov cx,si
hl_clip:
    and dx,15
    mov bx,dx
    shl bx,2
    mov eax,linear_palette[bx]
    mov color,eax
    mov al,linear_bpp_bytes
    xor ah,ah
    mov pixsz,ax
    mov bx,[bp+6]
    mov ax,[bp+4]
    mov op,3
    call xy_dest
    call chunk_pix
hl_done:
    pop si
    pop bp
    ret
linear_hline endp

; EAX = physical, DI = near destination. Carry on failure. EAX preserved.
load_di proc near
    push eax
    push 4
    push di
    push eax
    call lfb_load
    add sp,8
    mov dx,ax
    pop eax
    or dx,dx
    jnz load_ok
    stc
    ret
load_ok:
    clc
    ret
load_di endp

; Carry when four bytes at EAX change after an A5 5A store at B800:0.
spot proc near
    push eax
    mov ax,0b800h
    mov es,ax
    mov ax,text_saved
    mov es:[0],ax
    pop eax
    mov di,offset pix
    call load_di
    jc spot_bad
    mov ax,0b800h
    mov es,ax
    mov word ptr es:[0],0a55ah
    mov di,offset probe
    call load_di
    jc spot_bad
    mov eax,pix
    cmp eax,probe
    jne spot_bad
    clc
    ret
spot_bad:
    stc
    ret
spot endp

text_ram proc near
    push ds
    mov ax,0b800h
    mov ds,ax
    mov bx,ds:[0]
    mov byte ptr ds:[0],55h
    cmp byte ptr ds:[0],55h
    jne tr_bad
    mov byte ptr ds:[0],0aah
    cmp byte ptr ds:[0],0aah
    jne tr_bad
    mov ds:[0],bx
    pop ds
    clc
    ret
tr_bad:
    mov ds:[0],bx
    pop ds
    stc
    ret
text_ram endp

alias_restore proc near
    mov ax,0b800h
    mov es,ax
    mov bx,text_saved
    mov es:[0],bx
    ret
alias_restore endp

alias_scan proc near
    mov eax,dword ptr screen+24
    call spot
    jc as_bad
    mov edx,plane_bytes
    cmp edx,18004h
    jb as_ok
    mov eax,dword ptr screen+24
    add eax,18000h
    call spot
    jc as_bad
as_ok:
    call alias_restore
    clc
    ret
as_bad:
    call alias_restore
    stc
    ret
alias_scan endp

linear_text_isolated proc near
    call text_ram
    jc iso_no
    mov text_saved,bx
    call alias_scan
    jc iso_no
    mov ax,1
    ret
iso_no:
    xor ax,ax
    ret
linear_text_isolated endp

; Direct B800 has one 4 KiB page. 43/50 rows need the banked window path.
linear_bind_text proc near
    mov banked_text,0
    mov page_count,1
    call linear_text_isolated
    or ax,ax
    jz bind_ret
    cmp text_rows,25
    jbe bind_ret
    xor ax,ax
bind_ret:
    ret
linear_bind_text endp

linear_cursor proc near
    push bp
    mov bp,sp
    push si
    push di
    mov cx,pixel_scale
    or cx,cx
    jnz cu_sc
    inc cx
cu_sc:
    mov ax,[bp+6]
    cmp ax,16
    jbe cu_h
    mov ax,16
cu_h:
    mul font_body_height
    add ax,15
    shr ax,4
    mul cx
    mov di,ax
    or di,di
    jz cu_off
    mov ax,font_width
    mul cx
    mov si,ax
    mov bl,byte ptr [bp+4]
    mov bh,byte ptr [bp+5]
    call cell_xy
    push ax
    mov ax,font_body_height
    mul cx
    add bx,ax
    pop ax
    sub bx,di
    push ax
    push bx
    call begin_draw
    mov dx,ax
    pop bx
    pop ax
    or dx,dx
    jz cu_off
    call xy_dest
    mov al,linear_bpp_bytes
    xor ah,ah
    mov pixsz,ax
    mov eax,linear_xor_mask
    mov color,eax
    mov op,5
    mov cx,di
cu_row:
    push cx
    mov eax,dest
    mov src,eax
    mov cx,si
    call chunk_pix
    pop cx
    or ax,ax
    jz cu_end
    movzx eax,display_pitch
    add eax,src
    mov dest,eax
    loop cu_row
cu_end:
    call end_draw
cu_off:
    pop di
    pop si
    pop bp
    ret
linear_cursor endp

; linear_move(source line, destination line, lines): the text columns of whole
; picture lines, counted from the start of video memory. Overlap is allowed.
linear_move proc near
    push bp
    mov bp,sp
    mov ax,font_width
    mul pixel_scale
    mov bx,80
    mul bx
    mov bl,linear_bpp_bytes
    xor bh,bh
    mul bx
    or dx,dx
    jnz lm_no
    or ax,ax
    jz lm_no
    mov line_bytes,ax
    movzx eax,viewport_x
    movzx edx,linear_bpp_bytes
    mul edx
    add eax,dword ptr screen+24
    mov origin,eax
    call begin_draw
    or ax,ax
    jz lm_no
    mov cx,[bp+8]
    jcxz lm_done
lm_line:
    mov bx,[bp+8]
    sub bx,cx
    mov ax,[bp+6]
    cmp ax,[bp+4]
    jbe lm_index
    mov bx,cx                   ; moving down: last line first
    dec bx
lm_index:
    mov ax,[bp+4]
    add ax,bx
    mul display_pitch
    add ax,word ptr origin
    adc dx,word ptr origin+2
    mov word ptr src,ax
    mov word ptr src+2,dx
    mov ax,[bp+6]
    add ax,bx
    mul display_pitch
    add ax,word ptr origin
    adc dx,word ptr origin+2
    mov word ptr dest,ax
    mov word ptr dest+2,dx
    push cx
    mov cx,line_bytes
    mov counting,1
    call copy_bytes
    pop cx
    or ax,ax
    jz lm_fail
    loop lm_line
lm_done:
    call end_draw
    mov ax,1
    jmp short lm_ret
lm_fail:
    call end_draw
lm_no:
    xor ax,ax
lm_ret:
    pop bp
    ret
linear_move endp

; Write path only. AH=0Dh readback is omitted so the resident image fits.
linear_pixel proc near
    push bp
    mov bp,sp
    cmp word ptr [bp+10],0
    je px_zero
    call begin_draw
    or ax,ax
    jz px_zero
    mov ax,[bp+4]
    mov bx,[bp+6]
    call xy_dest
    mov ax,[bp+8]
    mov op,3
    test al,80h
    jz px_color
    mov op,5
px_color:
    and ax,15
    shl ax,2
    mov bx,ax
    mov eax,linear_palette[bx]
    mov color,eax
    mov al,linear_bpp_bytes
    xor ah,ah
    mov pixsz,ax
    mov cx,1
    call chunk_pix
    call end_draw
px_zero:
    xor ax,ax
    pop bp
    ret
linear_pixel endp

linear_read proc near
    push bp
    mov bp,sp
    call begin_draw
    or ax,ax
    jz rd_done
    movzx edx,word ptr [bp+8]
    shl edx,4
    movzx eax,word ptr [bp+10]
    add edx,eax
    mov dest,edx
    movzx eax,pan_line
    movzx edx,display_pitch
    mul edx
    add eax,dword ptr screen+24
    add eax,[bp+4]
    mov src,eax
    mov cx,[bp+12]
    mov counting,0
    call copy_bytes
    call end_draw
rd_done:
    pop bp
    ret
linear_read endp

DIRECT_TEXT ends
end
