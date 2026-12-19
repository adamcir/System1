BITS 16
ORG 0x7C00

%ifndef STAGE2_LBA
%define STAGE2_LBA 1
%endif

%ifndef STAGE2_SECTORS
%define STAGE2_SECTORS 24
%endif

%ifndef RESERVED_SECTORS
%define RESERVED_SECTORS 80
%endif

jmp short start
nop

; BIOS Parameter Block (standard 1.44MB FAT12)
OEMLabel            db 'SLBBOOT '
BytesPerSector      dw 512
SectorsPerCluster   db 1
ReservedSectors     dw RESERVED_SECTORS
NumberOfFATs        db 2
RootEntries         dw 224
TotalSectors16      dw 2880
Media               db 0xF0
SectorsPerFAT       dw 9
SectorsPerTrack     dw 18
NumberOfHeads       dw 2
HiddenSectors       dd 0
TotalSectors32      dd 0
DriveNumber         db 0
Reserved1           db 0
BootSignature       db 0x29
VolumeID            dd 0x53314D47
VolumeLabel         db 'SYSTEM1 FLOP'
FileSystemType      db 'FAT12   '

start:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    sti

    mov [boot_drive], dl
    cld
    mov si, msg_loading
    call print

    mov bx, 0x7E00
    mov ax, STAGE2_LBA
    mov cx, STAGE2_SECTORS

.load_loop:
    push ax
    push bx
    call read_sector_lba
    jc disk_error
    pop bx
    pop ax

    add bx, 512
    inc ax
    loop .load_loop

    mov dl, [boot_drive]
    jmp 0x0000:0x7E00

read_sector_lba:
    ; IN: AX=lba, BX=dest, DL=drive
    push ax
    push bx
    push cx
    push dx
    push si

    mov [last_lba], ax
    mov byte [attempts], 3
.retry:
    mov ax, [last_lba]
    xor dx, dx
    mov cx, 18
    div cx              ; AX=temp, DX=sector_index
    mov cl, dl
    inc cl              ; sector number (1-18)

    xor dx, dx
    mov si, 2
    div si              ; AX=cylinder, DX=head

    mov ch, al          ; cylinder low 8
    mov dh, dl          ; head
    and cl, 0x3F

    mov dl, [boot_drive]
    mov ax, 0x0201
    push bx
    push ds
    push es
    stc
    int 0x13
    pop es
    pop ds
    pop bx
    jnc .done
    mov [last_error], ah
    dec byte [attempts]
    jz .failed
    push bx
    push ds
    push es
    xor ah, ah
    mov dl, [boot_drive]
    int 0x13
    pop es
    pop ds
    pop bx
    jmp .retry
.failed:
    stc
.done:
    pop si
    pop dx
    pop cx
    pop bx
    pop ax
    ret

disk_error:
    mov si, msg_disk
    call print
    mov ax, [last_lba]
    call hex16
    mov si, msg_code
    call print
    xor ax, ax
    mov al, [last_error]
    call hex16
    mov dx, 0x3f2
    mov al, 0x0c
    out dx, al
    cli
.hang:
    hlt
    jmp .hang

print:
    pusha
    xor bx, bx
.next:
    lodsb
    test al, al
    jz .done
    mov ah, 0x0e
    int 0x10
    jmp .next
.done:
    popa
    ret

hex16:
    pusha
    mov cx, 4
.next:
    rol ax, 4
    push ax
    and al, 15
    add al, '0'
    cmp al, '9'
    jbe .digit
    add al, 7
.digit:
    mov ah, 0x0e
    xor bx, bx
    int 0x10
    pop ax
    loop .next
    popa
    ret

boot_drive db 0
last_lba dw 0
last_error db 0
attempts db 0
msg_loading db 'SLB: Loading stage 2...',13,10,0
msg_disk db 'SLB stage 1: disk read failed. LBA=',0
msg_code db ' BIOS AH=',0

times 510-($-$$) db 0
dw 0xAA55
