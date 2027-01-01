; Independent 386 real-mode display driver. No C runtime or VGA.COM dependency.
; C uses near __cdecl calls, DS=SS=CS on our private resident stack.
; IRQ0/INT10 preserve the interrupted stack and all registers; nested BIOS
; INT10 calls chain directly while busy. No DOS service is called resident.
.model tiny, c
.code
include vesa_cpu.inc
org 100h
public start
public int10_handler, int8_handler, int2f_handler, old10, old8, stack_bottom, stack_top
public image_end, resident_end, core_end, transfer, S_UMB, umb_segment, resident_paragraphs
public font_checking
extrn initialize:near, install_paint:near, dispatch:near, tick:near
extrn request:byte, screen:byte, resident_segment:word, keyboard_segment:word
extrn framebuffer:word, display_pitch:word, active_page:word
extrn resident_bytes:word
extrn display_start:word, split_line:word
extrn text_bank:word, banked_text_allowed:byte
extrn requested_mode:word, requested_rows:word
extrn plane_bytes:dword, bank_step:word
extrn linear_color:byte
extrn direct_lfb_ok:near, linear_bind_v86:near, have_bank:byte
extrn linear_bind_text:near, linear_use_bank:near, linear_text_isolated:near
extrn mode_selected:byte
extrn text_rows:word, text_cells:word, page_bytes:word, last_row:byte
extrn raster_flush:near, cur_bank:word
extrn old33:dword, int33_handler:far
extrn mouse_resume:near, mouse_suspend:near
extrn mouse_native:byte
extrn font_segment:word, font_offset:word, active:byte, busy:byte, traditional:byte
extrn direct:byte
extrn prompt_notify:byte
extrn font_open:near, font_close:near, ResetPan:near
extrn font_kind:word, font_entry:dword
extrn font_sync:near, font_custom:byte, font_pass:word
extrn direct_resident:byte, row_limit:word
extrn font_name:byte, font_draw:near
extrn strip_cells:word, strip_limit:word, strip_position:word, strip_attribute:word
extrn font_selected:byte
start: jmp install

old10 dd 0
old8 dd 0
old2f dd 0
saved_ss dw 0
saved_sp dw 0
handled dw 0
keyboard_service_segment dw 0
keyboard_service db 0
return_depth db 0
public xms_depth, xms_site, xms_chain, xms_hook, xms_unhook, hook_xms
xms_depth db 0
xms_site dd 0                   ; patched entry point, or zero
xms_chain dd 0
public policy, hanzi, shadow, frame_alias_offset
hanzi db 1
D_B800 dw 0b800h
D_005A db 1
saved_gc db 9 dup (0)
saved_seq db 0
saved_memory_mode db 0
gc_index db 0
seq_index db 0
video_depth db 0
text_copy_pending db 0
font_checking db 0
; Text snapshot and bounce buffer, paragraph aligned. Install moves it.
transfer dw offset install_buffer
public aperture_alias, probe_blocks
aperture_alias db 0ffh
probe_blocks dw 0                ; clear this much and try one bank only
text_map db 1
public mapped_block
mapped_block dw 0
bank_result dw 0
public banked_text
banked_text db 0
; /AF sets this, /AF- clears it. Default off. Paint does not call AF.
public af_on
af_on db 0
aperture_result dw 1
frame_alias_offset dw offset D_ZBFB

; Register block on stack: AX BX CX DX SI DI BP DS ES FLAGS.
save_regs macro
    pushf
    push es
    push ds
    push bp
    push di
    push si
    push dx
    push cx
    push bx
    push ax
endm
load_regs macro
    pop ax
    pop bx
    pop cx
    pop dx
    pop si
    pop di
    pop bp
    pop ds
    pop es
    popf
endm

int10_handler proc far
    cmp ax,1416h
    je query_busy
    cmp cs:mouse_native,0
    jne chain10
    cmp ax,1410h
    je query_boundary
    cmp cs:busy,0
    jne busy10
    mov cs:busy,1
    pushad
    save_regs
    cld
    mov cs:saved_ss,ss
    mov cs:saved_sp,sp
    mov si,sp
    push ss
    pop ds
    push cs
    pop es
    mov di,offset request
    mov cx,10
    rep movsw
    ; The saved CPU FLAGS, not the flags modified by entry comparisons.
    mov ax,[si+36]              ; skip PUSHAD before the CPU's IRET frame
    mov word ptr es:request+18,ax
    mov ax,cs
    mov ss,ax
    mov sp,offset stack_top
    mov ds,ax
    test word ptr request+18,200h
    jz dispatch_interrupts
    sti
dispatch_interrupts:
    call dispatch
    cli
    mov cs:handled,ax
    mov es,cs:saved_ss
    mov di,cs:saved_sp
    mov si,offset request
    mov cx,10
    rep movsw
    ; Return flags belong to the interrupt frame as well.
    mov ax,word ptr request+18
    mov es:[di+36],ax
    mov ss,cs:saved_ss
    mov sp,cs:saved_sp
    inc cs:return_depth
    mov cs:busy,0
    cmp cs:handled,0
    je pass10
    load_regs
    restore_dword_regs
    ; CKBD reenters INT 10h to paint AH=14h. Only notify after restoring the
    ; caller's stack and releasing busy; its nested calls own the C stack.
    cmp cs:prompt_notify,0
    je prompt_notified
    mov cs:prompt_notify,0
    save_regs
    mov ax,2900h
    int 16h
    load_regs
prompt_notified:
    call notify_keyboard
    cli
    dec cs:return_depth
    iret
pass10:
    load_regs
    restore_dword_regs
    call notify_keyboard
    cli
    dec cs:return_depth
    jmp short chain10
busy10:
    ; Capture may be requested by another timer TSR while rendering. It must
    ; retry, not reuse our private C stack or read a half-switched window.
    cmp ax,1412h
    je capture_busy
    cmp ax,1414h
    jne chain10
capture_busy:
    mov ax,2
    iret
chain10:
    jmp cs:old10
query_busy:
    ; IRQ1 cannot wait for the renderer it interrupted. CKBD leaves the key
    ; queued until notify_keyboard runs on the restored caller's stack.
    xor ax,ax
    cmp cs:busy,0
    jne query_occupied
    cmp cs:mouse_native,0
    je query_ready
query_occupied:
    inc ax
query_ready:
    mov bx,4b48h
    iret
query_boundary:
    ; Keyboard IRQ handlers may ask while a font read has interrupted drawing.
    ; Use the current text snapshot without entering the occupied C stack.
    push ds
    push es
    push si
    push di
    push dx
    push bp
    push cs:D_B800
    call classifier_policy
    cmp cs:active,0
    je query_inactive
    cmp cs:banked_text,0
    je query_scan
    ; Font comparison temporarily borrows text_transfer while B800 remains
    ; mapped. A keyboard IRQ must not overwrite that scratch with a snapshot.
    cmp cs:font_checking,0
    jne query_scan
    cmp cs:video_depth,0
    jne query_snapshot
    call snapshot_text
query_snapshot:
    mov ax,cs:transfer
    mov cl,4
    shr ax,cl
    mov bx,cs
    add ax,bx
    mov cs:D_B800,ax
query_scan:
    call S_HZPOS
    jmp short query_done
query_inactive:
    xor ax,ax
    xor cx,cx
    mov bx,4b48h
query_done:
    pop cs:D_B800
    pop bp
    pop dx
    pop di
    pop si
    pop es
    pop ds
    iret
int10_handler endp

int8_handler proc far
    pushf
    call cs:old8
    pushf
    cli
    cmp cs:mouse_native,0
    jne timer_done
    cmp cs:busy,0
    jne timer_done
    mov cs:busy,1
    pushad
    save_regs
    mov cs:saved_ss,ss
    mov cs:saved_sp,sp
    mov ax,cs
    mov ss,ax
    mov sp,offset stack_top
    mov ds,ax
    mov es,ax
    cld
    sti
    call tick
    cli
    mov ss,cs:saved_ss
    mov sp,cs:saved_sp
    inc cs:return_depth
    mov cs:busy,0
    load_regs
    restore_dword_regs
    call notify_keyboard
    cli
    dec cs:return_depth
timer_done:
    popf
    iret
int8_handler endp

notify_keyboard proc near
    pushfd
    pushad
    push ds
    push es
    mov ax,cs:keyboard_segment
    or ax,ax
    jz keyboard_notified
    mov ds,ax
    cmp word ptr ds:[103h],0cdefh
    jne keyboard_notified
    cmp ax,cs:keyboard_service_segment
    je keyboard_service_known
    mov cs:keyboard_service_segment,ax
    mov cs:keyboard_service,0
    ; CDEF also identifies old CKBD releases. Negotiate this new service once
    ; so an older module does not forward an unknown call on every redraw.
    mov ax,2d01h
    mov bx,4b48h
    int 16h
    cmp ax,4b48h
    jne keyboard_notified
    mov cs:keyboard_service,1
keyboard_service_known:
    cmp cs:keyboard_service,0
    je keyboard_notified
    ; This service only drains input. Unload is forbidden while a display
    ; driver's return address remains on the stack.
    mov ax,2d00h
    mov bx,4b48h
    int 16h
keyboard_notified:
    pop es
    pop ds
    popad
    popfd
    ret
notify_keyboard endp

; The relocated UMB image exits its loader normally, so the font reader's
; INT 21h/AH=31h registry does not own it. Release our resources before chaining
; the full HHBIOS unload. Partial printer unloads leave this driver intact.
int2f_handler proc far
    pushf
    cmp ax,4a06h
    jne chain2f
    or si,si
    jne chain2f
    cmp cs:busy,0
    jne unload_busy
    ; Rendering is released before CKBD can draw a deferred menu. That does
    ; not release our return frames, including nested status notifications.
    cmp cs:return_depth,0
    jne unload_busy
    call xms_unhook
    jc unload_busy
    mov cs:busy,1
    pushad
    push ds
    push es
    mov cs:saved_ss,ss
    mov cs:saved_sp,sp
    mov ax,cs
    mov ss,ax
    mov sp,offset stack_top
    mov ds,ax
    cld
    call mouse_suspend
    call ResetPan
    mov active,0
    call font_close
    cli
    mov ss,cs:saved_ss
    mov sp,cs:saved_sp
    lds dx,cs:old33
    mov ax,2533h
    int 21h
    lds dx,cs:old10
    mov ax,2510h
    int 21h
    lds dx,cs:old8
    mov ax,2508h
    int 21h
    lds dx,cs:old2f
    mov ax,252fh
    int 21h
    push cs
    pop es
    mov ah,49h
    int 21h
    ; DOS frees the block without changing its contents. Keep interrupts off
    ; until the next handler, just as the reader's own unload path does.
    cli
    pop es
    pop ds
    popad
chain2f:
    popf
    jmp cs:old2f
unload_busy:
    popf
    iret
int2f_handler endp

; Counts calls in progress inside the XMS driver. Its block move need not be
; reentrant, so RefreshConsole must not fetch a glyph from an interrupt that
; arrived during one. The first five bytes are the hook point that the XMS
; specification requires, for the next program that hooks the driver.
xms_hook proc far
    db 0ebh,3,90h,90h,90h       ; JMP SHORT $+5
    inc cs:xms_depth
    call cs:xms_chain
    pushf
    dec cs:xms_depth
    popf
    ret
xms_hook endp

; Remove the hook. CF=1 if another program hooked after us; then neither the
; hook nor this image can go. Preserves all registers but the flags.
xms_unhook proc near
    push ax
    push di
    push es
    les di,cs:xms_site
    mov ax,es
    or ax,di
    jz xms_unhooked             ; also clears CF
    cmp word ptr cs:xms_hook,03ebh
    jne xms_hook_kept
    cmp byte ptr es:[di],0eah
    jne xms_hook_kept
    cmp word ptr es:[di+1],offset xms_hook
    jne xms_hook_kept
    mov ax,cs
    cmp es:[di+3],ax
    jne xms_hook_kept
    pushf
    cli
    mov word ptr es:[di],03ebh
    mov word ptr es:[di+2],9090h
    mov byte ptr es:[di+4],90h
    mov word ptr cs:xms_site,0
    mov word ptr cs:xms_site+2,0
    popf
    clc
    jmp short xms_unhooked
xms_hook_kept:
    stc
xms_unhooked:
    pop es
    pop di
    pop ax
    ret
xms_unhook endp

public bios
bios proc near
    push bp
    mov bp,sp
    save_regs
    mov si,[bp+4]
    push si
    push word ptr [si+16]
    push word ptr [si+14]
    push word ptr [si+12]
    push word ptr [si+10]
    push word ptr [si+8]
    mov ax,[si]
    mov bx,[si+2]
    mov cx,[si+4]
    mov dx,[si+6]
    pop si
    pop di
    pop bp
    pop ds
    pop es
    pushf
    call cs:old10
    save_regs
    push cs
    pop ds
    mov bp,sp
    mov di,[bp+20]
    push cs
    pop es
    mov si,sp
    ; VBE returns status in AX; preserve the caller's interrupt FLAGS.
    mov cx,9
    rep movsw
    add sp,22
    load_regs
    pop bp
    ret
bios endp

; Set CPU B800 compatibility aperture. As on VGA, some cards alias the
; upper 64 KiB; put scanout around the unused B800 text area on those cards.
public aperture
public reprobe
reprobe proc near
    mov cs:aperture_alias,0ffh
    mov cs:text_map,1
    ret
reprobe endp
aperture proc near
    save_regs
    mov cs:aperture_result,1
    cmp cs:linear_color,0
    jne aperture_linear
    cmp cs:banked_text,0
    jne aperture_banked
    mov dx,3ceh
    mov ax,0106h
    out dx,ax
    cmp cs:aperture_alias,0ffh
    jne aperture_config
    ; Do not infer availability from an all-FF bus read. Verify both values.
    mov ax,0b800h
    mov es,ax
    mov byte ptr es:[0],55h
    cmp byte ptr es:[0],55h
    jne aperture_limited
    mov byte ptr es:[0],0aah
    cmp byte ptr es:[0],0aah
    jne aperture_limited
    mov ax,0a000h
    mov ds,ax
    mov ax,0b000h
    mov es,ax
    mov al,ds:[0a000h]
    mov ah,es:[0a000h]
    push ax
    mov byte ptr ds:[0a000h],55h
    mov byte ptr es:[0a000h],0aah
    mov bl,ds:[0a000h]
    pop ax
    mov es:[0a000h],ah
    mov ds:[0a000h],al
    mov cs:aperture_alias,0
    cmp bl,0aah
    jne aperture_config
    mov cs:aperture_alias,1
aperture_config:
    mov cs:framebuffer,0a000h
    cmp cs:aperture_alias,1
    jne aperture_done
    mov bx,cs:display_start
    mov ax,bx
    mov cl,4
    shr ax,cl
    add ax,0a000h
    mov cs:framebuffer,ax
    mov dx,3d4h
    mov ah,bh
    mov al,0ch
    out dx,ax
    mov ah,bl
    mov al,0dh
    out dx,ax
    mov bx,cs:split_line
    mov ah,bl
    mov al,18h
    out dx,ax
    mov al,7
    out dx,al
    inc dx
    in al,dx
    and al,0efh
    test bh,1
    jz aperture_bit8
    or al,10h
aperture_bit8:
    out dx,al
    dec dx
    mov al,9
    out dx,al
    inc dx
    in al,dx
    and al,0bfh
    test bh,2
    jz aperture_bit9
    or al,40h
aperture_bit9:
    out dx,al
aperture_done:
    load_regs
    mov ax,cs:aperture_result
    ret
aperture_limited:
    cmp cs:banked_text_allowed,0
    je aperture_failed
    mov cs:banked_text,1
aperture_banked:
    mov cs:framebuffer,0a000h
    cmp cs:aperture_alias,0ffh
    jne aperture_known_bank
    ; BIOS bank granularity alone does not prove where a remapped B800
    ; window lands. Probe all eight pages against the entire visible plane.
    call probe_text_bank
    jc aperture_failed
    mov cs:aperture_alias,0
aperture_known_bank:
    mov dx,cs:text_bank
    call select_bank
    jc aperture_failed
    mov dx,3ceh
    ; Prefer shared A000-BFFF decoding: B800-only selects CGA scanout in
    ; classic DOSBox. Probe the narrower map only if the shared map fails.
    mov ah,cs:text_map
    mov al,6
    out dx,ax
    cmp cs:aperture_alias,0ffh
    jne aperture_done
    mov ax,0b800h
    mov es,ax
    mov byte ptr es:[0],55h
    cmp byte ptr es:[0],55h
    jne aperture_failed
    mov byte ptr es:[0],0aah
    cmp byte ptr es:[0],0aah
    jne aperture_failed
    mov cs:aperture_alias,0
    jmp aperture_done
aperture_failed:
    mov cs:aperture_result,0
    jmp aperture_done
; Direct-color modes draw through the linear map. Keep B800 only when it is
; real text RAM that does not alias that map. A bank probe that merely misses
; the LFB is not enough.
; Without that map (V86 mode), probe_text_bank alone is the proof: the text
; survived a clear of the whole visible plane through the window.
aperture_linear:
    cmp cs:banked_text_allowed,0
    je aperture_linear_direct
    call probe_text_bank
    jc aperture_linear_direct
    call direct_lfb_ok
    or ax,ax
    jz aperture_linear_bank
    call linear_text_isolated
    or ax,ax
    jz aperture_failed
aperture_linear_bank:
    call linear_use_bank
    or ax,ax
    jz aperture_failed
    mov dx,cs:text_bank
    call select_bank
    jc aperture_linear_unbind
    mov dx,3ceh
    mov ah,cs:text_map
    mov al,6
    out dx,ax
    mov ax,0b800h
    mov es,ax
    mov byte ptr es:[0],55h
    cmp byte ptr es:[0],55h
    jne aperture_linear_unbind
    mov cs:aperture_alias,0
    jmp aperture_done
aperture_linear_unbind:
    mov cs:banked_text,0
aperture_linear_direct:
    call direct_lfb_ok
    or ax,ax
    jz aperture_linear_sticky
    call linear_bind_text
    jmp short aperture_linear_bound
aperture_linear_sticky:
    call linear_bind_v86
aperture_linear_bound:
    or ax,ax
    jnz aperture_done
    jmp aperture_failed
aperture endp

select_bank proc near
    save_regs
    mov ax,4f05h
    xor bx,bx
    mov bl,byte ptr cs:screen+14
    pushf
    call cs:old10
    cmp ax,004fh
    jne bank_failed
    load_regs
    clc
    ret
bank_failed:
    load_regs
    stc
    ret
select_bank endp

; display_line(line): VBE 4F07h, first displayed line. AX = 1 when accepted.
; A program interrupted by the timer may have selected a CRTC register.
public display_line
display_line proc near
    push bp
    mov bp,sp
    mov bp,[bp+4]
    save_regs
    mov cs:bank_result,0
    mov dx,3d4h
    in al,dx
    push ax
    mov dx,bp
    xor cx,cx
    xor bx,bx
    mov ax,4f07h
    pushf
    call cs:old10
    cmp ax,004fh
    jne display_line_done
    mov cs:bank_result,1
display_line_done:
    pop ax
    mov dx,3d4h
    out dx,al
    load_regs
    mov ax,cs:bank_result
    pop bp
    ret
display_line endp

; C callers use a 64 KiB block number; BIOS uses its advertised granularity.
public graphics_bank
graphics_bank proc near
    push bp
    mov bp,sp
    save_regs
    mov cs:bank_result,0
    cmp cs:active,0
    je graphics_bank_done
    mov ax,[bp+4]
    cmp ax,cs:mapped_block
    je graphics_bank_ok
    push ax
    mul cs:bank_step
    mov dx,ax
    call select_bank
    pop ax
    jc graphics_bank_failed
    mov cs:mapped_block,ax
graphics_bank_ok:
    mov cs:bank_result,1
    jmp short graphics_bank_done
graphics_bank_failed:
    mov cs:active,0
graphics_bank_done:
    load_regs
    mov ax,cs:bank_result
    pop bp
    ret
graphics_bank endp

public invalidate
invalidate proc near
    mov cs:D_LASTMODE,0ffh
    ret
invalidate endp

; The classifier is shared verbatim with VGA/EGA/HGA. No translated FSM.
public refresh, refresh_dirty, text_changed
snapshot_text proc near
    save_regs
    cli
    mov ax,cs:active_page
    mul cs:page_bytes
    mov cl,4
    shr ax,cl
    add ax,0b800h
    mov ds,ax
    push cs
    pop es
    xor si,si
    mov di,cs:transfer
    mov cx,cs:text_cells
    shr cx,1                    ; 80 columns: copy two text cells per dword
    cld
    rep movsd
    load_regs
    ret
snapshot_text endp

; Check once per serialized repaint, including application font changes.
; The C overlay compositor can then erase only the overlays that need it.
text_changed proc near
    save_regs
    call text_ready
    or ax,ax
    jz text_unchanged
    push cs
    pop ds
    mov cs:font_checking,1
    call font_sync
    mov cs:font_checking,0
    call classifier_policy
    mov ds,cs:D_B800
    push cs
    pop es
    ; Check the live text aperture before any graphics mapping or frame scan.
    ; Policy changes and software mouse erasure still force the normal path.
    mov al,cs:D_ZBFS
    cmp al,cs:D_LASTMODE
    jne text_is_changed
    mov al,byte ptr cs:K_HZ1
    cmp al,cs:D_LASTHZ
    jne text_is_changed
    xor si,si
    mov di,offset D_XPQ
    mov cx,cs:text_cells
    shr cx,1
    repe cmpsd
    je text_unchanged
text_is_changed:
    load_regs
    mov ax,1
    ret
text_unchanged:
    load_regs
    xor ax,ax
    ret
text_changed endp

refresh proc near
    call text_changed
    or ax,ax
    jnz refresh_dirty
    ret
refresh endp

refresh_dirty proc near
    save_regs
    cld
    call classifier_policy
    mov ds,cs:D_B800
    push cs
    pop es
    cmp cs:banked_text,0
    je refresh_ready
    mov ax,cs:transfer
    mov cl,4
    shr ax,cl
    mov bx,cs
    add ax,bx
    mov cs:D_B800,ax
    mov ds,ax
refresh_ready:
    call video_begin
    jc refresh_done
    call refresh_ascii
    jnc refresh_finish
    call S_XR
    cmp cs:banked_text,0
    je refresh_finish
    mov cs:text_copy_pending,1
refresh_finish:
    call video_end
refresh_done:
    load_regs
    ret
refresh_dirty endp

; Printable single cells neither join a Hanzi pair nor supply frame strokes.
; Check every change before updating the shadow: a later non-ASCII change
; must still reach the full classifier with the entire old page intact.
refresh_ascii proc near
    save_regs
    mov al,cs:D_ZBFS
    cmp al,cs:D_LASTMODE
    jne ascii_fallback
    mov al,byte ptr cs:K_HZ1
    cmp al,cs:D_LASTHZ
    jne ascii_fallback
    xor si,si
    mov di,offset D_XPQ
    mov cx,cs:text_cells
ascii_check:
    call compare_text_words
    je ascii_valid
    mov ax,[si-2]
    mov bx,es:[di-2]
    cmp al,20h
    jb ascii_fallback
    cmp al,7eh
    ja ascii_fallback
    cmp bl,20h
    jb ascii_fallback
    cmp bl,7eh
    ja ascii_fallback
    cmp al,bl
    je ascii_next_check
    ; ASCII [+]/[-] nodes can anchor an unchanged CP437 directory branch.
    cmp al,'['
    je ascii_fallback
    cmp al,']'
    je ascii_fallback
    cmp al,'+'
    je ascii_fallback
    cmp al,'-'
    je ascii_fallback
    cmp bl,'['
    je ascii_fallback
    cmp bl,']'
    je ascii_fallback
    cmp bl,'+'
    je ascii_fallback
    cmp bl,'-'
    je ascii_fallback
ascii_next_check:
    or cx,cx
    jnz ascii_check
ascii_valid:
    xor si,si
    mov di,offset D_XPQ
    mov cx,cs:text_cells
ascii_paint:
    call compare_text_words
    je ascii_finished
    save_regs
    mov ax,si
    sub ax,2
    shr ax,1
    mov dl,80
    div dl
    xchg ah,al
    mov dx,ax
    mov ax,[si-2]
    mov es:[di-2],ax
    mov bl,ah
    call S_XSZF
    load_regs
    or cx,cx
    jnz ascii_paint
ascii_finished:
    load_regs
    clc
    ret
ascii_fallback:
    load_regs
    stc
    ret
refresh_ascii endp

; Keep CMPSW's first unequal cell and remaining count while skipping equal
; pairs with 386 dword reads. The caller needs ZF, SI, DI and CX only.
public compare_text_words
compare_text_words proc near
    push ax
    jcxz compare_words_done
    mov ax,cx
    shr cx,1
    jz compare_words_tail
    repe cmpsd
    jne compare_words_split
compare_words_tail:
    mov cx,ax
    and cx,1
    jz compare_words_done
    repe cmpsw
compare_words_done:
    pop ax
    ret
compare_words_split:
    sub si,4
    sub di,4
    shl cx,1
    and ax,1
    add cx,ax
    add cx,2
    dec cx
    cmpsw
    jne compare_words_done
    dec cx
    cmpsw
    jmp short compare_words_done
compare_text_words endp

; A font downloader can temporarily unmap B800 between its direct I/O writes.
; IRQ refresh/capture must wait until the application restores a text aperture.
public text_ready
text_ready proc near
    pushf
    cli
    push bx
    push dx
    mov ax,1
    cmp cs:banked_text,0
    je text_ready_done
    mov dx,3ceh
    in al,dx
    mov bl,al
    mov al,6
    out dx,al
    inc dx
    in al,dx
    mov bh,al
    dec dx
    mov al,bl
    out dx,al
    and bh,0ch
    mov bl,cs:text_map
    and bl,0ch
    mov ax,1
    cmp bh,bl
    je text_ready_done
    cmp bh,0ch
    je text_ready_done
    xor ax,ax
text_ready_done:
    pop dx
    pop bx
    popf
    ret
text_ready endp

; ZF=0 identifies an application-defined single-byte glyph. Keep its byte
; out of the frame-alias and DBCS pairing paths shared with legacy drivers.
S_CUSTOM proc near
    push bx
    mov bl,al
    xor bh,bh
    test cs:font_custom[bx],1
    pop bx
    ret
S_CUSTOM endp

; Observe the first VGA character block after a direct font-RAM operation.
; Odd/even text addressing distinguishes it from our normal linear aperture.
; The bank is already the isolated text bank; never touch visible scanout.
; font_snapshot(first): font_pass glyphs, 16 bytes each, to the second half of
; the area that font_sync compares in.
public font_snapshot
font_snapshot proc near
    push bp
    mov bp,sp
    mov bp,[bp+4]
    save_regs
    mov cs:font_first,bp
    xor bp,bp
    cmp cs:banked_text,0
    je font_snapshot_done
    mov dx,3c4h
    in al,dx
    mov bl,al
    mov al,4
    out dx,al
    inc dx
    in al,dx
    mov bh,al
    dec dx
    test al,4
    jnz font_snapshot_seq
    cli
    mov ax,0604h
    out dx,ax
    mov dx,3ceh
    in al,dx
    push ax
    mov si,4
font_snapshot_gc:
    mov ax,si
    out dx,al
    inc dx
    in al,dx
    dec dx
    push ax
    inc si
    cmp si,7
    jb font_snapshot_gc
    mov ax,0204h
    out dx,ax
    mov ax,5
    out dx,ax
    mov ax,0406h
    out dx,ax
    mov ax,0a000h
    mov ds,ax
    push cs
    pop es
    mov si,cs:font_first
    mov cl,5
    shl si,cl                   ; plane 2 keeps 32 bytes for each
    mov bp,cs:font_pass
    mov di,bp
    mov cl,4
    shl di,cl
    add di,cs:transfer
font_snapshot_char:
    mov cx,8
    rep movsw
    add si,16
    dec bp
    jnz font_snapshot_char
    mov cx,3
font_snapshot_restore:
    pop ax
    mov ah,al
    mov al,cl
    add al,3
    out dx,ax
    loop font_snapshot_restore
    pop ax
    out dx,al
    mov dx,3c4h
    mov al,4
    mov ah,bh
    out dx,ax
    mov bp,1
font_snapshot_seq:
    mov al,bl
    out dx,al
font_snapshot_done:
    mov cs:bank_result,bp
    load_regs
    mov ax,cs:bank_result
    pop bp
    ret
font_first dw 0
font_snapshot endp

public font_seed
font_seed proc near
    save_regs
    cmp cs:linear_color,0
    jne font_seed_done
    cmp cs:banked_text,0
    je font_seed_done
    cli
    mov dx,3c4h
    mov ax,0604h
    out dx,ax
    mov ax,0402h
    out dx,ax
    mov dx,3ceh
    mov ax,1
    out dx,ax
    mov ax,3
    out dx,ax
    mov ax,4
    out dx,ax
    mov ax,5
    out dx,ax
    mov ax,0506h
    out dx,ax
    mov ax,0ff08h
    out dx,ax
    mov ds,cs:font_segment
    mov si,cs:font_offset
    mov ax,0a000h
    mov es,ax
    xor di,di
    mov bx,256
    xor ax,ax
font_seed_char:
    mov cx,8
    rep movsw
    mov cx,8
    rep stosw
    dec bx
    jnz font_seed_char
    mov ah,cs:text_map
    mov al,6
    out dx,ax
    mov dx,3c4h
    ; Linear B800 bytes need only plane zero. Leave font plane two intact.
    mov ax,0102h
    out dx,ax
font_seed_done:
    load_regs
    ret
font_seed endp

classifier_policy proc near
    mov ax,cs:active_page
    push dx
    mul cs:page_bytes
    pop dx
    mov cl,4
    shr ax,cl
    add ax,0b800h
    mov cs:D_B800,ax
    mov al,cs:direct
    mov cs:D_005A,al
    mov al,74h
    cmp cs:hanzi,0
    jne refresh_hanzi
    mov al,0ebh
refresh_hanzi:
    mov byte ptr cs:K_HZ1,al
    ret
classifier_policy endp

; Cells are collected into strips by the raster module.
; A blank that continues the open strip only makes it longer. Screens are
; mostly blanks, and raster_packed_cell would do no more for them.
S_XSZF proc near
    cmp al,20h
    jne cell_draw
    test cs:font_custom[32],1
    jnz cell_draw
    push ax
    mov ax,cs:strip_cells
    or ax,ax
    jz cell_slow
    cmp ax,cs:strip_limit
    je cell_slow
    add ax,cs:strip_position
    cmp ax,dx
    jne cell_slow
    mov al,byte ptr cs:strip_attribute
    xor al,bl
    test al,0f0h
    jnz cell_slow
    inc cs:strip_cells
    pop ax
    ret
cell_slow:
    pop ax
cell_draw:
    xor ah,ah
    jmp draw_font
S_XSZF endp

S_XSHZ proc near
    jmp draw_font
S_XSHZ endp

draw_font proc near
    save_regs
    push cs
    pop ds
    push 1
    push dx
    push bx
    push ax
    call font_draw
    add sp,8
    load_regs
    ret
draw_font endp

public glyph
glyph proc near
    push bp
    mov bp,sp
    save_regs
    mov dx,[bp+4]
    mov di,[bp+6]
    push cs
    pop es
    mov cx,16
    or dh,dh
    jz glyph_ascii
    mov ah,cs:traditional
    int 7fh
    mov ds,dx
    xor si,si
    ; Match AH=16: deinterleaved halves, unlike INT7F's interleaved glyph.
glyph_hanzi:
    lodsw
    mov es:[di],al
    mov es:[di+16],ah
    inc di
    loop glyph_hanzi
    jmp short glyph_done
glyph_ascii:
    mov ax,dx
    mov cl,4
    shl ax,cl
    mov si,cs:font_offset
    add si,ax
    mov ds,cs:font_segment
    mov cx,8
    rep movsw
glyph_done:
    load_regs
    pop bp
    ret
glyph endp

; Restore application GC/SEQ values and selected indexes after each batch.
; C prompt/string operations can enclose multiple glyphs in one transaction.
public begin_draw, end_draw
begin_draw proc near
    call video_begin
    jc begin_failed
    mov ax,1
    ret
begin_failed:
    xor ax,ax
    ret
begin_draw endp
video_begin proc near
    save_regs
    cmp cs:active,0
    je video_inactive
    cmp cs:video_depth,0
    jne video_nested
    push cs
    pop ds
    cmp cs:linear_color,0
    je video_planar_begin
    jmp video_linear
video_planar_begin:
    mov dx,3ceh
    in al,dx
    mov gc_index,al
    xor bx,bx
video_save_gc:
    mov al,bl
    out dx,al
    inc dx
    in al,dx
    mov saved_gc[bx],al
    dec dx
    inc bx
    cmp bx,9
    jb video_save_gc
    cmp cs:banked_text,0
    je video_publish
    call snapshot_text
    ; IRQ keyboard queries may use the snapshot as soon as depth is nonzero.
    ; Publish it before changing banks, after the complete copy is available.
    mov cs:video_depth,1
    xor dx,dx
    call select_bank
    jc video_unavailable
    mov cs:mapped_block,0
    mov dx,3ceh
    mov ax,0506h
    out dx,ax
    jmp short video_direct
video_publish:
    mov cs:video_depth,1
video_direct:
    mov ax,1
    out dx,ax
    mov ax,3
    out dx,ax
    mov ax,4
    out dx,ax
    mov ax,5
    out dx,ax
    mov ax,0ff08h
    out dx,ax
    mov dx,3c4h
    in al,dx
    mov seq_index,al
    mov al,2
    out dx,al
    inc dx
    in al,dx
    mov saved_seq,al
    dec dx
    ; Text programs such as MSBACKUP restore VGA odd/even addressing after
    ; accessing font RAM directly. Raster writes require linear plane bytes;
    ; keep the application's text addressing outside this transaction.
    mov al,4
    out dx,al
    inc dx
    in al,dx
    mov saved_memory_mode,al
    dec dx
    mov ax,0604h
    out dx,ax
    mov ax,0f02h
    out dx,ax
    jmp short video_ready
video_nested:
    ; Settle earlier cells before anything reads or draws over them.
    push cs
    pop ds
    call raster_flush
    inc cs:video_depth
    jmp short video_ready
video_linear:
    cmp cs:banked_text,0
    je video_linear_depth
    call snapshot_text
video_linear_depth:
    mov cs:cur_bank,0ffffh
    mov cs:video_depth,1
video_ready:
    load_regs
    clc
    ret
video_unavailable:
    mov dx,3ceh
    mov al,gc_index
    out dx,al
    mov cs:active,0
    mov cs:video_depth,0
video_inactive:
    load_regs
    stc
    ret
video_begin endp
end_draw label near
video_end proc near
    save_regs
    cmp cs:video_depth,0
    je video_finished
    cmp cs:video_depth,1
    je video_outer_end
    dec cs:video_depth
    jmp video_finished
video_outer_end:
    push cs
    pop ds
    call raster_flush
    cmp cs:linear_color,0
    je video_end_vga
    cmp cs:banked_text,0
    je video_copy_pending
    cmp cs:cur_bank,0ffffh
    je video_copy_pending
    ; Drawing moved the window that also shows the text bank.
    mov dx,cs:text_bank
    call select_bank
    jnc video_copy_pending
    mov cs:active,0
    jmp video_copy_pending
video_end_vga:
    cmp cs:banked_text,0
    je video_restore
    mov dx,cs:text_bank
    call select_bank
    jnc video_restore
    mov cs:active,0
video_restore:
    mov dx,3ceh
    xor bx,bx
video_restore_gc:
    mov al,bl
    mov ah,saved_gc[bx]
    out dx,ax
    inc bx
    cmp bx,9
    jb video_restore_gc
    mov al,gc_index
    out dx,al
    mov dx,3c4h
    mov al,2
    mov ah,saved_seq
    out dx,ax
    mov al,4
    mov ah,saved_memory_mode
    out dx,ax
    mov al,seq_index
    out dx,al
video_copy_pending:
    ; S_XR can repair frame aliases in the snapshot. Write those repairs only
    ; after the outer drawing batch has restored the application's text bank.
    cmp cs:text_copy_pending,0
    je video_restored
    mov cs:text_copy_pending,0
    cmp cs:active,0
    je video_restored
    call classifier_policy
    mov es,cs:D_B800
    push cs
    pop ds
    mov si,cs:transfer
    xor di,di
    mov cx,cs:text_cells
    shr cx,1
    pushf
    cli
    cld
    rep movsd
    popf
video_restored:
    ; Until this point IRQ queries must use the resident text snapshot.
    mov cs:video_depth,0
video_finished:
    load_regs
    ret
video_end endp

public boundary
boundary proc near
    push bp
    mov bp,sp
    save_regs
    call classifier_policy
    mov si,[bp+4]
    push si
    mov dx,[si+6]
    call S_HZPOS
    pop si
    mov cs:[si],ax
    mov cs:[si+2],bx
    mov cs:[si+4],cx
    load_regs
    pop bp
    ret
boundary endp

; Return the displayed single-byte character before applying a mouse mask.
; Use the same alias policy and custom-font exception as S_XRXS.
public text_character
text_character proc near
    push bp
    mov bp,sp
    push bx
    mov ax,[bp+4]
    cmp cs:policy,1
    jbe text_character_done
    call S_CUSTOM
    jnz text_character_done
    call S_ALVB
text_character_done:
    pop bx
    pop bp
    ret
text_character endp

policy label byte
XR_CUSTOM equ 1
XR_ROWS TEXTEQU <cs:text_rows>
XR_LASTROW TEXTEQU <cs:last_row>
XR_CELLS TEXTEQU <cs:text_cells>
include ZJXP.INC
include HZPOS.INC
public row_marks, all_marked
row_marks equ D_ROWD
all_marked equ D_XRALL
; With /25 the text snapshot takes the second half, so align the first.
image_base equ start-100h
db (0-($-image_base)) and 15 dup (0)
shadow label word
D_XPQ db 8000 dup (0)
stack_bottom dw 0a55ah
; Resident handlers switch here. 1040 covers dispatch plus the VGA
; palette snapshot in RestoreSurface (about 1022 bytes).
; Install borrows the shadow until initialize returns.
db 1040 dup (0)
stack_top label word

; A runtime font/row change may select a different physical surface. Re-probe
; its banks while all 32 KiB of text are backed up outside conventional RAM.
probe_text_bank proc near
    save_regs
    mov bp,cs:text_bank
probe_map:
    mov cs:text_bank,bp
    mov si,4
    cmp cs:probe_blocks,0
    je probe_bank
    mov si,1
probe_bank:
    mov dx,cs:text_bank
    call select_bank
    jc probe_next
    mov dx,3ceh
    mov ah,cs:text_map
    mov al,6
    out dx,ax
    mov ax,1
    out dx,ax
    mov ax,3
    out dx,ax
    mov ax,4
    out dx,ax
    mov ax,5
    out dx,ax
    mov ax,0ff08h
    out dx,ax
    mov dx,3c4h
    mov ax,0f02h
    out dx,ax
    mov ax,0b800h
    mov es,ax
    xor di,di
    mov ax,5aa5h
    mov cx,16384
probe_fill:
    stosw
    add ax,7
    loop probe_fill
    push bp
    xor bp,bp
    mov bx,cs:probe_blocks
    or bx,bx
    jnz probe_clear_bank
    mov bx,word ptr cs:plane_bytes+2
probe_clear_bank:
    xor cx,cx
    cmp cs:probe_blocks,cx
    jne probe_clear_count
    mov cx,word ptr cs:plane_bytes
probe_clear_count:
    or bx,bx
    jnz probe_clear_full
    jcxz probe_clear_done
    shr cx,1
    jmp short probe_clear_select
probe_clear_full:
    mov cx,8000h
probe_clear_select:
    mov dx,bp
    call select_bank
    jc probe_clear_failed
    mov dx,3ceh
    mov ax,0506h
    out dx,ax
    mov ax,0a000h
    mov es,ax
    xor di,di
    xor ax,ax
    rep stosw
    or bx,bx
    jz probe_clear_done
    dec bx
    add bp,cs:bank_step
    jmp probe_clear_bank
probe_clear_failed:
    pop bp
    jmp probe_failed
probe_clear_done:
    pop bp
    mov dx,cs:text_bank
    call select_bank
    jc probe_failed
    mov dx,3ceh
    mov ah,cs:text_map
    mov al,6
    out dx,ax
    mov ax,0b800h
    mov es,ax
    xor di,di
    mov ax,5aa5h
    mov cx,16384
probe_verify:
    scasw
    jne probe_next
    add ax,7
    loop probe_verify
    load_regs
    clc
    ret
probe_next:
    add cs:text_bank,bp
    dec si
    jnz probe_bank
probe_failed:
    cmp cs:probe_blocks,0       ; the caller still has its usual bank to try
    jne probe_exhausted
    cmp cs:text_map,1
    jne probe_exhausted
    mov cs:text_map,0dh
    jmp probe_map
probe_exhausted:
    load_regs
    stc
    ret
probe_text_bank endp
_TEXT ends
; Installation only, after everything that the first paint can write.
INSTALL_TEXT segment word public 'INSTALL'
.8086
assume cs:DGROUP
install:
    cld
    push cs
    pop ds
    push cs
    pop es
    ; Font loading nests about 2 KB, and the COM image leaves no room above
    ; itself. The text shadow is idle until the first paint.
    mov install_sp,sp
    mov sp,offset stack_bottom
    mov di,offset bss_begin
    mov cx,offset core_end
    sub cx,di
    xor ax,ax
    rep stosb
    mov resident_segment,cs
    xor cx,cx
    mov cl,ds:[80h]
    mov si,81h
parse_option:
    or cx,cx
    jz options_done
    lodsb
    dec cx
    cmp al,' '
    je parse_option
    cmp al,'/'
    jne option_bad
    jcxz option_bad
    lodsb
    dec cx
    cmp al,'?'
    je usage
    cmp al,'2'
    je parse_only25
    and al,5fh
    cmp al,'A'
    jne parse_not_af
    jcxz option_bad
    lodsb
    dec cx
    and al,5fh
    cmp al,'F'
    jne option_bad
    mov al,1
    jcxz parse_af_store
    cmp byte ptr [si],'-'
    jne parse_af_store
    inc si
    dec cx
    dec al
parse_af_store:
    mov af_on,al
    jmp short parse_option
option_bad:
    jmp bad_option
parse_only25:                  ; /25
    jcxz option_bad
    lodsb
    dec cx
    cmp al,'5'
    jne option_bad
    mov row_limit,25
    jmp parse_option
parse_not_af:
    cmp al,'N'
    jne parse_mode
    mov force_low,1
    jmp short parse_option
parse_mode:
    cmp al,'R'
    je parse_rows
    cmp al,'F'
    je parse_font
    cmp al,'M'
    jne option_bad
    jcxz option_bad
    lodsb
    dec cx
    cmp al,':'
    jne option_bad
    xor bx,bx
    xor di,di
parse_mode_digit:
    jcxz parse_mode_done
    lodsb
    dec cx
    cmp al,' '
    je parse_mode_done
    cmp al,'0'
    jb bad_option
    cmp al,'9'
    jbe parse_mode_decimal
    and al,5fh
    sub al,'A'-10
    cmp al,10
    jb bad_option
    cmp al,15
    ja bad_option
    jmp short parse_mode_add
parse_mode_decimal:
    sub al,'0'
parse_mode_add:
    cmp di,4
    jae bad_option
    inc di
    shl bx,1
    shl bx,1
    shl bx,1
    shl bx,1
    xor ah,ah
    or bx,ax
    jmp short parse_mode_digit
parse_mode_done:
    cmp bx,100h
    jb bad_option
    cmp bx,3fffh
    ja bad_option
    mov requested_mode,bx
    mov mode_selected,1
    jmp parse_option
parse_font:
    or cx,cx
    jz bad_option
    lodsb
    dec cx
    cmp al,':'
    jne bad_option
    mov di,offset font_name
    xor bx,bx
parse_font_character:
    jcxz parse_font_done
    lodsb
    dec cx
    cmp al,' '
    je parse_font_done
    cmp al,21h
    jb bad_option
    cmp bx,63
    jae bad_option
    stosb
    inc bx
    jmp short parse_font_character
parse_font_done:
    or bx,bx
    jz bad_option
    mov byte ptr [di],0
    mov font_selected,1
    jmp parse_option
parse_rows:
    cmp cx,3
    jb bad_option
    lodsb
    cmp al,':'
    jne bad_option
    lodsw
    sub cx,3
    mov bx,25
    cmp ax,3532h               ; decimal "25"
    je parse_rows_done
    mov bx,43
    cmp ax,3334h               ; decimal "43"
    je parse_rows_done
    mov bx,50
    cmp ax,3035h               ; decimal "50"
    jne bad_option
parse_rows_done:
    jcxz parse_rows_store
    cmp byte ptr [si],' '
    jne bad_option
parse_rows_store:
    mov requested_rows,bx
    jmp parse_option
options_done:
    mov ax,requested_rows
    cmp ax,row_limit
    ja bad_option
    ; A VBE BIOS alone does not identify the CPU. Reject an 8086/286 before
    ; entering compiler-generated 386 code or installing interrupt vectors.
    pushf
    pop dx
    mov ax,dx
    and ax,0fffh
    push ax
    popf
    pushf
    pop ax
    and ax,0f000h
    cmp ax,0f000h
    je old_processor
    mov ax,dx
    or ax,7000h
    push ax
    popf
    pushf
    pop ax
    and ax,7000h
    jz old_processor
    push dx
    popf
    mov ah,0ffh
    int 10h
    cmp ax,56h
    je already_loaded
    cmp ax,45h
    je already_loaded
    cmp ax,48h
    je already_loaded
    mov ax,4a06h
    mov si,3
    int 2fh
    cmp bx,4a06h
    jne no_font
    mov si,offset saved_vectors
    mov cx,4
save_vector:
    cld
    lodsw
    int 21h
    lodsw
    xchg ax,di
    mov [di],bx
    mov [di+2],es
    loop save_vector
    xor bp,bp
    mov ah,2fh
    int 16h
    mov keyboard_segment,bp
    mov busy,1
    call emm_ready
    jc no_emm
    call initialize
    ; Painting and the later DOS calls must not stay on the text shadow. The
    ; build script checks that there is room above the image.
    mov sp,install_sp
    cmp ax,4
    je no_font20
    or ax,ax
    jnz no_vbe
    ; Keep only what this mode uses. A planar console never runs the
    ; direct-color code, so the text buffer moves down onto it. At 25 rows
    ; the unused half of the shadow is that buffer.
    mov bx,offset text_transfer
    mov ax,offset resident_end
    cmp linear_color,0
    jne resident_backend
    mov direct_resident,0
    mov bx,offset direct_begin
    mov ax,offset core_end
resident_backend:
    cmp row_limit,25
    jne resident_rows
    mov bx,offset shadow+4000
    mov font_pass,64
    jmp short resident_size
resident_rows:
    cmp banked_text,0
    je resident_size
    mov ax,bx
    add ax,8192
resident_size:
    mov transfer,bx
    mov resident_bytes,ax
    call install_paint
    mov ax,resident_bytes
    add ax,15
    mov cl,4
    shr ax,cl
    mov resident_paragraphs,ax
    cmp force_low,0
    jne install_vectors
    call S_UMB
    cmp umb_segment,0
    je install_vectors
    mov es,umb_segment
    xor si,si
    xor di,di
    mov cx,resident_paragraphs
    shl cx,1
    shl cx,1
    shl cx,1
    shl cx,1
    rep movsb
    push es
    pop ds
    mov resident_segment,ds
    mov word ptr ds:[2ch],0
install_vectors:
    ; DS is the UMB after the copy. The hook table stays in INIT, so read it
    ; through CS. AH=25h still publishes DS:DX, the resident copy.
    mov si,offset hook_vectors
    mov cx,4
hook_vector:
    mov ax,cs:[si]
    mov dx,ax
    mov ax,cs:[si+2]
    add si,4
    int 21h
    loop hook_vector
    call hook_xms
    call mouse_resume
    mov busy,0
    cmp prompt_notify,0
    je install_prompt_done
    mov prompt_notify,0
    push ds
    mov ax,2900h
    int 16h
    pop ds
install_prompt_done:
    mov ax,ds
    mov bx,cs
    cmp ax,bx
    je stay_low
    ; The copied MCB belongs to its own PSP. DOS termination releases only
    ; the original program and environment; all C pointers are near offsets.
    mov ax,4c00h
    int 21h
stay_low:
    mov es,ds:[2ch]
    mov ah,49h
    int 21h
    ; WLINK resolves the end of C data/BSS, not just the assembly code.
    mov dx,resident_paragraphs
    mov ax,3100h
    int 21h
already_loaded:
    mov dx,offset msg_loaded
    jmp short install_error
no_font:
    mov dx,offset msg_font
    jmp short install_error
no_vbe:
    call font_close
    mov dx,offset msg_vbe
    jmp short install_error
old_processor:
    push dx
    popf
    mov dx,offset msg_cpu
    jmp short install_error
bad_option:
    mov dx,offset msg_usage
install_error:
    mov ah,9
    int 21h
    mov ax,4c01h
    int 21h
usage:
    mov dx,offset msg_usage
    mov ah,9
    int 21h
    mov ax,4c00h
    int 21h
no_font20:
    mov dx,offset msg_font20
    jmp install_error
no_emm:
    mov dx,offset msg_emm
    jmp install_error

; Hook the XMS driver as its specification describes: follow the far jumps of
; earlier hooks to the short jump, and replace that. DS = resident copy.
hook_xms proc near
    cmp font_kind,1
    jne xms_not_hooked
    les di,font_entry
    mov cx,16
find_xms_entry:
    cmp word ptr es:[di],03ebh
    je patch_xms_entry
    cmp byte ptr es:[di],0eah
    jne xms_not_hooked
    les di,es:[di+1]
    loop find_xms_entry
xms_not_hooked:
    ret
patch_xms_entry:
    lea ax,[di+5]
    mov word ptr xms_chain,ax
    mov word ptr xms_chain+2,es
    pushf
    cli
    mov byte ptr es:[di],0eah
    mov word ptr es:[di+1],offset xms_hook
    mov es:[di+3],ds
    popf
    ; An entry point in ROM keeps its bytes: leave xms_site zero.
    cmp byte ptr es:[di],0eah
    jne xms_not_hooked
    mov word ptr xms_site,di
    mov word ptr xms_site+2,es
    ret
hook_xms endp

; EMM386, JEMM386 and JEMMEX all publish this device name and answer AH=40h.
; DOSBox ems=true does the same and does not set CR0.PE. A missing manager
; refuses the install before any mode set. VGA.COM does not call this.
emm_ready proc near
    mov ax,3567h
    int 21h
    mov si,offset emm_sig
    mov di,10
    mov cx,8
emm_sig_loop:
    mov al,es:[di]
    cmp al,[si]
    jne emm_missing
    inc di
    inc si
    loop emm_sig_loop
    mov ah,40h
    int 67h
    or ah,ah
    jnz emm_missing
    clc
    ret
emm_missing:
    stc
    ret
emm_ready endp

; DOS-owned UMBs, with complete restoration of allocation policy on failure.
; This follows the existing display-module allocator without requiring XMS.
S_UMB proc near
    mov ax,3000h
    int 21h
    cmp al,5
    jb umb_done
    mov ax,5800h
    int 21h
    jc umb_done
    mov old_strategy,ax
    mov ax,5802h
    int 21h
    jc umb_done
    xor ah,ah
    mov old_link,ax
    mov ax,5803h
    mov bx,1
    int 21h
    jc umb_done
    mov ax,5801h
    mov bx,41h
    int 21h
    jc restore_link
    mov ah,48h
    mov bx,resident_paragraphs
    int 21h
    jc restore_strategy
    mov umb_segment,ax
    push es
    mov bx,ax
    dec ax
    mov es,ax
    mov es:[1],bx
    mov word ptr es:[8],'EV'
    mov word ptr es:[10],'AS'
    pop es
restore_strategy:
    mov ax,5801h
    mov bx,old_strategy
    int 21h
restore_link:
    mov ax,5803h
    mov bx,old_link
    int 21h
umb_done:
    ret
S_UMB endp
install_sp dw 0
old_strategy dw 0
old_link dw 0
umb_segment dw 0
resident_paragraphs dw 0
force_low db 0
emm_sig db 'EMMXXXX0'
msg_loaded db 'Installed.',13,10,'$'
msg_cpu db 'requires a 386.',13,10,'$'
msg_font db 'No font.',13,10,'$'
msg_font20 db 'No XMS.',13,10,'$'
msg_vbe db 'No VBE.',13,10,'$'
msg_emm db 'No EMM.',13,10
        db 0D0h,0E8h,0D2h,0AAh,'EMM386',0A1h,0A3h,13,10,'$'
saved_vectors dw 3510h, offset old10
              dw 3508h, offset old8
              dw 3533h, offset old33
              dw 352fh, offset old2f
hook_vectors dw offset int10_handler, 2510h
             dw offset int8_handler, 2508h
             dw offset int33_handler, 2533h
             dw offset int2f_handler, 252fh
msg_usage db 'VESA [/N] [/25] [/AF]',13,10,'$'
INSTALL_TEXT ends
; End of the image. Install has its stack above it after initialize returns.
INSTALL_LAST segment byte public 'INSTALLEND'
public install_end
install_end label byte
INSTALL_LAST ends

; This class is ordered after compiler-generated BSS by the linker.
_BSS segment word public 'BSS'
bss_begin label byte
_BSS ends
_END segment byte public 'ZZEND'
core_end db 0
_END ends
; vesa_lfb.asm, the direct half of vesa_raster.asm and vesa_direct.c.
DIRECT_TEXT segment para public 'DIRECT'
direct_begin label byte
DIRECT_TEXT ends
DIRECT_END segment byte public 'DIRECTEND'
resident_end db 0
DIRECT_END ends
; The text buffer is idle until the first paint. The C part of installation
; lies in it: it is done by then. Install_buffer fills the rest and serves
; initialize(). The build script checks that both parts cover 8192 bytes.
INIT_TEXT segment para public 'INIT'
public text_transfer
text_transfer label byte
image_end equ text_transfer+8192
INIT_TEXT ends
_SCRATCH segment para public 'TAIL'
public install_buffer
install_buffer db OVERLAY_REST dup (0)
_SCRATCH ends
DGROUP group _BSS, _END, DIRECT_TEXT, DIRECT_END, INIT_TEXT, _SCRATCH, INSTALL_TEXT, INSTALL_LAST
end start
