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

slb_screen:
    pusha
    mov ax, 0x0003
    int 0x10
    SLB_LINE 1, 3, 0x0E, slb_logo1
    SLB_LINE 2, 3, 0x0E, slb_logo2
    SLB_LINE 3, 3, 0x0E, slb_logo3
    SLB_LINE 4, 3, 0x0E, slb_logo4
    SLB_LINE 5, 3, 0x0E, slb_logo5
    SLB_LINE 6, 3, 0x0A, slb_title
    SLB_LINE 8, 3, 0x0A, slb_rule
    SLB_LINE 9, 3, 0x07, slb_platform
    ; BIOS error printing starts beneath the boot UI.
    mov ah, 0x02
    xor bh, bh
    mov dx, 0x1003
    int 0x10
    popa
    ret

slb_boot_menu:
    pusha
    SLB_LINE 11, 3, 0xA0, slb_entry
    SLB_LINE 12, 3, 0x0A, slb_hint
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
    SLB_LINE 13, 3, 0x0E, slb_loading
    popa
    ret

slb_logo1 db ' ____    _     ____      ____',0
slb_logo2 db '/ ___|  | |   | __ )    / __ \',0
slb_logo3 db '\___ \  | |   |  _ \   | |  | |',0
slb_logo4 db ' ___) | | |___| |_) |  | |__| |',0
slb_logo5 db '|____/  |_____|____/   |__[]__|',0
slb_title db 'System Load&Boot  |  Adava Software',0
slb_rule db '----------------------------------------------------------',0
slb_platform db 'i386 BIOS  /  FAT12 floppy  /  SKRN',0
slb_entry db '  System/1                                                ',0
slb_hint db 'ENTER: Boot     Automatic boot enabled',0
slb_loading db 'Loading SKRN...',0
slb_start_tick dw 0
slb_ticks dw 0
%endif
