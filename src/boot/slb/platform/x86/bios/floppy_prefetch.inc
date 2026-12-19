; Floppy BIOS cache loader: no kernel dependencies, all disk I/O uses
; conventional-memory track-aligned BIOS buffers. Snapshot only FAT sectors,
; never the optional physical swap tail.
query_extended_memory:
    pushad
    push es
    xor ax, ax
    mov es, ax
    xor ebx, ebx
.next:
    inc word [map_calls]
    cmp word [map_calls], 128
    ja .fallback
    mov di, map_entry
    mov dword [es:di+20], 1
    mov eax, 0xe820
    mov edx, 0x534d4150
    mov ecx, 24
    push ds
    push es
    int 0x15
    pop es
    pop ds
    jc .fallback
    cmp eax, 0x534d4150
    jne .fallback
    cmp ecx, 20
    jb .fallback
    cmp ecx, 24
    jb .length
    test dword [map_entry+20], 1
    jz .continue
.length:
    mov eax, [map_entry+8]
    or eax, [map_entry+12]
    jz .continue
    cmp dword [map_entry+4], 0
    jne .continue
    mov eax, [map_entry]
    cmp eax, MEMORY_LIMIT
    jae .continue
    mov edx, eax
    add edx, [map_entry+8]
    jc .cap
    cmp dword [map_entry+12], 0
    jne .cap
    cmp edx, MEMORY_LIMIT
    jbe .bounded
.cap:
    mov edx, MEMORY_LIMIT
.bounded:
    cmp edx, 0x100000
    jbe .continue
    cmp dword [map_entry+16], 1
    jne .reserved
    ; Only use a region that actually contains the 1 MiB boundary.
    cmp eax, 0x100000
    ja .continue
    cmp edx, [map_usable]
    jbe .continue
    mov [map_usable], edx
    jmp .continue
.reserved:
    cmp eax, 0x100000
    jae .trim
    mov eax, 0x100000
.trim:
    cmp eax, [map_ceiling]
    jae .continue
    mov [map_ceiling], eax
.continue:
    test ebx, ebx
    jnz .next
    mov eax, [map_usable]
    cmp eax, [map_ceiling]
    jbe .have_limit
    mov eax, [map_ceiling]
.have_limit:
    sub eax, 0x100000
    shr eax, 10
    mov [extended_kib], ax
    jmp .done
.fallback:
    ; AH88 is a contiguous-memory count, not a 32-bit physical address.
    ; Only use fallback when E820 was not available at all; do not override
    ; a partial/malformed map after one or more successful calls.
    cmp word [map_calls], 1
    jne .none
    push ds
    push es
    mov ah, 0x88
    int 0x15
    pop es
    pop ds
    jc .none
    cmp ax, (MEMORY_LIMIT-0x100000)/1024
    jbe .save
    mov ax, (MEMORY_LIMIT-0x100000)/1024
.save:
    mov [extended_kib], ax
    jmp .done
.none:
    mov word [extended_kib], 0
.done:
    pop es
    popad
    ret

; Do not assume port 92 succeeded. Check aliasing at 0x500 and 0x100500.
; The original bytes are always restored before returning.
enable_a20:
    pushf
    cli
    push ax
    in al, 0x92
    and al, 0xfe
    or al, 2
    out 0x92, al
    pop ax
    popf
    call check_a20
    jnc .done
    pushad
    push ds
    push es
    mov ax, 0x2401
    int 0x15
    pop es
    pop ds
    popad
    call check_a20
.done:
    ret

check_a20:
    pushf
    cli
    push es
    push ax
    push bx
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
    jnz .disabled
    popf
    clc
    ret
.disabled:
    popf
    stc
    ret

prefetch_volume:
    mov word [cache_lba], 0
    mov dword [cache_dest], CACHE_BASE
.next:
    mov ax, [cache_lba]
    cmp ax, [volume_sectors]
    jae .done
    ; Read only within one track and the FAT partition.
    xor dx, dx
    mov cx, 18
    div cx
    sub cx, dx
    mov ax, [volume_sectors]
    sub ax, [cache_lba]
    cmp cx, ax
    jbe .count
    mov cx, ax
.count:
    mov [io_count], cl
    mov ax, BOUNCE_SEG
    mov es, ax
    xor bx, bx
    mov ax, [cache_lba]
    call read_lba_sectors_esbx
    jnc .copy
    ; Older BIOSes/media may fail multi-sector requests. Try the first
    ; sector alone, then continue with the remaining track.
    cmp byte [io_count], 1
    je .failed
    mov byte [io_count], 1
    call read_lba_sectors_esbx
    jc .failed
.copy:
    call copy_cache_track
    movzx ax, byte [io_count]
    add [cache_lba], ax
    movzx eax, ax
    shl eax, 9
    add [cache_dest], eax
    jmp .next
.done:
    clc
    ret
.failed:
    stc
    ret

; Temporarily use a flat FS in real mode, as the ISO loader does.
; BIOS calls are made only after restoring ordinary segment limits.
copy_cache_track:
    pushf
    cli
    pushad
    push ds
    lgdt [gdt_ptr]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp 0x18:.protected
.protected:
    mov ax, 0x10
    mov fs, ax
    mov eax, cr0
    and eax, 0xfffffffe
    mov cr0, eax
    jmp 0x0000:.real
.real:
    mov edi, [cache_dest]
    movzx cx, byte [io_count]
    shl cx, 7
    mov ax, BOUNCE_SEG
    mov ds, ax
    xor si, si
    cld
.copy:
    lodsd
    mov [fs:edi], eax
    add edi, 4
    loop .copy
    xor ax, ax
    mov fs, ax
    pop ds
    popad
    popf
    ret
