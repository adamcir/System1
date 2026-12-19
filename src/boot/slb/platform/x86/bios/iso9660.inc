%ifndef SLB_ISO9660_INC
%define SLB_ISO9660_INC
; BIOS EDD CD-ROM reader and bounded ISO9660 level-1 directory lookup.
; All sectors are 2048 bytes. No Rock Ridge/Joliet parsing is necessary.
; EAX=LBA, CF on BIOS error. Preserves registers and segment registers.
iso_read_sector:
    mov [slb_io_lba_value], eax
    mov byte [slb_io_error], 0
    mov byte [slb_io_attempt], 0
    cmp eax, [iso_blocks]
    jae .bad
    mov [iso_dap+8], eax
.retry:
    inc byte [slb_io_attempt]
    call slb_disk_status
    mov word [iso_dap+2], 1
    pushad
    push ds
    push es
    mov si, iso_dap
    mov dl, [boot_drive]
    mov ah, 0x42
    stc
    int 0x13
    pop es
    pop ds
    mov [slb_io_error], ah
    popad
    cld
    jnc .ok
    call slb_disk_status
    cmp byte [slb_io_attempt], 3
    jae .failed
    SLB_LOG slb_retry_msg
    pushad
    push ds
    push es
    xor ah, ah
    mov dl, [boot_drive]
    int 0x13
    pop es
    pop ds
    popad
    jmp .retry
.bad:
    mov byte [slb_io_error], 0x04
.failed:
    call slb_disk_status
    stc
    ret
.ok:
    mov byte [slb_io_error], 0
    cmp byte [slb_io_attempt], 1
    je .return_ok
    call slb_disk_status
.return_ok:
    clc
    ret

; EAX extent, EDX bytes, check that all sectors lie in the volume.
iso_check_extent:
    push eax
    push edx
    test edx, edx
    jz .bad
    add edx, 2047
    jc .bad
    shr edx, 11
    add eax, edx
    jc .bad
    cmp eax, [iso_blocks]
    ja .bad
    pop edx
    pop eax
    clc
    ret
.bad:
    pop edx
    pop eax
    stc
    ret

iso_open:
    mov eax, 16
    call iso_read_sector
    jc disk_fail
    cmp byte [iso_buffer], 1
    jne bad_iso
    cmp dword [iso_buffer+1], 'CD00'
    jne bad_iso
    cmp word [iso_buffer+5], 0x0131
    jne bad_iso
    cmp word [iso_buffer+128], 2048
    jne bad_iso
    mov eax, [iso_buffer+80]
    cmp eax, 17
    jb bad_iso
    mov [iso_blocks], eax
    cmp byte [iso_buffer+156], 34
    jb bad_iso
    cmp byte [iso_buffer+157], 0
    jne bad_iso
    mov eax, [iso_buffer+158]
    mov edx, [iso_buffer+166]
    call iso_check_extent
    jc bad_iso
    mov ecx, edx
    mov si, iso_boot_name
    mov bl, 2
    call iso_lookup
    jc missing_file
    mov [boot_lba], eax
    mov [boot_bytes], edx
    ret

; EAX directory LBA, ECX directory bytes, SI exact ISO identifier,
; BL=2 directory or 0 file. EAX extent / EDX length on success.
; CF means not found; malformed media stops with bad_iso.
iso_lookup:
    mov [lookup_lba], eax
    mov [lookup_bytes], ecx
    mov [lookup_name], si
    mov [lookup_kind], bl
    mov edx, ecx
    call iso_check_extent
    jc bad_iso
    cmp ecx, 0x100000
    ja bad_iso
    xor cx, cx
.name_len:
    lodsb
    test al, al
    jz .name_ready
    inc cx
    cmp cx, 31
    ja bad_iso
    jmp .name_len
.name_ready:
    mov [lookup_len], cl
.sector:
    mov eax, [lookup_lba]
    call iso_read_sector
    jc disk_fail
    mov bp, 2048
    cmp dword [lookup_bytes], 2048
    jae .scan
    mov bp, [lookup_bytes]
.scan:
    mov di, iso_buffer
.record:
    test bp, bp
    jz .next_sector
    movzx bx, byte [di]
    test bx, bx
    jz .next_sector
    cmp bx, 34
    jb bad_iso
    cmp bx, bp
    ja bad_iso
    movzx ax, byte [di+32]
    add ax, 33
    cmp ax, bx
    ja bad_iso
    mov al, [lookup_len]
    cmp al, [di+32]
    jne .next_record
    mov al, [di+25]
    and al, 2
    cmp al, [lookup_kind]
    jne .next_record
    push di
    add di, 33
    mov si, [lookup_name]
    movzx cx, byte [lookup_len]
    repe cmpsb
    pop di
    jne .next_record
    ; Reject extended attributes, interleaved or multi-extent files.
    cmp byte [di+1], 0
    jne bad_iso
    test byte [di+25], 0x80
    jnz bad_iso
    cmp word [di+26], 0
    jne bad_iso
    mov eax, [di+2]
    mov edx, [di+10]
    call iso_check_extent
    jc bad_iso
    clc
    ret
.next_record:
    add di, bx
    sub bp, bx
    jmp .record
.next_sector:
    cmp dword [lookup_bytes], 2048
    jbe .missing
    sub dword [lookup_bytes], 2048
    inc dword [lookup_lba]
    jmp .sector
.missing:
    stc
    ret

iso_lookup_boot:
    mov eax, [boot_lba]
    mov ecx, [boot_bytes]
    jmp iso_lookup

; Load shared config from /BOOT/SLB/SLB.CFG;1. ISO config is immutable
; after image creation, but interpreted by the loader at runtime.
iso_config:
    mov si, iso_slb_name
    mov bl, 2
    call iso_lookup_boot
    jc .done
    mov ecx, edx
    mov si, iso_config_name
    xor bl, bl
    call iso_lookup
    jc .done
    cmp edx, 511
    ja bad_config
    push edx
    call iso_read_sector
    jc disk_fail
    pop edx
    mov bx, dx
    mov byte [iso_buffer+bx], 0
    mov si, iso_buffer
    call slb_parse_config
    jc bad_config
.done:
    ; Convert common 8.3 name to an ISO identifier (NAME.SKR;1).
    mov si, kernel_name
    mov di, iso_kernel_name
    mov cx, 8
.convert:
    lodsb
    cmp al, ' '
    je .extension
    stosb
    loop .convert
.extension:
    mov si, iso_kernel_extension
.copy:
    lodsb
    stosb
    test al, al
    jnz .copy
    ret

align 4
iso_dap:
    db 16,0
    dw 1
    dw iso_buffer,0
    dq 0
iso_blocks dd 0xffffffff
boot_lba dd 0
boot_bytes dd 0
lookup_lba dd 0
lookup_bytes dd 0
lookup_name dw 0
lookup_kind db 0
lookup_len db 0
iso_boot_name db 'BOOT',0
iso_slb_name db 'SLB',0
iso_config_name db 'SLB.CFG;1',0
iso_kernel_extension db '.SKR;1',0
iso_kernel_name times 16 db 0
align 4
iso_buffer times 2048 db 0
%endif
