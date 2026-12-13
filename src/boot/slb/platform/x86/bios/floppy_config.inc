%ifndef SLB_FLOPPY_CONFIG_INC
%define SLB_FLOPPY_CONFIG_INC
; Read /BOOT/SLB/SLB.CFG. v0.1: one FAT directory sector at each
; level, config <=511 bytes in a single sector. Missing file uses defaults.
; DS=ES=0, boot_dir_buffer contains BOOT's first directory sector.
slb_read_config:
    pusha
    mov si, boot_dir_buffer
    mov di, slb_dir_name
    call slb_find_entry
    jc .default
    test byte [si+11], 0x10
    jz .invalid
    call slb_entry_lba
    jc .invalid
    mov bx, slb_dir_buffer
    call read_lba_sector
    jc .io_error
    mov si, slb_dir_buffer
    mov di, slb_cfg_name
    call slb_find_entry
    jc .default
    test byte [si+11], 0x18
    jnz .invalid
    cmp word [si+30], 0
    jne .invalid
    mov cx, [si+28]
    cmp cx, 511
    ja .invalid
    test cx, cx
    jz .invalid
    call slb_entry_lba
    jc .invalid
    mov bx, slb_cfg_buffer
    call read_lba_sector
    jc .io_error
    mov bx, cx
    mov byte [slb_cfg_buffer+bx], 0
    mov si, slb_cfg_buffer
    call slb_parse_config
    jc .invalid
.default:
    popa
    ret
.invalid:
    popa
    mov si, slb_bad_config
    call print
    jmp halt
.io_error:
    popa
    jmp disk_fail

; Return matching entry SI, CF=1 if missing. DI points to FAT short name.
slb_find_entry:
    mov dx, 16
.loop:
    cmp byte [si], 0
    je .missing
    cmp byte [si], 0xE5
    je .next
    cmp byte [si+11], 0x0F
    je .next
    push si
    push di
    mov cx, 11
    repe cmpsb
    pop di
    pop si
    je .found
.next:
    add si, 32
    dec dx
    jnz .loop
.missing:
    stc
    ret
.found:
    clc
    ret

; FAT12 single-sector cluster -> LBA, bound to standard floppy size.
slb_entry_lba:
    mov ax, [si+26]
    cmp ax, 2
    jb .bad
    cmp ax, 0xFF0
    jae .bad
    sub ax, 2
    add ax, [data_lba]
    jc .bad
    cmp ax, 2880
    jae .bad
    clc
    ret
.bad:
    stc
    ret

slb_dir_name db 'SLB        '
slb_cfg_name db 'SLB     CFG'
slb_bad_config db 'SLB: invalid /boot/slb/slb.cfg', 13, 10, 0
align 2
slb_dir_buffer times 512 db 0
slb_cfg_buffer times 520 db 0
%endif
