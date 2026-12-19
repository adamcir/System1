BITS 16
%include "ui/log_macros.inc"
ORG 0x7E00

%define KERNEL_LOAD_SEG 0x1000
%define BOOT_INFO_SEG   0x9000
%define FLOPPY_MAGIC    0x53314D47
%define CACHE_BASE      0x00100000
%define CACHE_MIN_KIB   6144       ; 6 MiB usable extended RAM; typically 8 MiB installed
%define MEMORY_LIMIT    0x01000000 ; must match floppy kernel paging cap
%define BOUNCE_SEG      0x6000     ; after maximum SKRN extent; before boot info

start:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7E00
    sti

    mov [boot_drive], dl

    ; System Load&Boot: local firmware console, no serial mirror.
    cld
    call slb_screen

    SLB_LOG log_bpb
    ; Read boot sector BPB
    mov ax, 0
    mov bx, boot_sector
    call read_lba_sector
    jc disk_fail

    mov ax, [boot_sector + 11]  ; bytes per sector
    cmp ax, 512
    jne bad_fs

    mov ax, [boot_sector + 22]  ; sectors per FAT
    test ax, ax
    jz bad_fs
    cmp ax, 9
    ja bad_fs
    mov [sectors_per_fat], ax

    mov al, [boot_sector + 16]  ; number of FATs
    xor ah, ah
    cmp ax, 2
    jne bad_fs
    mov [num_fats], ax

    mov ax, [boot_sector + 17]  ; root entries
    cmp ax, 224
    jne bad_fs
    cmp byte [boot_sector+13], 1
    jne bad_fs
    cmp word [boot_sector+24], 18
    jne bad_fs
    cmp word [boot_sector+26], 2
    jne bad_fs
    mov [root_entries], ax

    ; root_dir_sectors = (root_entries*32 + 511) / 512
    mov ax, [root_entries]
    shl ax, 5
    add ax, 511
    mov bx, 512
    xor dx, dx
    div bx
    mov [root_dir_sectors], ax

    mov ax, [boot_sector + 14] ; reserved sectors
    test ax, ax
    jz bad_fs
    cmp ax, 2880
    jae bad_fs
    mov [fat_lba], ax

    ; root_lba = fat_lba + num_fats * sectors_per_fat
    mov ax, [num_fats]
    mul word [sectors_per_fat]
    add ax, [fat_lba]
    jc bad_fs
    mov [root_lba], ax

    ; data_lba = root_lba + root_dir_sectors
    mov ax, [root_lba]
    add ax, [root_dir_sectors]
    jc bad_fs
    mov dx, [boot_sector+19] ; FAT volume may end before swap tail
    test dx, dx
    jnz .volume_size
    cmp word [boot_sector+34], 0
    jne bad_fs
    mov dx, [boot_sector+32]
.volume_size:
    cmp dx, 2880
    ja bad_fs
    cmp ax, dx
    jae bad_fs
    mov [volume_sectors], dx
    mov [data_lba], ax

    SLB_LOG log_fat
    ; Read FAT #1 into memory
    mov di, fat_buffer
    mov ax, [fat_lba]
    mov cx, [sectors_per_fat]
.read_fat:
    push ax
    push cx
    mov bx, di
    call read_lba_sector
    jc disk_fail
    add di, 512
    pop cx
    pop ax
    inc ax
    loop .read_fat

    SLB_LOG log_root
    ; Cache the complete FAT12 root directory in low memory.
    ; The kernel can use this metadata without needing a full floppy image.
    mov ax, [root_lba]
    mov cx, [root_dir_sectors]
    mov di, root_buffer
.read_root:
    push ax
    push cx
    mov bx, di
    call read_lba_sector
    jc disk_fail
    pop cx
    pop ax
    inc ax
    add di, 512
    loop .read_root

    SLB_LOG log_bootdir
    ; Search BOOT directory in the cached root directory.
    mov si, root_buffer
    mov dx, [root_entries]
.scan_root_entries:
    cmp byte [si], 0x00
    je kernel_not_found
    cmp byte [si], 0xE5
    je .next_root_entry

    push si
    mov di, boot_dir_name
    mov cx, 11
    repe cmpsb
    pop si
    je boot_dir_found

.next_root_entry:
    add si, 32
    dec dx
    jnz .scan_root_entries
    jmp kernel_not_found

boot_dir_found:

    ; Get cluster of BOOT directory
    call slb_entry_lba
    jc bad_fs

    ; Load BOOT directory into its own buffer. root_buffer must remain an
    ; untouched cache of the FAT12 root directory for the kernel.
    mov bx, boot_dir_buffer
    call read_lba_sector
    jc disk_fail

    SLB_LOG log_config
    mov byte [slb_timeout], 0 ; default to immediate floppy boot
    call slb_read_config
    call slb_boot_menu

    SLB_LOG log_lookup
    ; Search the configured SKRN in BOOT directory sector
    mov si, boot_dir_buffer
    mov dx, 16            ; 16 entries in 512-byte sector
.scan_boot_entries:
    cmp byte [si], 0x00
    je kernel_not_found
    cmp byte [si], 0xE5
    je .next_boot_entry

    push si
    mov di, kernel_name
    mov cx, 11
    repe cmpsb
    pop si
    je kernel_found

.next_boot_entry:
    add si, 32
    dec dx
    jnz .scan_boot_entries
    jmp kernel_not_found

kernel_found:
    ; SI points to dir entry
    mov ax, [si + 26]
    mov [current_cluster], ax

    mov ax, [si + 28]
    mov [kernel_size], ax
    mov ax, [si + 30]
    mov [kernel_size + 2], ax

    ; Bound the FAT chain before any reads into the kernel region.
    mov eax, [kernel_size]
    cmp eax, 33
    jb bad_kernel
    cmp eax, 0x50000
    ja bad_kernel
    add eax, 511
    shr eax, 9
    mov [clusters_left], ax

    SLB_LOG log_load
    mov ax, KERNEL_LOAD_SEG
    mov [load_segment], ax

.load_clusters:
    mov ax, [current_cluster]
    cmp ax, 0xFF8
    jae done_loading
    cmp ax, 2
    jb bad_kernel
    cmp ax, 0xFF0
    jae bad_kernel
    mov dx, ax
    shr dx, 1
    add dx, ax
    inc dx
    mov bx, [sectors_per_fat]
    shl bx, 9
    cmp dx, bx
    jae bad_kernel
    cmp word [clusters_left], 0
    je bad_kernel
    dec word [clusters_left]

    ; lba = data_lba + cluster - 2
    sub ax, 2
    add ax, [data_lba]
    jc bad_kernel
    cmp ax, [volume_sectors]
    jae bad_kernel

    mov bx, 0
    mov es, [load_segment]
    call read_lba_sector_esbx
    jc disk_fail

    ; next write location += 512 bytes => segment + 0x20
    mov ax, [load_segment]
    add ax, 0x20
    mov [load_segment], ax

    ; next FAT12 cluster
    mov ax, [current_cluster]
    call fat12_next_cluster
    mov [current_cluster], ax
    jmp .load_clusters

done_loading:
    cmp word [clusters_left], 0
    jne bad_kernel
    SLB_LOG log_validate
    ; SKRN v1 header occupies the first 32 loaded bytes.
    mov ax, KERNEL_LOAD_SEG
    mov es, ax
    cmp dword [es:0], 0x4E524B53
    jne bad_kernel
    cmp word [es:4], 1
    jne bad_kernel
    cmp word [es:6], 1
    jne bad_kernel
    cmp dword [es:8], 32
    jne bad_kernel
    mov eax, [es:12]
    cmp eax, [kernel_size]
    jne bad_kernel
    mov edx, [es:16]
    cmp edx, eax
    jb bad_kernel
    cmp edx, 0x50000
    ja bad_kernel
    cmp dword [es:20], 0x10000
    jne bad_kernel
    cmp dword [es:28], 0
    jne bad_kernel
    add eax, 0x10000
    mov edx, [es:24]
    cmp edx, 0x10020
    jb bad_kernel
    cmp edx, eax
    jae bad_kernel
    mov [kernel_entry], edx
    SLB_LOG log_mem
    call query_extended_memory
    call enable_a20
    jc a20_fail
    mov ax, [extended_kib]
    cmp ax, CACHE_MIN_KIB
    jb .stream
    SLB_LOG log_prefetch
    call prefetch_volume
    jc .prefetch_fail
    mov dword [image_addr], CACHE_BASE
    SLB_LOG log_prefetch_ok
    jmp .finish
.prefetch_fail:
    ; A failed full read never exposes a partially filled cache. Keep the
    ; low-memory metadata and allow the kernel to enter recovery mode.
    SLB_LOG log_prefetch_fail
    jmp .finish
.stream:
    SLB_LOG log_lowmem
.finish:
    call floppy_motor_off

    SLB_LOG log_info
    ; Fill boot_info at BOOT_INFO_SEG:0
    mov ax, BOOT_INFO_SEG
    mov es, ax
    xor di, di

    xor eax, eax
    mov al, [boot_drive]
    stosd

    mov eax, 0x00010000
    stosd

    mov eax, [kernel_size]
    stosd

    mov eax, boot_sector
    stosd

    mov eax, fat_buffer
    stosd

    mov eax, root_buffer
    stosd

    xor eax, eax
    mov ax, [fat_lba]
    stosd

    xor eax, eax
    mov ax, [sectors_per_fat]
    stosd

    xor eax, eax
    mov ax, [root_lba]
    stosd

    xor eax, eax
    mov ax, [root_dir_sectors]
    stosd

    ; Member 11: floppy_image_addr, zero for streaming fallback.
    mov eax, [image_addr]
    stosd

    ; Member 12: extended memory size in KiB.
    xor eax, eax
    mov ax, [extended_kib]
    stosd

    SLB_LOG log_handoff
    call slb_restore_cursor
    call enter_protected_mode
    jmp $

kernel_not_found:
    mov si, msg_not_found
    jmp fatal
bad_kernel:
    mov si, msg_badkernel
    jmp fatal
bad_fs:
    mov si, msg_badfs
    jmp fatal
a20_fail:
    mov si, msg_a20
    jmp fatal
disk_fail:
    mov si, msg_disk
fatal:
    call slb_log
    call slb_error_dialog
halt:
    call floppy_motor_off
    cli
.hang:
    hlt
    jmp .hang

floppy_motor_off:
    ; DOR (0x3F2): keep controller enabled, all motor bits off.
    mov dx, 0x03F2
    mov al, 0x0C
    out dx, al
    ret

; AX = cluster
fat12_next_cluster:
    push bx
    push dx

    mov bx, ax
    mov dx, ax
    shr dx, 1
    add bx, dx              ; offset = n + n/2

    mov dx, [fat_buffer + bx]

    test ax, 1
    jz .even
    shr dx, 4
    and dx, 0x0FFF
    mov ax, dx
    jmp .done
.even:
    and dx, 0x0FFF
    mov ax, dx
.done:
    pop dx
    pop bx
    ret

; AX=lba, BX=offset in DS
read_lba_sector:
    push es
    xor dx, dx
    mov es, dx
    call read_lba_sector_esbx
    pop es
    ret

; AX=lba, ES:BX=dest
read_lba_sector_esbx:
    mov byte [io_count], 1
read_lba_sectors_esbx:
    pushad
    movzx eax, ax
    mov [slb_io_lba_value], eax
    mov byte [slb_io_attempt], 0
    mov byte [slb_io_error], 0
    cmp eax, 2880
    jae .invalid
.retry:
    inc byte [slb_io_attempt]
    call slb_disk_status
    mov ax, [slb_io_lba_value]
    xor dx, dx
    mov cx, 18
    div cx
    mov cl, dl
    inc cl
    xor dx, dx
    mov si, 2
    div si
    mov ch, al
    mov dh, dl
    mov dl, [boot_drive]
    pushad
    push ds
    push es
    mov ah, 0x02
    mov al, [io_count]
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
.invalid:
    mov byte [slb_io_error], 0x04
.failed:
    call slb_disk_status
    popad
    stc
    ret
.ok:
    mov byte [slb_io_error], 0
    cmp byte [slb_io_attempt], 1
    je .return_ok
    call slb_disk_status
.return_ok:
    popad
    clc
    ret

enter_protected_mode:
    cli
    lgdt [gdt_ptr]

    mov eax, cr0
    or eax, 1
    mov cr0, eax

    jmp 0x08:protected_mode

BITS 32
protected_mode:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x9FC00

    mov eax, FLOPPY_MAGIC
    mov ebx, 0x00090000
    jmp dword [kernel_entry]

BITS 16
print:
    mov ah, 0x0E
.next:
    lodsb
    test al, al
    jz .done
    int 0x10
    jmp .next
.done:
    ret

align 8
gdt_start:
    dq 0x0000000000000000
    dq 0x00CF9A000000FFFF
    dq 0x00CF92000000FFFF
    dq 0x00009A000000FFFF ; 16-bit protected-mode code for flat FS
gdt_end:

gdt_ptr:
    dw gdt_end - gdt_start - 1
    dd gdt_start

boot_drive       db 0
sectors_per_fat  dw 0
num_fats         dw 0
root_entries     dw 0
root_dir_sectors dw 0
fat_lba          dw 0
root_lba         dw 0
data_lba         dw 0
current_cluster  dw 0
load_segment     dw 0
kernel_size      dd 0
kernel_entry     dd 0
clusters_left    dw 0
extended_kib     dw 0
volume_sectors   dw 0
image_addr       dd 0
io_count         db 1
cache_lba        dw 0
cache_dest       dd 0
map_usable       dd 0x100000
map_ceiling      dd MEMORY_LIMIT
map_calls        dw 0
map_entry        times 24 db 0

log_bpb db 'FAT12: reading and validating boot sector / BPB',0
log_fat db 'FAT12: caching allocation table',0
log_root db 'FAT12: caching root directory',0
log_bootdir db 'FAT12: searching /BOOT directory',0
log_config db 'SLB: reading /BOOT/SLB/SLB.CFG (or defaults)',0
log_lookup db 'SKRN: locating selected kernel in /BOOT',0
log_load db 'SKRN: reading FAT12 cluster chain into physical 0x10000',0
log_validate db 'SKRN: checking signature, architecture, size and entry point',0
log_mem db 'BIOS: checking contiguous extended memory (E820 / AH=88h)',0
log_prefetch db 'FAT12: prefetching volume by track into RAM (0x00100000)',0
log_prefetch_ok db 'FAT12: RAM snapshot complete; switching floppy motor off',0
log_prefetch_fail db 'WARN: prefetch failed; using streaming recovery mode',0
log_lowmem db 'FAT12: low memory, using streaming mode',0
log_info db 'SLB: building floppy handoff and FAT metadata pointers',0
log_handoff db 'SLB: enabling A20, switching to protected mode, entering SKRN',0
msg_not_found db 'SLB: configured SKRN not found', 0
msg_badkernel db 'Invalid SKRN kernel', 0
msg_badfs     db 'FAT12 expected', 0
msg_disk      db 'Disk read failure', 0
msg_a20       db 'Unable to enable A20 address line',0
boot_dir_name db 'BOOT       '

%include "ui/vga16.inc"
%include "core/config.inc"
%include "platform/x86/bios/floppy_config.inc"
%include "platform/x86/bios/floppy_prefetch.inc"

align 2
boot_sector:     times 512 db 0
fat_buffer:      times 4608 db 0
root_buffer:     times 7168 db 0
boot_dir_buffer: times 512 db 0
