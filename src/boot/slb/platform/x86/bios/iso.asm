BITS 16
%include "ui/log_macros.inc"
ORG 0x7c00
%define MB_INFO 0x5000
%define LOAD_BASE 0x00100000
%ifndef SLB_ARCH
%error "Specify SLB_ARCH=1 (i386) or 2 (x86_64)"
%endif

; El Torito no-emulation boot image. Firmware loads 16 KiB at 0000:7c00.
jmp 0x0000:start
start:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov esp, 0x7c00
    cld
    sti
    mov [boot_drive], dl
    call slb_screen
    SLB_LOG log_map
    call slb_memory
    SLB_LOG log_a20
    call slb_a20
    SLB_LOG log_iso
    call iso_open
    SLB_LOG log_config
    call iso_config
    call slb_boot_menu

    SLB_LOG log_lookup
    mov si, iso_kernel_name
    xor bl, bl
    call iso_lookup_boot
    jc missing_file
    mov [kernel_lba], eax
    mov [kernel_bytes], edx
    cmp edx, 96
    jbe bad_kernel
    call iso_read_sector
    jc disk_fail
    SLB_LOG log_validate
    cmp dword [iso_buffer], 'SKRN'
    jne bad_kernel
    cmp word [iso_buffer+4], 1
    jne bad_kernel
    cmp word [iso_buffer+6], SLB_ARCH
    jne bad_kernel
    cmp dword [iso_buffer+8], 32
    jne bad_kernel
    mov eax, [kernel_bytes]
    cmp eax, [iso_buffer+12]
    jne bad_kernel
    mov edx, [iso_buffer+16]
    cmp edx, eax
    jb bad_kernel
    cmp dword [iso_buffer+20], LOAD_BASE
    jne bad_kernel
    cmp dword [iso_buffer+28], 1
    jne bad_kernel
    add edx, LOAD_BASE
    jc bad_kernel
    cmp edx, [memory_limit]
    ja bad_memory
    mov [kernel_end], edx
    mov ecx, [iso_buffer+24]
    cmp ecx, LOAD_BASE+96
    jb bad_kernel
    add eax, LOAD_BASE
    jc bad_kernel
    cmp ecx, eax
    jae bad_kernel
    mov [kernel_entry], ecx
    SLB_LOG log_load
    mov eax, [kernel_lba]
    mov edx, [kernel_bytes]
    mov edi, LOAD_BASE
    call slb_load_file
    SLB_LOG log_bss
    mov edi, [file_end]
    mov ecx, [kernel_end]
    sub ecx, edi
    call slb_zero_high
    mov eax, [kernel_end]
    call next_aligned

    ; The early module set is discovered from the actual ISO directory.
    ; Missing optional modules are not synthesized by the bootloader.
    SLB_LOG log_modules
    mov si, modules_dir
    mov bl, 2
    call iso_lookup_boot
    jc .rootfs
    mov [modules_lba], eax
    mov [modules_bytes], edx
    mov word [module_cursor], module_table
.module:
    mov bx, [module_cursor]
    mov si, [bx]
    test si, si
    jz .rootfs
    call slb_log
    mov eax, [modules_lba]
    mov ecx, [modules_bytes]
    xor bl, bl
    call iso_lookup
    jc .next
    mov edi, [next_address]
    call slb_load_file
    mov bx, [module_cursor]
    mov si, [bx+2]
    call add_module
.next:
    add word [module_cursor], 4
    jmp .module
.rootfs:
    SLB_LOG log_rootfs
    mov si, rootfs_name
    xor bl, bl
    call iso_lookup_boot
    jc missing_file
    cmp edx, 32768
    jb bad_iso
    test edx, 511
    jnz bad_iso
    mov edi, [next_address]
    call slb_load_file
    mov si, rootfs_tag
    call add_module

    SLB_LOG log_handoff
    ; Finalize the MB2 information structure and enter the kernel.
    mov di, [mb_next]
    xor eax, eax
    stosd
    mov eax, 8
    stosd
    movzx eax, di
    sub eax, MB_INFO
    mov [MB_INFO], eax
    call slb_restore_cursor
    cli
    lgdt [slb_gdt_ptr]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp 0x18:protected_entry

; EAX end address -> page-aligned next free physical address.
next_aligned:
    add eax, 4095
    jc bad_memory
    and eax, 0xfffff000
    mov [next_address], eax
    ret

; Append one MB2 type-3 module tag using the actual file byte range.
; SI is a short static ASCIIZ module name.
add_module:
    mov di, [mb_next]
    mov bx, di
    mov eax, 3
    stosd
    xor eax, eax
    stosd
    mov eax, [file_start]
    stosd
    mov eax, [file_end]
    stosd
.name:
    lodsb
    stosb
    test al, al
    jnz .name
    movzx eax, di
    sub ax, bx
    mov [bx+4], eax
    add di, 7
    and di, 0xfff8
    cmp di, 0x67f8
    ja bad_memory
    mov [mb_next], di
    mov eax, [file_end]
    jmp next_aligned

bad_memory:
    mov si, msg_memory
    jmp fatal
bad_iso:
    mov si, msg_iso
    jmp fatal
bad_config:
    mov si, msg_config
    jmp fatal
bad_kernel:
    mov si, msg_kernel
    jmp fatal
missing_file:
    mov si, msg_missing
    jmp fatal
disk_fail:
    mov si, msg_disk
fatal:
    call slb_log
    call slb_error_dialog
.halt:
    cli
    hlt
    jmp .halt

BITS 32
protected_entry:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x7c00
    cld
    mov eax, 0x36d76289
    mov ebx, MB_INFO
    jmp dword [kernel_entry]

BITS 16
boot_drive db 0
kernel_lba dd 0
kernel_bytes dd 0
kernel_end dd 0
kernel_entry dd 0
next_address dd 0
modules_lba dd 0
modules_bytes dd 0
module_cursor dw 0

modules_dir db 'MODULES',0
rootfs_name db 'ROOTFS.ISO;1',0
rootfs_tag db 'rootfs',0
mod_com1 db 'COM1.MOD;1',0
mod_vga db 'VGA.MOD;1',0
mod_ps2 db 'PS2.MOD;1',0
mod_cmos db 'CMOS.MOD;1',0
mod_picpit db 'PICPIT.MOD;1',0
mod_fdc db 'FDC.MOD;1',0
tag_com1 db 'smod:com1.mod',0
tag_vga db 'smod:vga.mod',0
tag_ps2 db 'smod:ps2.mod',0
tag_cmos db 'smod:cmos.mod',0
tag_picpit db 'smod:picpit.mod',0
tag_fdc db 'smod:fdc.mod',0
module_table:
    dw mod_com1,tag_com1
    dw mod_vga,tag_vga
    dw mod_ps2,tag_ps2
    dw mod_cmos,tag_cmos
    dw mod_picpit,tag_picpit
    dw mod_fdc,tag_fdc
    dw 0,0
log_map db 'BIOS: collecting and validating E820 physical memory map',0
log_a20 db 'CPU: enabling and testing A20 address line',0
log_iso db 'ISO9660: reading volume descriptor and /BOOT directory',0
log_config db 'SLB: reading /BOOT/SLB/SLB.CFG (or defaults)',0
log_lookup db 'SKRN: locating selected kernel in /BOOT',0
log_validate db 'SKRN: validating header, target architecture and memory bounds',0
log_load db 'SKRN: copying kernel to physical 0x00100000',0
log_bss db 'SKRN: clearing BSS and aligning end of kernel',0
log_modules db 'SMOD: searching early driver modules',0
log_rootfs db 'ISO9660: loading root filesystem image',0
log_handoff db 'SLB: finalizing Multiboot2 handoff; entering protected mode',0
msg_memory db 'SLB: insufficient usable memory or unsupported BIOS memory map',0
msg_iso db 'SLB: invalid or unsupported ISO9660 media',0
msg_config db 'SLB: invalid /boot/slb/slb.cfg',0
msg_kernel db 'SLB: invalid SKRN or wrong architecture',0
msg_missing db 'SLB: required boot file missing',0
msg_disk db 'SLB: BIOS CD-ROM read failed',0

%include "core/config.inc"
%include "ui/vga16.inc"
%include "platform/x86/bios/iso9660.inc"
%include "platform/x86/bios/memory.inc"
; The image is fully loaded by the El Torito boot catalog.
times 16384-($-$$) db 0
