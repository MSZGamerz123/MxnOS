; stage1.asm — MxnOS standalone bootloader, stage 1 (MBR boot sector)
;
; Loaded by the BIOS at 0x7C00 from the first hard disk. Prints a
; banner, loads stage 2 from disk with BIOS INT 13h (CHS), and
; hands off. Ends with the 0x55AA signature. NO GRUB anywhere
; in this path — the BIOS loads this sector, and this sector
; loads everything else.
;
; Layout of the disk image (see build_boot_img.py):
;   LBA 0          this sector (512 bytes)
;   LBA 1..32      stage 2 (32 sectors, 16 KB max)
;   LBA 33..1697   bzImage (852,480 bytes, 1665 sectors)
;   LBA 1698..3080 initramfs (708,096 bytes, 1383 sectors)
;
; Stage 2 sits entirely inside track 0 (63 sectors/track), so one
; CHS read from cylinder 0, head 0, sector 2 reaches it under any
; standard geometry. DL on entry is the BIOS boot drive — it is
; saved and used, never assumed to be 0x80.

%ifndef STAGE2_SECTORS
%define STAGE2_SECTORS 32
%endif

BITS 16
ORG 0x7C00

start:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    mov [boot_drive], dl        ; BIOS boot drive (0x80 = first HDD)
    sti

    mov si, msg_banner
    call bios_puts
    mov si, msg_loading
    call bios_puts

    ; Read stage 2 into 0x1000. 3 attempts, disk reset before each.
    mov cx, 3
.read_try:
    push cx
    mov ah, 0x00                ; reset disk system
    mov dl, [boot_drive]
    int 0x13
    mov ax, 0x0200 | STAGE2_SECTORS  ; AH=02 read, AL=sector count
    mov bx, 0x1000              ; ES:BX = 0x0000:0x1000
    mov ch, 0                   ; cylinder 0
    mov cl, 2                   ; sector 2 = LBA 1
    mov dh, 0                   ; head 0
    mov dl, [boot_drive]
    int 0x13
    jnc .ok
    pop cx
    loop .read_try
    mov si, msg_disk_err
    call bios_puts
    jmp halt
.ok:
    pop cx
    mov si, msg_ok
    call bios_puts
    jmp 0x0000:0x1000           ; stage 2 starts in real mode

halt:
    cli
    hlt
    jmp halt

; DS:SI = NUL-terminated string, printed with BIOS teletype.
bios_puts:
    lodsb
    or al, al
    jz .done
    mov ah, 0x0E
    mov bx, 0x0007
    int 0x10
    jmp bios_puts
.done:
    ret

msg_banner:  db "MxnOS bootloader v0.1 (no GRUB)", 13, 10, 0
msg_loading: db "Loading stage 2...", 13, 10, 0
msg_ok:      db "Stage 2 loaded.", 13, 10, 0
msg_disk_err: db "BOOT FAIL: disk read error", 13, 10, 0

boot_drive: db 0

    times 510 - ($ - $$) db 0
    dw 0xAA55
