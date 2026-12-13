%ifndef SLB_BIOS_MEMORY_INC
%define SLB_BIOS_MEMORY_INC
%define MB_INFO 0x5000
%define MB_MAP (MB_INFO+24)
%define MAX_MAP 64
%define LOAD_BASE 0x00100000
%define IDENTITY_LIMIT 0x04000000

; E820 map is copied directly into a Multiboot2 type-6 tag.
; Require usable memory above 1 MiB and limit payloads to the kernel's
; present 64 MiB identity mapping. Fail if firmware cannot provide a map.
slb_memory:
    xor ax, ax
    mov es, ax
    mov di, MB_INFO
    mov cx, 0x1800/2
    cld
    rep stosw
    mov dword [MB_INFO+8], 6
    mov dword [MB_INFO+16], 24
    mov di, MB_MAP
    xor ebx, ebx
    mov word [map_count], 0
    mov word [map_calls], 0
.next:
    inc word [map_calls]
    cmp word [map_calls], 128
    ja bad_memory
    cmp word [map_count], MAX_MAP
    jae bad_memory
    mov dword [es:di+20], 1
    mov eax, 0xe820
    mov edx, 0x534d4150
    mov ecx, 24
    push di
    push ds
    push es
    int 0x15
    pop es
    pop ds
    pop di
    jc bad_memory
    cmp eax, 0x534d4150
    jne bad_memory
    cmp ecx, 20
    jb bad_memory
    cmp ecx, 24
    jb .length
    test dword [es:di+20], 1
    jz .continue
.length:
    mov eax, [es:di+8]
    or eax, [es:di+12]
    jz .continue
    mov dword [es:di+20], 0
    add di, 24
    inc word [map_count]
.continue:
    test ebx, ebx
    jnz .next
    mov [mb_next], di
    movzx eax, di
    sub eax, MB_INFO+8
    mov [MB_INFO+12], eax
    mov si, MB_MAP
    mov cx, [map_count]
    jcxz bad_memory_near
.find_usable:
    cmp dword [si+16], 1
    jne .next_region
    cmp dword [si+4], 0
    jne .next_region
    cmp dword [si], LOAD_BASE
    ja .next_region
    mov eax, [si]
    add eax, [si+8]
    jc .cap
    cmp dword [si+12], 0
    jne .cap
    cmp eax, IDENTITY_LIMIT
    jbe .candidate
.cap:
    mov eax, IDENTITY_LIMIT
.candidate:
    cmp eax, [memory_limit]
    jbe .next_region
    mov [memory_limit], eax
.next_region:
    add si, 24
    loop .find_usable
    ; Conservatively exclude overlapping reserved ranges above LOAD_BASE.
    mov si, MB_MAP
    mov cx, [map_count]
.reserved:
    cmp dword [si+16], 1
    je .next_reserved
    cmp dword [si+4], 0
    jne .next_reserved
    mov eax, [si]
    cmp eax, [memory_limit]
    jae .next_reserved
    cmp eax, LOAD_BASE
    jae .trim
    mov edx, eax
    add edx, [si+8]
    jc bad_memory
    cmp dword [si+12], 0
    jne bad_memory
    cmp edx, LOAD_BASE
    ja bad_memory
    jmp .next_reserved
.trim:
    mov [memory_limit], eax
.next_reserved:
    add si, 24
    loop .reserved
    cmp dword [memory_limit], LOAD_BASE
    jbe bad_memory
    ret
bad_memory_near:
    jmp bad_memory

; Enable the fast A20 gate and verify address independence. Preserve
; the bytes at 0000:0500 and FFFF:0510.
slb_a20:
    pushf
    cli
    push es
    push ax
    push bx
    in al, 0x92
    and al, 0xfe
    or al, 2
    out 0x92, al
    mov ax, 0xffff
    mov es, ax
    mov al, [0x0500]
    mov ah, [es:0x0510]
    mov byte [0x0500], 0
    mov byte [es:0x0510], 0xff
    mov bl, [0x0500]
    mov [es:0x0510], ah
    mov [0x0500], al
    test bl, bl
    pop bx
    pop ax
    pop es
    jnz .fail
    popf
    ret
.fail:
    popf
    jmp bad_memory

; Install a flat FS segment while returning to real mode. Interrupts
; remain disabled until the caller has finished the high-memory copy.
slb_flat_fs:
    lgdt [slb_gdt_ptr]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp 0x08:.protected
.protected:
    mov ax, 0x10
    mov fs, ax
    mov eax, cr0
    and eax, 0xfffffffe
    mov cr0, eax
    jmp 0x0000:.real
.real:
    ret

; EDI destination, DS:SI source, CX byte count. Preserve all registers.
slb_copy_high:
    pushf
    cli
    pushad
    call slb_flat_fs
    cld
    jcxz .done
.copy:
    lodsb
    mov [fs:edi], al
    inc edi
    loop .copy
.done:
    xor ax, ax
    mov fs, ax
    popad
    popf
    ret

; EDI destination, ECX byte count. Clear kernel BSS.
slb_zero_high:
    pushf
    cli
    pushad
    call slb_flat_fs
    xor al, al
    test ecx, ecx
    jz .done
.zero:
    mov [fs:edi], al
    inc edi
    dec ecx
    jnz .zero
.done:
    xor ax, ax
    mov fs, ax
    popad
    popf
    ret

; EAX ISO extent, EDX exact file bytes, EDI destination.
; Bounds check both the ISO and the usable RAM range before any copy.
slb_load_file:
    call iso_check_extent
    jc bad_iso
    cmp edi, LOAD_BASE
    jb bad_memory
    mov ecx, edi
    add ecx, edx
    jc bad_memory
    cmp ecx, [memory_limit]
    ja bad_memory
    mov [file_start], edi
    mov [file_end], ecx
    mov [load_lba], eax
    mov [load_remaining], edx
    mov [load_dest], edi
.next:
    mov eax, [load_lba]
    call iso_read_sector
    jc disk_fail
    mov ecx, [load_remaining]
    cmp ecx, 2048
    jbe .copy
    mov ecx, 2048
.copy:
    mov edi, [load_dest]
    mov si, iso_buffer
    call slb_copy_high
    add [load_dest], ecx
    sub [load_remaining], ecx
    jz .done
    inc dword [load_lba]
    jmp .next
.done:
    ret

align 8
slb_gdt:
    dq 0
    dq 0x00009a000000ffff ; 16-bit protected-mode code, base zero
    dq 0x00cf92000000ffff ; flat data
    dq 0x00cf9a000000ffff ; 32-bit protected-mode code
slb_gdt_end:
slb_gdt_ptr:
    dw slb_gdt_end-slb_gdt-1
    dd slb_gdt
memory_limit dd 0
map_count dw 0
map_calls dw 0
mb_next dw 0
file_start dd 0
file_end dd 0
load_lba dd 0
load_remaining dd 0
load_dest dd 0
%endif
