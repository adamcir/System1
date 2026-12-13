%ifndef SLB_CONFIG_INC
%define SLB_CONFIG_INC
; Shared bounded v0.1 config grammar. SI points to a NUL-terminated
; buffer with at least eight bytes of accessible trailing padding.
; CF=1 on invalid syntax; caller must stop boot rather than use partial data.
slb_parse_config:
    pusha
.parse:
    cmp byte [si], 0
    je .default
    cmp byte [si], 10
    je .advance
    cmp byte [si], 13
    je .advance
    cmp byte [si], '#'
    je .comment
    cmp dword [si], 'time'
    jne .kernel
    cmp dword [si+4], 'out='
    jne .invalid
    add si, 8
    lodsb
    sub al, '0'
    cmp al, 9
    ja .invalid
    mov [slb_timeout], al
    jmp .eol
.kernel:
    cmp dword [si], 'kern'
    jne .invalid
    cmp word [si+4], 'el'
    jne .invalid
    cmp byte [si+6], '='
    jne .invalid
    add si, 7
    ; Convert an uppercase 8.3 SKR filename to the FAT short name.
    mov dword [kernel_name], 0x20202020
    mov dword [kernel_name+4], 0x20202020
    mov di, kernel_name
    xor cx, cx
.name:
    lodsb
    cmp al, '.'
    je .extension
    cmp cx, 8
    jae .invalid
    cmp al, 'A'
    jb .digit
    cmp al, 'Z'
    jbe .store
.digit:
    cmp al, '0'
    jb .special
    cmp al, '9'
    jbe .store
.special:
    cmp al, '_'
    je .store
    cmp al, '-'
    jne .invalid
.store:
    mov [di], al
    inc di
    inc cx
    jmp .name
.extension:
    test cx, cx
    jz .invalid
    cmp word [si], 'SK'
    jne .invalid
    cmp byte [si+2], 'R'
    jne .invalid
    add si, 3
.eol:
    cmp byte [si], 0
    je .default
    cmp byte [si], 10
    je .advance
    cmp byte [si], 13
    jne .invalid
.advance:
    inc si
    jmp .parse
.comment:
    lodsb
    test al, al
    jz .default
    cmp al, 10
    jne .comment
    jmp .parse
.default:
    popa
    clc
    ret
.invalid:
    popa
    stc
    ret

slb_timeout db 3
kernel_name db 'KERNEL  SKR'
%endif
