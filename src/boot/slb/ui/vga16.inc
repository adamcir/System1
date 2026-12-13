%ifndef SLB_VGA16_INC
%define SLB_VGA16_INC
; BIOS x86 text-mode frontend. No kernel or SMOD dependency.
; DS=0. Draw ASCIIZ at VGA byte offset DI with attribute AH.
slb_draw:
    push es
    pusha
    push ax
    mov ax, 0xB800
    mov es, ax
    pop ax
    cld
.loop:
    lodsb
    test al, al
    jz .done
    stosw
    jmp .loop
.done:
    popa
    pop es
    ret

%macro SLB_LINE 4
    mov di, 2 * (80 * %1 + %2)
    mov ah, %3
    mov si, %4
    call slb_draw
%endmacro

%define SLB_BG       0x2F ; white on green (installer C_BG)
%define SLB_TITLE    0x6F ; white on VGA brown / orange approximation
%define SLB_DIALOG   0x70 ; black on light gray (installer C_DIALOG)
%define SLB_SELECTED 0x1F ; white on blue (installer C_HILITE)
%define SLB_ACCENT   0x2A ; light green on green

; Fill the entire screen, with a solid background instead of black gaps.
slb_fill:
    push es
    pusha
    mov bx, 0xB800
    mov es, bx
    xor di, di
    mov ax, (SLB_BG << 8) | ' '
    mov cx, 80*25
    cld
    rep stosw
    popa
    pop es
    ret

slb_screen:
    pusha
    mov ax, 0x0003
    int 0x10
    ; Save BIOS cursor shape, then hide it during the menu.
    mov ah, 0x03
    xor bh, bh
    int 0x10
    mov [slb_cursor_shape], cx
    mov ah, 0x01
    mov ch, 0x20
    xor cl, cl
    int 0x10
    call slb_fill
    SLB_LINE 1, 3, SLB_BG, slb_logo1
    SLB_LINE 2, 3, SLB_BG, slb_logo2
    SLB_LINE 3, 3, SLB_BG, slb_logo3
    SLB_LINE 4, 3, SLB_BG, slb_logo4
    SLB_LINE 5, 3, SLB_BG, slb_logo5
    SLB_LINE 6, 3, SLB_BG, slb_title
    SLB_LINE 8, 3, SLB_ACCENT, slb_rule
    ; BIOS error printing starts beneath the boot UI.
    mov ah, 0x02
    xor bh, bh
    mov dx, 0x1003
    int 0x10
    popa
    ret

slb_boot_menu:
    pusha
    SLB_LINE 9, 3, SLB_TITLE, slb_menu_title
    SLB_LINE 10, 3, SLB_DIALOG, slb_menu_blank
    SLB_LINE 11, 3, SLB_SELECTED, slb_entry
    SLB_LINE 12, 3, SLB_DIALOG, slb_menu_blank
    cmp byte [slb_timeout], 0
    je .hint_immediate
    SLB_LINE 14, 3, SLB_TITLE, slb_hint
    jmp .hint_done
.hint_immediate:
    SLB_LINE 14, 3, SLB_TITLE, slb_hint_now
.hint_done:
    ; Wait for Enter or automatic boot. BIOS timer ticks at about 18.2 Hz.
    xor ax, ax
    mov al, [slb_timeout]
    mov bx, 18
    mul bx
    mov [slb_ticks], ax
    test ax, ax
    jz .boot
    xor ah, ah
    int 0x1A
    mov [slb_start_tick], dx
.wait:
    mov ah, 0x01
    int 0x16
    jz .time
    xor ah, ah
    int 0x16
    cmp al, 13
    je .boot
.time:
    xor ah, ah
    int 0x1A
    sub dx, [slb_start_tick]
    cmp dx, [slb_ticks]
    jb .wait
.boot:
    SLB_LINE 15, 3, SLB_BG, slb_loading
    popa
    ret

; Do not leave the OS with a hidden cursor.
slb_restore_cursor:
    pusha
    mov ah, 0x01
    mov cx, [slb_cursor_shape]
    int 0x10
    popa
    ret

slb_logo1 db ' ____    _        ___     ____       __________',0
slb_logo2 db '/ ___|  | |      ( _ )   | __ )     |  _____   |',0
slb_logo3 db '\___ \  | |      / _ \/\ |  _ \     | |_____|  |',0
slb_logo4 db ' ___) | | |___  | (_>  < | |_) |    |    (O)   |',0
slb_logo5 db '|____/  |_____|  \___/\/ |____/     |____[_]___|',0
slb_title db 'System Load&Boot  |  Adava Software',0
slb_rule db '----------------------------------------------------------',0
slb_menu_title db '  Select operating system                                 ',0
slb_menu_blank db '                                                          ',0
slb_entry db '  System/1                                                ',0
slb_hint db '  ENTER: Boot    Automatic boot enabled                   ',0
slb_hint_now db '  Automatic boot                                          ',0
slb_loading db 'Loading SKRN...',0
slb_cursor_shape dw 0
slb_start_tick dw 0
slb_ticks dw 0
%endif
