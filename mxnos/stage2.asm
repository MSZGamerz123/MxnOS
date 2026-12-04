; stage2.asm — MxnOS standalone bootloader, stage 2
;
; Loaded by stage 1 at 0x1000 (real mode). Does the whole job:
;   1. CPU driver: CPUID vendor / family / model / feature flags
;   2. RAM driver: BIOS e820 map, total usable RAM, map kept for Linux
;   3. A20 + switch to 32-bit protected mode
;   4. Storage driver: ATA PIO (hard disk) + ATAPI/ISO9660 (CD-ROM)
;   5. Network driver: PCI scan + e1000, frame-level send/receive
;      (ARP request to the QEMU gateway as the live test)
;   6. Linux hand-off: the proven M7b sequence (bootload.c) —
;      setup -> 0x90000, kernel -> 0x100000, initramfs -> 0x2000000,
;      boot_params + e820 + cmdline, GDT, far jump to 0x100000.
;
; Memory map (all physical, flat segments in protected mode):
;   0x04F0  e820 count (u16)        0x04F4  usable RAM total (u64)
;   0x0500  e820 entries (12 max, 24-byte stride from BIOS)
;   0x0700  CPU vendor (12 bytes + NUL), family/model/stepping,
;           feature flags EDX/ECX, VGA cursor at 0x0740
;   0x1000  this stage (up to 0x5000, 16 KB max)
;   0x6000  e1000 RX ring (512 B)   0x6200  e1000 TX ring (128 B)
;   0x6500  ATA IDENTIFY buffer     0x6600  ATAPI IDENTIFY buffer
;   0x6800  ISO9660 PVD (2048 B)    0x7000  ISO9660 root dir (2048 B)
;   0x7C00  real-mode stack (grows down)
;   0x8000  protected-mode stack (grows down)
;   0x30000 e1000 RX buffers (32 x 2048)
;   0x40000 e1000 TX buffer (2048)
;   0x90000 Linux setup + boot_params   0x9E000 command line
;   0x100000 bzImage protected-mode image
;   0x2000000 initramfs
;
; Disk layout (LBAs passed in by build_bootloader.sh):
;   BZ_LBA / BZ_SECTORS   bzImage (852,480 bytes = 1665 sectors)
;   RD_LBA / RD_SECTORS   initramfs (708,096 bytes = 1383 sectors)
; The first 32 sectors of the bzImage are the setup (16,384 bytes);
; the rest is the protected-mode kernel.

%ifndef BZ_LBA
%define BZ_LBA 33
%endif
%ifndef BZ_SECTORS
%define BZ_SECTORS 1665
%endif
%ifndef RD_LBA
%define RD_LBA 1698
%endif
%ifndef RD_SECTORS
%define RD_SECTORS 1383
%endif
%define BZ_SETUP_SECTORS 32
%define BZ_KERNEL_SECTORS (BZ_SECTORS - BZ_SETUP_SECTORS)

BITS 16
ORG 0x1000

; ---- fixed data addresses ------------------------------------------
%define E820_COUNT  0x04F0
%define RAM_TOTAL   0x04F4
%define E820_BUF    0x0500
%define CPU_VENDOR  0x0700
%define CPU_FAMILY  0x0710
%define CPU_MODEL   0x0711
%define CPU_STEP    0x0712
%define CPU_FEAT_EDX 0x0714
%define CPU_FEAT_ECX 0x0718
%define VGA_POS     0x0740
%define IDENT_BUF   0x6500
%define ATAPI_BUF   0x6600
%define PVD_BUF     0x6800
%define ROOT_BUF    0x7000
%define RX_RING     0x6000
%define TX_RING     0x6200
%define RX_BUFS     0x30000
%define TX_BUF      0x40000

; ---- Linux boot constants (same as bootload.c) ----------------------
%define BP_BASE     0x90000
%define BP_CMDLINE  0x9E000
%define INITRD_ADDR 0x2000000

stage2_start:
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    mov word [VGA_POS], 0

    mov si, msg_s2
    call bios_puts

    ; ---- CPU driver (real mode: CPUID works here too) --------------
    call cpu_detect
    ; ---- RAM driver: BIOS e820 map ---------------------------------
    call ram_detect
    ; ---- A20 --------------------------------------------------------
    call a20_enable
    mov si, msg_a20
    call bios_puts

    ; ---- switch to 32-bit protected mode ----------------------------
    cli
    lgdt [gdtr]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp 0x08:pm_start

; ============================ real mode =============================

; DS:SI = NUL-terminated string, BIOS teletype.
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

; Print AX as 4 hex digits (BIOS).
bios_hex16:
    push ax
    push bx
    push cx
    mov cx, 4
.hexloop:
    rol ax, 4
    mov bx, ax
    and bx, 0x000F
    mov bl, [hexdigits + bx]
    mov ah, 0x0E
    mov bh, 0x00
    int 0x10
    loop .hexloop
    pop cx
    pop bx
    pop ax
    ret

; Print a 32-bit value in EAX as decimal (BIOS). Value < 1 GB here.
bios_dec32:
    push eax
    push ebx
    push ecx
    push edx
    xor ecx, ecx
    mov ebx, 10
.digitloop:
    xor edx, edx
    div ebx
    push edx
    inc ecx
    test eax, eax
    jnz .digitloop
.printloop:
    pop eax
    add al, '0'
    mov ah, 0x0E
    mov bx, 0x0007
    int 0x10
    loop .printloop
    pop edx
    pop ecx
    pop ebx
    pop eax
    ret

; ---- CPU: CPUID vendor / family / model / features -----------------
cpu_detect:
    ; Is CPUID even supported? Toggle the ID flag (bit 21) in EFLAGS.
    pushfd
    pop eax
    mov ecx, eax
    xor eax, 0x200000
    push eax
    popfd
    pushfd
    pop eax
    xor eax, ecx
    jz .no_cpuid
    ; Leaf 0: vendor string in EBX, EDX, ECX.
    xor eax, eax
    cpuid
    mov [CPU_VENDOR + 0], ebx
    mov [CPU_VENDOR + 4], edx
    mov [CPU_VENDOR + 8], ecx
    mov byte [CPU_VENDOR + 12], 0
    ; Leaf 1: family / model / stepping / features.
    mov eax, 1
    cpuid
    mov [CPU_FEAT_EDX], edx
    mov [CPU_FEAT_ECX], ecx
    ; family: bits 8-11, plus ext family 20-27 when base is 0xF.
    mov ebx, eax
    shr ebx, 8
    and ebx, 0x0F
    cmp ebx, 0x0F
    jne .fam_done
    mov ecx, eax
    shr ecx, 20
    and ecx, 0xFF
    add ebx, ecx
.fam_done:
    mov [CPU_FAMILY], bl
    ; model: bits 4-7, plus ext model 16-19 << 4 when family 6 or 15.
    mov ebx, eax
    shr ebx, 4
    and ebx, 0x0F
    cmp byte [CPU_FAMILY], 6
    je .model_ext
    cmp byte [CPU_FAMILY], 15
    jne .model_done
.model_ext:
    mov ecx, eax
    shr ecx, 16
    and ecx, 0x0F
    shl ecx, 4
    add ebx, ecx
.model_done:
    mov [CPU_MODEL], bl
    mov ebx, eax
    and ebx, 0x0F
    mov [CPU_STEP], bl
    ; Print it now (BIOS) — the protected-mode code prints it again
    ; to serial + VGA from the stored values.
    mov si, msg_cpu
    call bios_puts
    mov si, CPU_VENDOR
    call bios_puts
    mov si, msg_cpu_fam
    call bios_puts
    mov al, [CPU_FAMILY]
    xor ah, ah
    call bios_dec32
    mov si, msg_cpu_model
    call bios_puts
    mov al, [CPU_MODEL]
    xor ah, ah
    call bios_dec32
    mov si, msg_cpu_step
    call bios_puts
    mov al, [CPU_STEP]
    xor ah, ah
    call bios_dec32
    mov si, msg_crlf
    call bios_puts
    ret
.no_cpuid:
    mov si, msg_no_cpuid
    call bios_puts
    jmp halt16

; ---- RAM: BIOS e820 map --------------------------------------------
ram_detect:
    xor ebx, ebx
    mov di, E820_BUF
    mov word [E820_COUNT], 0
    mov dword [RAM_TOTAL], 0
    mov dword [RAM_TOTAL + 4], 0
.loop:
    mov eax, 0xE820
    mov ecx, 24
    mov edx, 0x534D4150         ; 'SMAP'
    int 0x15
    jc .done                    ; CF set: done or error
    cmp eax, 0x534D4150
    jne .done
    cmp dword [di + 16], 1      ; type 1 = usable RAM
    jne .next
    mov eax, [di + 8]           ; length low
    mov edx, [di + 12]          ; length high
    add [RAM_TOTAL], eax
    adc [RAM_TOTAL + 4], edx
.next:
    inc word [E820_COUNT]
    add di, 24
    cmp word [E820_COUNT], 12
    jae .done
    test ebx, ebx               ; EBX == 0: last entry
    jnz .loop
.done:
    cmp word [E820_COUNT], 0
    je .fail
    mov si, msg_ram
    call bios_puts
    ; RAM total is in bytes; print MB (total >> 20).
    mov eax, [RAM_TOTAL]
    mov edx, [RAM_TOTAL + 4]
    shrd eax, edx, 20
    shr edx, 20
    call bios_dec32
    mov si, msg_ram_mb
    call bios_puts
    mov ax, [E820_COUNT]
    call bios_dec32
    mov si, msg_ram_entries
    call bios_puts
    ret
.fail:
    mov si, msg_no_e820
    call bios_puts
    jmp halt16

; ---- A20 ------------------------------------------------------------
a20_enable:
    mov ax, 0x2401              ; BIOS: enable A20
    int 0x15
    call a20_test
    test al, al
    jnz .ok
    in al, 0x92                 ; fast A20 via port 0x92
    or al, 0x02
    and al, 0xFE
    out 0x92, al
    call a20_test
    test al, al
    jnz .ok
    mov si, msg_no_a20
    call bios_puts
    jmp halt16
.ok:
    ret

; AL = 1 if A20 is on, 0 if off. Writes a test pattern at 0x7E00
; and checks whether it aliases at 0x107E00 (1 MB up).
a20_test:
    push ebx
    push ecx
    mov ecx, [0x7E00]           ; save original
    mov dword [0x7E00], 0x12345678
    mov ebx, 0x107E00           ; 32-bit address in a register: NASM
    mov dword [ebx], 0x87654321 ; must emit the 0x67 prefix (a bare
                                ; [0x107E00] is truncated to 16 bits
                                ; in real mode — the nasm warning)
    mov ebx, [0x7E00]
    cmp ebx, 0x12345678
    sete al
    mov [0x7E00], ecx           ; restore
    pop ecx
    pop ebx
    ret

halt16:
    cli
    hlt
    jmp halt16

msg_s2:         db "Stage 2: MxnOS drivers + Linux loader", 13, 10, 0
msg_cpu:        db "CPU: ", 0
msg_cpu_fam:    db " family ", 0
msg_cpu_model:  db " model ", 0
msg_cpu_step:   db " stepping ", 0
msg_crlf:       db 13, 10, 0
msg_no_cpuid:   db "BOOT FAIL: CPUID not supported", 13, 10, 0
msg_ram:        db "RAM: ", 0
msg_ram_mb:     db " MB usable (", 0
msg_ram_entries: db " e820 entries)", 13, 10, 0
msg_no_e820:    db "BOOT FAIL: no e820 memory map", 13, 10, 0
msg_a20:        db "A20 enabled.", 13, 10, 0
msg_no_a20:     db "BOOT FAIL: cannot enable A20", 13, 10, 0
hexdigits:      db "0123456789ABCDEF"

; Flat GDT for the protected-mode switch (code 0x08, data 0x10).
gdt:
    dq 0x0000000000000000
    dq 0x00CF9A000000FFFF
    dq 0x00CF92000000FFFF
gdtr:
    dw 23
    dd gdt

; ======================= 32-bit protected mode ======================
BITS 32

pm_start:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x8000
    cld
    call serial_init
    mov esi, msg_pm
    call puts_both
    call print_cpu_pm
    call print_ram_pm
    call ata_identify            ; storage: find + name the hard disk
    call atapi_probe             ; storage: CD-ROM + ISO9660 self-test
    call pci_scan                ; network: find the NIC on the PCI bus
    call nic_init                ; network: init + link + ARP test
    call linux_load              ; storage: bzImage + initramfs from disk
    call linux_boot              ; validate, boot_params, jump — no return
    ; linux_boot never returns; if it did, halt loudly.
    mov esi, msg_jump_returned
    call puts_both
    jmp halt32

halt32:
    cli
    hlt
    jmp halt32

; ---- serial (COM1 0x3F8, 115200 8N1) + VGA text output --------------
serial_init:
    xor al, al
    mov dx, 0x3F9
    out dx, al                  ; IER = 0
    mov dx, 0x3FB
    mov al, 0x80                ; DLAB
    out dx, al
    mov dx, 0x3F8
    mov al, 0x01                ; divisor 1 = 115200
    out dx, al
    mov dx, 0x3F9
    xor al, al
    out dx, al
    mov dx, 0x3FB
    mov al, 0x03                ; 8N1
    out dx, al
    mov dx, 0x3FA
    mov al, 0xC7                ; FIFO on, 14-byte threshold
    out dx, al
    mov dx, 0x3F9
    xor al, al
    out dx, al
    ret

; AL = char -> serial.
serial_putc:
    push eax
    push edx
    mov dx, 0x3FD
.wait:
    in al, dx
    test al, 0x20               ; THR empty?
    jz .wait
    pop edx
    pop eax
    mov dx, 0x3F8
    out dx, al
    ret

; AL = char -> VGA text at cursor (attr 0x07), handles \n and \r.
vga_putc:
    push eax
    push ebx
    push ecx
    push edx
    cmp al, 13
    je .cr
    cmp al, 10
    je .lf
    movzx ebx, word [VGA_POS]
    mov edx, 0xB8000
    mov [edx + ebx], al
    mov byte [edx + ebx + 1], 0x07
    add ebx, 2
    mov [VGA_POS], bx
    cmp ebx, 80 * 25 * 2
    jb .done
    call vga_scroll
    jmp .done
.cr:
    movzx ebx, word [VGA_POS]
    mov eax, ebx
    xor edx, edx
    mov ecx, 160
    div ecx
    imul eax, eax, 160
    mov [VGA_POS], ax
    jmp .done
.lf:
    movzx ebx, word [VGA_POS]
    add ebx, 160
    mov [VGA_POS], bx
    cmp ebx, 80 * 25 * 2
    jb .done
    call vga_scroll
.done:
    pop edx
    pop ecx
    pop ebx
    pop eax
    ret

vga_scroll:
    push eax
    push ecx
    push esi
    push edi
    mov esi, 0xB8000 + 160
    mov edi, 0xB8000
    mov ecx, 80 * 24 * 2 / 4
    rep movsd
    mov edi, 0xB8000 + 80 * 24 * 2
    mov eax, 0x07200720
    mov ecx, 80 * 2 / 4
    rep stosd
    mov word [VGA_POS], 80 * 24 * 2
    pop edi
    pop esi
    pop ecx
    pop eax
    ret

; ESI = NUL string -> serial only.
serial_puts:
    push eax
    push esi
.loop:
    lodsb
    or al, al
    jz .done
    call serial_putc
    jmp .loop
.done:
    pop esi
    pop eax
    ret

; ESI = NUL string -> VGA only.
vga_puts:
    push eax
    push esi
.loop:
    lodsb
    or al, al
    jz .done
    call vga_putc
    jmp .loop
.done:
    pop esi
    pop eax
    ret

; ESI = NUL string -> serial AND VGA.
puts_both:
    push eax
    push esi
.loop:
    lodsb
    or al, al
    jz .done
    call serial_putc
    call vga_putc
    jmp .loop
.done:
    pop esi
    pop eax
    ret

; EAX = u32 -> 8 hex digits, serial + VGA.
; The value lives in EBX, not EAX: `mov al, bl` (the output char)
; clobbers AL, which is EAX's low byte — keeping the value in EAX
; let the ASCII codes leak into it and corrupt the last digits
; (0x12345678 printed as "12345673"). Top nibble first.
print_hex32:
    push eax
    push ebx
    push ecx
    push edx
    mov ebx, eax
    mov ecx, 8
.loop:
    mov edx, ebx
    shr edx, 28
    and edx, 0x0F
    mov dl, [hexdigits32 + edx]
    mov al, dl
    call serial_putc
    call vga_putc
    shl ebx, 4
    loop .loop
    pop edx
    pop ecx
    pop ebx
    pop eax
    ret

; EAX = u32 -> decimal, serial + VGA.
print_dec32:
    push eax
    push ebx
    push ecx
    push edx
    xor ecx, ecx
    mov ebx, 10
.digitloop:
    xor edx, edx
    div ebx
    push edx
    inc ecx
    test eax, eax
    jnz .digitloop
.printloop:
    pop eax
    add al, '0'
    call serial_putc
    call vga_putc
    loop .printloop
    pop edx
    pop ecx
    pop ebx
    pop eax
    ret

; ---- driver self-test: CPU + RAM summary (protected mode) ----------
print_cpu_pm:
    mov esi, msg_cpu2
    call puts_both
    mov esi, CPU_VENDOR
    call puts_both
    mov esi, msg_cpu_fam2
    call puts_both
    movzx eax, byte [CPU_FAMILY]
    call print_dec32
    mov esi, msg_cpu_model2
    call puts_both
    movzx eax, byte [CPU_MODEL]
    call print_dec32
    mov esi, msg_cpu_step2
    call puts_both
    movzx eax, byte [CPU_STEP]
    call print_dec32
    mov esi, msg_crlf2
    call puts_both
    ; Feature flags (EDX): FPU TSC MSR APIC MMX SSE SSE2; (ECX): SSE3.
    mov esi, msg_cpu_feat
    call puts_both
    mov eax, [CPU_FEAT_EDX]
    test eax, 0x00000001
    jz .no_fpu
    mov esi, feat_fpu
    call puts_both
.no_fpu:
    test eax, 0x00000010
    jz .no_tsc
    mov esi, feat_tsc
    call puts_both
.no_tsc:
    test eax, 0x00000020
    jz .no_msr
    mov esi, feat_msr
    call puts_both
.no_msr:
    test eax, 0x00000200
    jz .no_apic
    mov esi, feat_apic
    call puts_both
.no_apic:
    test eax, 0x00800000
    jz .no_mmx
    mov esi, feat_mmx
    call puts_both
.no_mmx:
    test eax, 0x02000000
    jz .no_sse
    mov esi, feat_sse
    call puts_both
.no_sse:
    test eax, 0x04000000
    jz .no_sse2
    mov esi, feat_sse2
    call puts_both
.no_sse2:
    mov eax, [CPU_FEAT_ECX]
    test eax, 0x00000001
    jz .no_sse3
    mov esi, feat_sse3
    call puts_both
.no_sse3:
    mov esi, msg_crlf2
    call puts_both
    ret

print_ram_pm:
    mov esi, msg_ram2
    call puts_both
    mov eax, [RAM_TOTAL]
    mov edx, [RAM_TOTAL + 4]
    shrd eax, edx, 20
    shr edx, 20
    call print_dec32
    mov esi, msg_ram_mb2
    call puts_both
    movzx eax, word [E820_COUNT]
    call print_dec32
    mov esi, msg_ram_entries2
    call puts_both
    ret

; ==================== storage driver: ATA PIO =======================
; Primary master, ports 0x1F0-0x1F7. LBA28, PIO, no DMA, no IRQs.

; Wait until BSY (bit 7) clears. Returns AL = last status.
; ZF = 1 on timeout (about 1M polls), ZF = 0 when ready.
ata_wait_bsy:
    push ecx
    push edx
    mov ecx, 1000000
    mov dx, 0x1F7
.loop:
    in al, dx
    test al, 0x80
    jz .ready
    loop .loop
    ; Timed out: ZF = 1 (loop ended with ECX == 0).
    xor eax, eax                ; ZF = 1
    jmp .done
.ready:
    test al, al                 ; ZF = 0 (status != 0 here in practice)
    cmp al, 0xFF
    je .floating                ; 0xFF = floating bus, no device
    or ecx, 1                   ; ZF = 0
    jmp .done
.floating:
    xor ecx, ecx                ; ZF = 1
.done:
    pop edx
    pop ecx
    ret

; Wait until DRQ (bit 3) sets or ERR (bit 0) sets. ZF = 1 on error/timeout.
ata_wait_drq:
    push ecx
    push edx
    mov ecx, 1000000
    mov dx, 0x1F7
.loop:
    in al, dx
    test al, 0x01               ; ERR?
    jnz .err
    test al, 0x08               ; DRQ?
    jnz .ready
    loop .loop
    xor ecx, ecx                ; timeout: ZF = 1
    jmp .done
.err:
    xor ecx, ecx                ; ZF = 1
    jmp .done
.ready:
    or ecx, 1                   ; ZF = 0
.done:
    pop edx
    pop ecx
    ret

; ATA IDENTIFY (0xEC) on the primary master. Fills IDENT_BUF.
; Prints "ATA: <model> (<N> sectors)". Halts on failure.
ata_identify:
    call ata_wait_bsy
    jz .fail
    mov dx, 0x1F6
    mov al, 0xE0                ; LBA mode, master
    out dx, al
    xor al, al
    mov dx, 0x1F2
    out dx, al
    mov dx, 0x1F3
    out dx, al
    mov dx, 0x1F4
    out dx, al
    mov dx, 0x1F5
    out dx, al
    mov dx, 0x1F7
    mov al, 0xEC                ; IDENTIFY
    out dx, al
    call ata_wait_drq
    jz .fail
    ; 256 words into IDENT_BUF.
    mov edi, IDENT_BUF
    mov ecx, 256
    mov dx, 0x1F0
    rep insw
    mov esi, msg_ata
    call puts_both
    ; Model string: words 27-46, byte-swapped pairs, trim trailing spaces.
    mov ecx, 20                   ; 40 bytes = 20 byte-swapped pairs
    mov esi, IDENT_BUF + 54
.print_model:
    mov al, [esi + 1]
    call serial_putc
    call vga_putc
    mov al, [esi]
    call serial_putc
    call vga_putc
    add esi, 2
    loop .print_model
    mov esi, msg_ata_sectors
    call puts_both
    mov eax, [IDENT_BUF + 120]  ; LBA28 total sectors (words 60-61)
    call print_dec32
    mov esi, msg_ata_sectors2
    call puts_both
    mov esi, msg_crlf2
    call puts_both
    ret
.fail:
    mov esi, msg_ata_fail
    call puts_both
    jmp halt32

; ATA read: EAX = LBA, ECX = sector count, EDI = destination.
; Reads in chunks of 64 sectors. Halts with a message on error.
ata_read:
    push eax
    push ebx
    push ecx
    push edx
    push esi
    push edi
    push ebp
    mov ebp, edi                ; dest
    mov esi, eax                ; LBA
    mov ebx, ecx                ; remaining
.chunk:
    test ebx, ebx
    jz .done
    mov ecx, ebx
    cmp ecx, 64
    jbe .have_chunk
    mov ecx, 64
.have_chunk:
    mov [ata_chunk], ecx        ; this chunk's size (for the advance)
    call ata_wait_bsy
    jz .read_fail
    ; Select drive + LBA high nibble.
    mov dx, 0x1F6
    mov eax, esi
    shr eax, 24
    and al, 0x0F
    or al, 0xE0
    out dx, al
    ; Sector count.
    mov dx, 0x1F2
    mov eax, [ata_chunk]
    out dx, al
    ; LBA low / mid / high.
    mov dx, 0x1F3
    mov eax, esi
    out dx, al
    mov dx, 0x1F4
    mov eax, esi
    shr eax, 8
    out dx, al
    mov dx, 0x1F5
    mov eax, esi
    shr eax, 16
    out dx, al
    ; READ SECTORS.
    mov dx, 0x1F7
    mov al, 0x20
    out dx, al
    mov ecx, [ata_chunk]
    ; Read the chunk, one sector at a time.
.sector_loop:
    test ecx, ecx
    jz .chunk_done
    push ecx
    call ata_wait_drq
    jz .read_fail
    mov ecx, 256
    mov dx, 0x1F0
    mov edi, ebp
    rep insw
    add ebp, 512
    pop ecx
    dec ecx
    jmp .sector_loop
.chunk_done:
    mov ecx, [ata_chunk]
    add esi, ecx
    sub ebx, ecx
    jmp .chunk
.read_fail:
    mov esi, msg_ata_read_fail
    call puts_both
    jmp halt32
.done:
    pop ebp
    pop edi
    pop esi
    pop edx
    pop ecx
    pop ebx
    pop eax
    ret

; ================= storage driver: ATAPI + ISO9660 ==================
; Secondary master, ports 0x170-0x177. The CD-ROM is probed only
; when present; if there is no CD the self-test says so and the
; boot continues — the hard disk is what Linux boots from.

; Send a 12-byte packet (ESI = packet, 12 bytes) to the secondary
; master and read ECX sectors of 2048 bytes into EDI.
; Returns ZF = 0 on success, ZF = 1 on failure.
atapi_packet_read:
    push eax
    push ebx
    push ecx
    push edx
    push esi
    push edi
    push ebp
    mov ebp, edi                ; dest
    mov ebx, ecx                ; sectors left
    ; Select drive, wait ready.
    mov dx, 0x176
    mov al, 0xA0
    out dx, al
    call atapi_wait_bsy
    jz .fail
    ; Features 0, count 0, LBA 0, byte-count limit 2048.
    mov dx, 0x171
    xor al, al
    out dx, al
    mov dx, 0x172
    out dx, al
    mov dx, 0x173
    out dx, al
    mov dx, 0x174
    mov al, 0x00
    out dx, al
    mov dx, 0x175
    mov al, 0x08
    out dx, al
    ; PACKET command.
    mov dx, 0x177
    mov al, 0xA0
    out dx, al
    call atapi_wait_drq
    jz .fail
    ; Send the 12-byte packet, 6 words.
    mov ecx, 6
    mov dx, 0x170
.send_pkt:
    lodsw
    out dx, ax
    loop .send_pkt
    ; Read the data, one 2048-byte sector at a time.
.sector_loop:
    test ebx, ebx
    jz .ok
    call atapi_wait_drq
    jz .fail
    mov ecx, 1024
    mov dx, 0x170
    mov edi, ebp
    rep insw
    add ebp, 2048
    dec ebx
    jmp .sector_loop
.ok:
    or ebx, 1                   ; ZF = 0
    jmp .done
.fail:
    xor ebx, ebx                ; ZF = 1
.done:
    pop ebp
    pop edi
    pop esi
    pop edx
    pop ecx
    pop ebx
    pop eax
    ret

; ATAPI status ports are 0x177; BSY/DRQ bits match ATA.
atapi_wait_bsy:
    push ecx
    push edx
    mov ecx, 1000000
    mov dx, 0x177
.loop:
    in al, dx
    test al, 0x80
    jz .ready
    loop .loop
    xor ecx, ecx
    jmp .done
.ready:
    cmp al, 0xFF
    je .floating
    or ecx, 1
    jmp .done
.floating:
    xor ecx, ecx
.done:
    pop edx
    pop ecx
    ret

atapi_wait_drq:
    push ecx
    push edx
    mov ecx, 1000000
    mov dx, 0x177
.loop:
    in al, dx
    test al, 0x01
    jnz .err
    test al, 0x08
    jnz .ready
    loop .loop
    xor ecx, ecx
    jmp .done
.err:
    xor ecx, ecx
    jmp .done
.ready:
    or ecx, 1
.done:
    pop edx
    pop ecx
    ret

; Probe the secondary master for a CD-ROM: IDENTIFY PACKET, then
; read the ISO9660 primary volume descriptor (LBA 16) and list
; the root directory. Prints what it finds; "CD-ROM: none" when
; nothing answers.
atapi_probe:
    ; Select secondary master and ask for IDENTIFY PACKET.
    mov dx, 0x176
    mov al, 0xA0
    out dx, al
    call atapi_wait_bsy
    jz .none
    mov dx, 0x171
    xor al, al
    out dx, al
    mov dx, 0x172
    out dx, al
    mov dx, 0x173
    out dx, al
    mov dx, 0x174
    out dx, al
    mov dx, 0x175
    mov al, 0x02                ; byte-count limit 512 (one sector)
    out dx, al
    mov dx, 0x177
    mov al, 0xA1
    out dx, al                  ; IDENTIFY PACKET DEVICE (direct
                                ; command — NOT a PACKET; the old code
                                ; sent 0xA0 + a packet starting 0xA1,
                                ; which the drive rejects as an
                                ; invalid opcode, so the probe failed)
    call atapi_wait_drq
    jz .none
    mov ecx, 256
    mov dx, 0x170
    mov edi, ATAPI_BUF
    rep insw
    ; Model string, words 27-46, byte-swapped pairs.
    mov esi, msg_cdrom
    call puts_both
    mov ecx, 20                   ; 40 bytes = 20 byte-swapped pairs
    mov esi, ATAPI_BUF + 54
.print_model:
    mov al, [esi + 1]
    call serial_putc
    call vga_putc
    mov al, [esi]
    call serial_putc
    call vga_putc
    add esi, 2
    loop .print_model
    mov esi, msg_crlf2
    call puts_both
    ; Read the ISO9660 PVD (LBA 16, 1 sector of 2048 bytes).
    mov esi, atapi_read12_pvd
    mov edi, PVD_BUF
    mov ecx, 1
    call atapi_packet_read
    jz .no_iso
    ; Check "CD001" at offset 1 and type 1 at offset 0.
    cmp byte [PVD_BUF + 0], 1
    jne .no_iso
    cmp dword [PVD_BUF + 1], 0x30304443   ; "CD00"
    jne .no_iso
    cmp byte [PVD_BUF + 5], 0x31          ; "1"
    jne .no_iso
    mov esi, msg_iso
    call puts_both
    ; Volume label: 32 bytes at offset 40.
    mov ecx, 32
    mov esi, PVD_BUF + 40
.print_label:
    lodsb
    call serial_putc
    call vga_putc
    loop .print_label
    mov esi, msg_iso_root
    call puts_both
    ; Root directory record at offset 156: extent LE at +2,
    ; size LE at +10. Read the extent into ROOT_BUF.
    mov eax, [PVD_BUF + 156 + 2]
    mov [iso_root_lba], eax
    mov eax, [PVD_BUF + 156 + 10]
    mov [iso_root_size], eax
    ; Patch the root LBA into the READ(12) packet, big-endian
    ; (packet bytes 2-5 are the LBA, most significant first).
    mov eax, [iso_root_lba]
    mov ebx, eax
    shr ebx, 24
    mov [atapi_read12_root + 2], bl
    mov ebx, eax
    shr ebx, 16
    mov [atapi_read12_root + 3], bl
    mov ebx, eax
    shr ebx, 8
    mov [atapi_read12_root + 4], bl
    mov [atapi_read12_root + 5], al
    mov esi, atapi_read12_root
    mov edi, ROOT_BUF
    mov ecx, 1
    call atapi_packet_read
    jz .no_iso
    ; Walk the directory records, print names.
    mov esi, ROOT_BUF
    xor ebx, ebx                  ; entry count
.walk:
    cmp esi, ROOT_BUF + 2048
    jae .walk_done
    movzx ecx, byte [esi]         ; record length
    test ecx, ecx
    jz .walk_done
    movzx eax, byte [esi + 32]    ; name length
    cmp eax, 1
    jne .print_name
    cmp byte [esi + 33], 0        ; "." — skip
    je .skip_entry
    cmp byte [esi + 33], 1        ; ".." — skip
    je .skip_entry
.print_name:
    inc ebx
    push esi
    push ecx
    mov esi, msg_iso_entry
    call puts_both
    pop ecx
    pop esi
    push esi
    push ecx
    mov ecx, eax
    lea esi, [esi + 33]
.print_name_chars:
    lodsb
    call serial_putc
    call vga_putc
    loop .print_name_chars
    mov esi, msg_crlf2
    call puts_both
    pop ecx
    pop esi
.skip_entry:
    add esi, ecx
    cmp ebx, 16
    jb .walk
.walk_done:
    mov esi, msg_iso_entries
    call puts_both
    mov eax, ebx
    call print_dec32
    mov esi, msg_crlf2
    call puts_both
    ret
.no_iso:
    mov esi, msg_no_iso
    call puts_both
    ret
.none:
    mov esi, msg_cd_none
    call puts_both
    ret

atapi_read12_pvd:
    db 0xA8, 0, 0, 0, 0, 0x10, 0, 0, 0, 1, 0, 0
atapi_read12_root:
    db 0xA8, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0
iso_root_lba:   dd 0
iso_root_size:  dd 0

; ==================== network driver: PCI + e1000 ===================
; PCI config space via ports 0xCF8/0xCFC. The scan finds the first
; network-class device; the e1000 driver below is written for the
; QEMU default NIC (Intel 82540EM, 8086:100E). If the scan finds a
; different NIC, nic_init says so plainly instead of driving it.

; EAX = bus, EBX = device, ECX = function, EDX = offset.
; Returns EAX = config dword.
pci_read:
    push ebx
    push ecx
    push edx
    shl eax, 16
    shl ebx, 11
    or eax, ebx
    shl ecx, 8
    or eax, ecx
    and edx, 0xFC
    or eax, edx
    or eax, 0x80000000
    mov dx, 0xCF8
    out dx, eax
    mov dx, 0xCFC
    in eax, dx
    pop edx
    pop ecx
    pop ebx
    ret

; EAX = bus, EBX = device, ECX = function, EDX = offset, ESI = value.
pci_write:
    push eax
    push ebx
    push ecx
    push edx
    shl eax, 16
    shl ebx, 11
    or eax, ebx
    shl ecx, 8
    or eax, ecx
    and edx, 0xFC
    or eax, edx
    or eax, 0x80000000
    mov dx, 0xCF8
    out dx, eax
    mov dx, 0xCFC
    mov eax, esi
    out dx, eax
    pop edx
    pop ecx
    pop ebx
    pop eax
    ret

; Scan bus 0 for a network-class device (class 0x02). Stores
; bus/device/function, vendor:device and BAR0. Prints what it finds.
pci_scan:
    mov dword [nic_bus], 0xFFFFFFFF
    xor ebx, ebx                  ; device 0..31
.dev_loop:
    cmp ebx, 32
    jae .done
    xor eax, eax                  ; bus 0
    xor ecx, ecx                  ; function 0
    xor edx, edx                  ; offset 0: vendor:device
    call pci_read
    cmp ax, 0xFFFF
    je .next_dev
    mov [pci_vendor], ax
    shr eax, 16
    mov [pci_device], ax
    mov eax, 0
    mov ecx, 0
    mov edx, 8                    ; offset 8: class/subclass
    call pci_read
    shr eax, 24
    cmp al, 0x02                  ; network class?
    jne .next_dev
    ; Found it. Save bus/device/function + BAR0.
    mov [nic_bus], ebx            ; bus 0, device in EBX
    mov eax, 0
    mov ecx, 0
    mov edx, 0x10                 ; BAR0
    call pci_read
    mov [nic_bar0], eax
    mov esi, msg_pci_net
    call puts_both
    mov eax, [pci_vendor]
    call print_hex16
    mov esi, msg_colon
    call puts_both
    mov eax, [pci_device]
    call print_hex16
    mov esi, msg_pci_at
    call puts_both
    mov eax, ebx
    call print_dec32
    mov esi, msg_pci_bar0
    call puts_both
    mov eax, [nic_bar0]
    call print_hex32
    mov esi, msg_crlf2
    call puts_both
    ret
.next_dev:
    inc ebx
    jmp .dev_loop
.done:
    mov esi, msg_pci_none
    call puts_both
    ret

; EAX = u16 -> 4 hex digits, serial + VGA.
; Value in EBX (same `mov al, bl` clobber as print_hex32).
print_hex16:
    push eax
    push ebx
    push ecx
    push edx
    mov ebx, eax
    and ebx, 0xFFFF
    mov ecx, 4
.loop:
    mov edx, ebx
    shr edx, 12
    and edx, 0x0F
    mov dl, [hexdigits32 + edx]
    mov al, dl
    call serial_putc
    call vga_putc
    shl bx, 4
    loop .loop
    pop edx
    pop ecx
    pop ebx
    pop eax
    ret

; ---- e1000 (Intel 82540EM) ------------------------------------------
; MMIO base from BAR0. Frame-level only: one TX ring (8 descs),
; one RX ring (32 descs), ARP request to the QEMU gateway
; (10.0.2.2) as the live test. No TCP/IP.

%define E1000_CTRL    0x0000
%define E1000_STATUS  0x0008
%define E1000_RCTL    0x0100
%define E1000_TCTL    0x0400
%define E1000_TIPG    0x0410
%define E1000_RAL     0x5400
%define E1000_RAH     0x5404
%define E1000_MTA     0x5200
%define E1000_RDBAL   0x2800
%define E1000_RDBAH   0x2804
%define E1000_RDLEN   0x2808
%define E1000_RDH     0x2810
%define E1000_RDT     0x2818
%define E1000_TDBAL   0x3800
%define E1000_TDBAH   0x3804
%define E1000_TDLEN   0x3808
%define E1000_TDH     0x3810
%define E1000_TDT     0x3818

nic_init:
    cmp dword [nic_bus], 0xFFFFFFFF
    je .no_nic
    cmp word [pci_vendor], 0x8086
    jne .wrong_nic
    cmp word [pci_device], 0x100E
    je .e1000
    cmp word [pci_device], 0x100F
    je .e1000
    jmp .wrong_nic
.e1000:
    ; Enable bus mastering + MMIO in the PCI command register.
    mov eax, 0
    mov ebx, [nic_bus]
    mov ecx, 0
    mov edx, 4
    call pci_read
    or eax, 0x07
    mov esi, eax
    mov eax, 0
    mov ebx, [nic_bus]
    mov ecx, 0
    mov edx, 4
    call pci_write
    mov ebx, [nic_bar0]
    and ebx, 0xFFFFFFF0
    mov [e1000_base], ebx
    ; Read the MAC QEMU assigned (RAL/RAH are preloaded).
    mov eax, [ebx + E1000_RAL]
    mov [nic_mac], eax
    mov eax, [ebx + E1000_RAH]
    mov [nic_mac + 4], eax
    ; Reset.
    mov dword [ebx + E1000_CTRL], 0x04000000
    mov ecx, 100000
.delay1:
    loop .delay1
    ; ASDE (auto speed detect) + SLU (set link up) so the link
    ; comes up in QEMU without waiting on autonegotiation.
    mov dword [ebx + E1000_CTRL], 0x00000060
    ; Clear the multicast table (128 dwords).
    xor eax, eax
    mov ecx, 128
    mov edi, ebx
    add edi, E1000_MTA
.mta_loop:
    mov [edi], eax
    add edi, 4
    loop .mta_loop
    ; RX ring: 32 descriptors at RX_RING, buffers at RX_BUFS.
    mov ecx, 32
    mov edi, RX_RING
    mov eax, RX_BUFS
.rx_desc:
    mov [edi], eax                ; buffer address
    mov dword [edi + 4], 0
    mov word [edi + 8], 2048      ; length = buffer size (the
                                  ; hardware needs this to know how
                                  ; much it may write; 0 = no RX)
    mov word [edi + 10], 0        ; checksum
    mov byte [edi + 12], 0        ; status
    mov byte [edi + 13], 0        ; errors
    mov word [edi + 14], 0
    add eax, 2048
    add edi, 16
    loop .rx_desc
    mov dword [ebx + E1000_RDBAL], RX_RING
    mov dword [ebx + E1000_RDBAH], 0
    mov dword [ebx + E1000_RDLEN], 32 * 16
    mov dword [ebx + E1000_RDH], 0
    mov dword [ebx + E1000_RDT], 31
    mov dword [ebx + E1000_RCTL], 0x04008002  ; BAM | EN | SECRC
    ; TX ring: 8 descriptors at TX_RING.
    mov ecx, 8
    mov edi, TX_RING
    xor eax, eax
.tx_desc:
    mov [edi], eax
    mov dword [edi + 4], 0
    mov word [edi + 8], 0
    mov byte [edi + 10], 0
    mov byte [edi + 11], 0
    mov word [edi + 12], 0
    mov word [edi + 14], 0
    add edi, 16
    loop .tx_desc
    mov dword [ebx + E1000_TDBAL], TX_RING
    mov dword [ebx + E1000_TDBAH], 0
    mov dword [ebx + E1000_TDLEN], 8 * 16
    mov dword [ebx + E1000_TDH], 0
    mov dword [ebx + E1000_TDT], 0
    mov dword [ebx + E1000_TCTL], 0x0000000A   ; EN | PSP
    mov dword [ebx + E1000_TIPG], 0x0060200A
    ; Link status.
    mov esi, msg_nic
    call puts_both
    mov eax, [ebx + E1000_STATUS]
    test eax, 0x02
    jz .link_down
    mov esi, msg_link_up
    call puts_both
    jmp .link_done
.link_down:
    mov esi, msg_link_down
    call puts_both
.link_done:
    ; MAC address.
    mov esi, msg_nic_mac
    call puts_both
    mov ecx, 6
    mov esi, nic_mac
.mac_loop:
    movzx eax, byte [esi]
    call print_hex8
    inc esi
    loop .mac_loop
    mov esi, msg_crlf2
    call puts_both
    call nic_arp_test
    ret
.no_nic:
    mov esi, msg_nic_none
    call puts_both
    ret
.wrong_nic:
    mov esi, msg_nic_wrong
    call puts_both
    mov eax, [pci_vendor]
    call print_hex16
    mov esi, msg_colon
    call puts_both
    mov eax, [pci_device]
    call print_hex16
    mov esi, msg_crlf2
    call puts_both
    ret

; EAX low byte -> 2 hex digits, serial + VGA.
print_hex8:
    push eax
    push ebx
    mov ebx, eax
    and ebx, 0xFF
    push ebx
    shr ebx, 4
    and ebx, 0x0F
    mov bl, [hexdigits32 + ebx]
    mov al, bl
    call serial_putc
    call vga_putc
    pop ebx
    and ebx, 0x0F
    mov bl, [hexdigits32 + ebx]
    mov al, bl
    call serial_putc
    call vga_putc
    pop ebx
    pop eax
    ret

; Send an ARP request ("who has 10.0.2.2?") and wait up to ~2 s
; for the reply. Prints the result either way — a timeout is a
; result, not a silent failure.
nic_arp_test:
    mov ebx, [e1000_base]
    ; Build the frame at TX_BUF (42 bytes).
    mov edi, TX_BUF
    mov eax, 0xFFFFFFFF
    mov [edi], eax                ; dst MAC FF:FF:FF:FF (part 1)
    mov word [edi + 4], 0xFFFF    ; dst MAC (part 2)
    mov eax, [nic_mac]
    mov [edi + 6], eax            ; src MAC (part 1)
    mov ax, [nic_mac + 4]
    mov [edi + 10], ax            ; src MAC (part 2)
    mov word [edi + 12], 0x0608   ; EtherType 0x0806 (LE bytes)
    mov word [edi + 14], 0x0100   ; hw type 1 (bytes 00 01)
    mov word [edi + 16], 0x0008   ; proto 0x0800 (LE bytes)
    mov byte [edi + 18], 6        ; hw addr len
    mov byte [edi + 19], 4        ; proto addr len
    mov word [edi + 20], 0x0100   ; opcode 1 = request (LE bytes)
    mov eax, [nic_mac]
    mov [edi + 22], eax           ; sender MAC
    mov ax, [nic_mac + 4]
    mov [edi + 26], ax
    mov dword [edi + 28], 0x0F02000A  ; sender IP 10.0.2.15 (LE)
    xor eax, eax
    mov [edi + 32], eax           ; target MAC 00:00:00:00
    mov word [edi + 36], 0
    mov dword [edi + 38], 0x0202000A  ; target IP 10.0.2.2 (LE)
    ; Pad to 60 bytes (64 on the wire with the FCS): a 42-byte ARP
    ; frame is a runt, and the virtual wire may drop it. Zero the
    ; 18 pad bytes after the ARP data.
    mov ecx, 18
    mov edi, TX_BUF + 42
    xor eax, eax
.pad:
    mov [edi], al
    inc edi
    loop .pad
    ; TX descriptor 0.
    mov edi, TX_RING
    mov dword [edi], TX_BUF
    mov dword [edi + 4], 0
    mov word [edi + 8], 60
    mov byte [edi + 10], 0
    mov byte [edi + 11], 0x0B     ; EOP | IFCS | RS
    mov word [edi + 12], 0
    mov word [edi + 14], 0
    mov dword [ebx + E1000_TDT], 1
    ; Wait for the descriptor-done bit.
    mov ecx, 1000000
.tx_wait:
    cmp byte [TX_RING + 12], 0
    jne .tx_done
    loop .tx_wait
    mov esi, msg_net_tx_timeout
    call puts_both
    ret
.tx_done:
    mov esi, msg_net_tx_ok
    call puts_both
    ; Poll RX for an ARP reply (op 2, EtherType 0x0806). The reply
    ; takes ~5-6 s to come back through slirp in this QEMU setup,
    ; so the poll is wall-clock bounded with the TSC (RDTSC):
    ; up to ~8 s (12e9 cycles at ~1.5 GHz). A fixed iteration
    ; count cannot do this — TCG speed varies, so 2e9 iterations
    ; took >40 s once and ~4 s another time.
    rdtsc
    mov [tsc_start_lo], eax
    mov [tsc_start_hi], edx
    mov dword [tsc_check], 0
.rx_poll:
    mov edi, RX_RING
    add edi, [nic_rx_head]
    cmp byte [edi + 12], 0
    jne .rx_got
    inc dword [tsc_check]
    cmp dword [tsc_check], 4096
    jb .rx_poll
    mov dword [tsc_check], 0
    rdtsc
    sub eax, [tsc_start_lo]
    sbb edx, [tsc_start_hi]
    ; EDX:EAX = elapsed cycles. Timeout at 12e9 (0x2:0xCB417800).
    cmp edx, 2
    ja .rx_timeout
    jb .rx_poll
    cmp eax, 0xCB417800
    jae .rx_timeout
    jmp .rx_poll
.rx_timeout:
    mov esi, msg_net_no_reply
    call puts_both
    ret
.rx_got:
    ; Length is in the descriptor; the frame is in the head buffer.
    ; Buffer index = ring byte offset / 16, times 2048 per buffer.
    movzx eax, word [edi + 8]
    mov [nic_rx_len], eax
    mov eax, [nic_rx_head]
    shr eax, 4
    shl eax, 11
    add eax, RX_BUFS
    mov esi, eax
    ; EtherType at offset 12 must be 0x0806, ARP op at 20-21 == 2.
    cmp word [esi + 12], 0x0608
    jne .rx_other
    cmp word [esi + 20], 0x0200
    jne .rx_other
    mov esi, msg_net_arp_reply
    call puts_both
    jmp .rx_free
.rx_other:
    mov esi, msg_net_rx_other
    call puts_both
    mov eax, [nic_rx_len]
    call print_dec32
    mov esi, msg_crlf2
    call puts_both
.rx_free:
    ; Free the descriptor: clear status, restore the buffer length
    ; (the hardware overwrote it with the received length), advance
    ; head, set RDT to the descriptor INDEX just processed.
    mov edi, RX_RING
    add edi, [nic_rx_head]
    mov byte [edi + 12], 0
    mov word [edi + 8], 2048       ; buffer size again for reuse
    mov eax, [nic_rx_head]
    shr eax, 4                    ; byte offset -> descriptor index
    mov ebx, [e1000_base]
    mov [ebx + E1000_RDT], eax
    mov eax, [nic_rx_head]
    add eax, 16
    cmp eax, 32 * 16
    jb .head_ok
    xor eax, eax
.head_ok:
    mov [nic_rx_head], eax
    ret

; ==================== Linux load (ATA PIO) ==========================
linux_load:
    mov esi, msg_linux_load
    call puts_both
    ; Setup: first 32 sectors of the bzImage -> 0x90000.
    mov eax, BZ_LBA
    mov ecx, BZ_SETUP_SECTORS
    mov edi, BP_BASE
    call ata_read
    mov esi, msg_linux_setup
    call puts_both
    ; Kernel: the rest -> 0x100000.
    mov eax, BZ_LBA + BZ_SETUP_SECTORS
    mov ecx, BZ_KERNEL_SECTORS
    mov edi, 0x100000
    call ata_read
    mov esi, msg_linux_kernel
    call puts_both
    ; Initramfs -> 0x2000000.
    mov eax, RD_LBA
    mov ecx, RD_SECTORS
    mov edi, INITRD_ADDR
    call ata_read
    mov esi, msg_linux_rd
    call puts_both
    ret

; ==================== Linux boot (M7b protocol) =====================
; Validates the header, builds boot_params + e820 + cmdline, loads
; the jump GDT and far-jumps to Linux. Never returns on success.
; On any failed check it prints the reason and halts — a bootloader
; must never jump to a kernel it has not verified (bootload.c).

linux_boot:
    ; Magic 0xAA55 at 0x1FE.
    cmp word [BP_BASE + 0x1FE], 0xAA55
    je .magic_ok
    mov esi, msg_fail_magic
    call puts_both
    jmp halt32
.magic_ok:
    ; "HdrS" at 0x202.
    cmp dword [BP_BASE + 0x202], 0x53726448
    je .sig_ok
    mov esi, msg_fail_sig
    call puts_both
    jmp halt32
.sig_ok:
    ; Protocol >= 2.02.
    cmp word [BP_BASE + 0x206], 0x0202
    jae .proto_ok
    mov esi, msg_fail_proto
    call puts_both
    jmp halt32
.proto_ok:
    ; LOAD_HIGH set.
    test byte [BP_BASE + 0x211], 0x01
    jnz .loadhigh_ok
    mov esi, msg_fail_loadhigh
    call puts_both
    jmp halt32
.loadhigh_ok:
    ; setup_sects -> setup must be 16,384 bytes.
    movzx eax, byte [BP_BASE + 0x1F1]
    inc eax
    shl eax, 9
    cmp eax, 16384
    je .setup_ok
    mov esi, msg_fail_setup
    call puts_both
    jmp halt32
.setup_ok:
    ; code32_start must be 0x100000.
    cmp dword [BP_BASE + 0x214], 0x100000
    je .code32_ok
    mov esi, msg_fail_code32
    call puts_both
    jmp halt32
.code32_ok:
    ; XZ magic in the first 512 bytes of the protected-mode image.
    mov esi, 0x100000
    mov ecx, 512
.scan_xz:
    cmp ecx, 6
    jb .no_xz
    cmp dword [esi], 0x587A37FD     ; FD 37 7A 58 as a little-endian dword
    jne .scan_next
    cmp word [esi + 4], 0x005A
    je .xz_ok
.scan_next:
    inc esi
    dec ecx
    jmp .scan_xz
.no_xz:
    mov esi, msg_fail_xz
    call puts_both
    jmp halt32
.xz_ok:
    ; e820 must cover the decompressed kernel [pref, pref+init_size)
    ; and the initramfs [0x2000000, +rd_size).
    ; e820_covers returns ZF = 1 when NOT covered, ZF = 0 when covered.
    mov eax, [BP_BASE + 0x258]      ; pref_address low
    mov edx, [BP_BASE + 0x25C]      ; pref_address high
    mov ebx, [BP_BASE + 0x260]      ; init_size
    call e820_covers
    jnz .range_ok
    mov esi, msg_fail_range
    call puts_both
    jmp halt32
.range_ok:
    mov eax, INITRD_ADDR
    xor edx, edx
    mov ebx, RD_SECTORS * 512
    call e820_covers
    jnz .rd_range_ok
    mov esi, msg_fail_range_rd
    call puts_both
    jmp halt32
.rd_range_ok:
    ; Build boot_params: zero everything except the setup header
    ; (0x1F1..0x26C), which the setup copy already put there.
    mov edi, BP_BASE
    xor eax, eax
    mov ecx, 0x1F1 / 4
    rep stosd
    mov byte [BP_BASE + 0x1F0], 0   ; the one byte rep stosd missed
    mov edi, BP_BASE + 0x1F1 + 0x7B
    mov ecx, (0x1000 - (0x1F1 + 0x7B)) / 4
    rep stosd
    mov byte [BP_BASE + 0x210], 0xFF        ; type_of_loader
    or byte [BP_BASE + 0x211], 0x80         ; CAN_USE_HEAP
    mov word [BP_BASE + 0x224], 0xDE00      ; heap_end_ptr
    mov dword [BP_BASE + 0x228], BP_CMDLINE ; cmd_line_ptr
    mov dword [BP_BASE + 0x218], INITRD_ADDR ; ramdisk_image
    mov dword [BP_BASE + 0x21C], RD_SECTORS * 512 ; ramdisk_size
    ; Command line.
    mov esi, cmdline_str
    mov edi, BP_CMDLINE
.cmd_copy:
    lodsb
    stosb
    or al, al
    jnz .cmd_copy
    ; e820: copy entries from the BIOS buffer into boot_params.
    xor ebx, ebx                  ; entry count
    mov esi, E820_BUF
    mov edi, BP_BASE + 0x2D0
    movzx ecx, word [E820_COUNT]
.e820_copy:
    test ecx, ecx
    jz .e820_done
    mov eax, [esi + 0]
    mov [edi + 0], eax
    mov eax, [esi + 4]
    mov [edi + 4], eax
    mov eax, [esi + 8]
    mov [edi + 8], eax
    mov eax, [esi + 12]
    mov [edi + 12], eax
    mov eax, [esi + 16]
    mov [edi + 16], eax
    add esi, 24
    add edi, 20
    inc ebx
    dec ecx
    jmp .e820_copy
.e820_done:
    mov [BP_BASE + 0x1E8], bl
    mov esi, msg_boot_params
    call puts_both
    mov eax, ebx
    call print_dec32
    mov esi, msg_crlf2
    call puts_both
    ; The jump. Same GDT shape as bootload.c: null, spare code
    ; 0x08, __BOOT_CS 0x10, __BOOT_DS 0x18, all 4 GB flat.
    mov esi, msg_jumping
    call puts_both
    cli
    lgdt [boot_gdtr]
    mov ax, 0x18
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esi, BP_BASE
    xor ebp, ebp
    xor edi, edi
    xor ebx, ebx
    push dword 0x10
    push dword 0x100000
    retf                        ; NASM parses bare `lret` as a label —
                                ; `retf` is the same far-return opcode

; EAX:EDX = base (low:high), EBX = length. ZF = 1 if some type-1
; e820 entry covers [base, base+length). Preserves EAX/EBX/EDX.
e820_covers:
    push eax
    push ebx
    push ecx
    push edx
    push esi
    push edi
    ; end = base + length (64-bit in EDI:ECX... use stack slots)
    mov ecx, eax                  ; base low
    add ecx, ebx                  ; end low
    adc edx, 0                    ; end high
    mov esi, E820_BUF
    movzx edi, word [E820_COUNT]
.check:
    test edi, edi
    jz .not_covered
    cmp dword [esi + 16], 1
    jne .next
    ; entry base <= base && entry end >= end ?
    ; 64-bit compare, high part first (the low parts alone lie
    ; when the high parts differ).
    mov eax, [esi + 4]            ; entry base high
    cmp eax, [esp + 8]            ; base high (saved EDX)
    ja .next
    jb .base_ok                   ; entry high < base high: inside
    mov eax, [esi + 0]            ; entry base low
    cmp eax, [esp + 20]           ; base low (saved EAX)
    ja .next
.base_ok:
    ; entry end = entry base + entry len
    mov eax, [esi + 0]
    add eax, [esi + 8]
    mov ebx, [esi + 4]
    adc ebx, [esi + 12]
    cmp ebx, edx                  ; end high
    jb .next
    ja .covered
    cmp eax, ecx                  ; end low
    jb .next
.covered:
    or edi, 1                     ; ZF = 0
    jmp .done
.next:
    add esi, 24
    dec edi
    jmp .check
.not_covered:
    xor edi, edi                  ; ZF = 1
.done:
    pop edi
    pop esi
    pop edx
    pop ecx
    pop ebx
    pop eax
    ret

; ---- strings ---------------------------------------------------------
msg_pm:         db "MxnOS bootloader stage 2 (protected mode)", 13, 10, 0
msg_jump_returned: db "BOOT FAIL: the jump returned", 13, 10, 0
msg_cpu2:       db "CPU: ", 0
msg_cpu_fam2:   db " family ", 0
msg_cpu_model2: db " model ", 0
msg_cpu_step2:  db " stepping ", 0
msg_crlf2:      db 13, 10, 0
msg_cpu_feat:   db "CPU features:", 0
feat_fpu:       db " FPU", 0
feat_tsc:       db " TSC", 0
feat_msr:       db " MSR", 0
feat_apic:      db " APIC", 0
feat_mmx:       db " MMX", 0
feat_sse:       db " SSE", 0
feat_sse2:      db " SSE2", 0
feat_sse3:      db " SSE3", 0
msg_ram2:       db "RAM: ", 0
msg_ram_mb2:    db " MB usable (", 0
msg_ram_entries2: db " e820 entries)", 13, 10, 0
msg_ata:        db "ATA: ", 0
msg_ata_sectors: db " - ", 0
msg_ata_sectors2: db " sectors", 0
msg_ata_fail:   db "BOOT FAIL: no ATA hard disk (IDENTIFY failed)", 13, 10, 0
msg_ata_read_fail: db "BOOT FAIL: ATA read error", 13, 10, 0
msg_cdrom:      db "CD-ROM: ", 0
msg_cd_none:    db "CD-ROM: none", 13, 10, 0
msg_no_iso:     db "ISO9660: not found on this disc", 13, 10, 0
msg_iso:        db "ISO9660: volume ", 0
msg_iso_root:   db 13, 10, 0
msg_iso_entry:  db "  - ", 0
msg_iso_entries: db "ISO9660 root entries: ", 0
msg_pci_net:    db "PCI: net ", 0
msg_colon:      db ":", 0
msg_pci_at:     db " at 00:", 0
msg_pci_bar0:   db " BAR0=0x", 0
msg_pci_none:   db "PCI: no network device found", 13, 10, 0
msg_nic:        db "NIC: e1000 ", 0
msg_link_up:    db "link up", 0
msg_link_down:  db "link down", 0
msg_nic_mac:    db " MAC ", 0
msg_nic_none:   db "NIC: none found", 13, 10, 0
msg_nic_wrong:  db "NIC: found a different NIC (no driver): ", 0
msg_net_tx_ok:  db "NET: ARP request sent (TX done)", 13, 10, 0
msg_net_tx_timeout: db "NET: TX timeout (descriptor never completed)", 13, 10, 0
msg_net_arp_reply: db "NET: ARP reply from 10.0.2.2 - gateway alive", 13, 10, 0
msg_net_rx_other: db "NET: received a non-ARP frame (", 0
msg_net_no_reply: db "NET: no ARP reply (TX ok, RX none)", 13, 10, 0
msg_linux_load: db "boot: loading Linux from disk (ATA PIO)...", 13, 10, 0
msg_linux_setup: db "boot: setup 16384 bytes -> 0x00090000", 13, 10, 0
msg_linux_kernel: db "boot: kernel 836096 bytes -> 0x00100000", 13, 10, 0
msg_linux_rd:   db "boot: initramfs 708096 bytes -> 0x02000000", 13, 10, 0
msg_fail_magic: db "BOOT FAIL: bad boot magic (expected 0xAA55)", 13, 10, 0
msg_fail_sig:   db "BOOT FAIL: bad HdrS signature", 13, 10, 0
msg_fail_proto: db "BOOT FAIL: protocol too old (need >= 2.02)", 13, 10, 0
msg_fail_loadhigh: db "BOOT FAIL: LOAD_HIGH not set (not a bzImage)", 13, 10, 0
msg_fail_setup: db "BOOT FAIL: setup is not 16384 bytes", 13, 10, 0
msg_fail_code32: db "BOOT FAIL: code32_start is not 0x100000", 13, 10, 0
msg_fail_xz:    db "BOOT FAIL: payload is not XZ", 13, 10, 0
msg_fail_range: db "BOOT FAIL: e820 does not cover the kernel range", 13, 10, 0
msg_fail_range_rd: db "BOOT FAIL: e820 does not cover the initramfs range", 13, 10, 0
msg_boot_params: db "boot: boot_params at 0x00090000, cmdline at 0x0009e000, e820: ", 0
msg_jumping:    db "boot: jumping to Linux at 0x00100000 - MxnOS is done, Linux owns the machine now", 13, 10, 0
cmdline_str:    db "console=ttyS0 init=/init", 0
hexdigits32:    db "0123456789ABCDEF"

; GDT for the Linux jump: null, spare code 0x08, __BOOT_CS 0x10,
; __BOOT_DS 0x18 — the same shape as bootload.c (4 entries, 32 bytes).
boot_gdt:
    dq 0x0000000000000000
    dq 0x00CF9A000000FFFF
    dq 0x00CF9A000000FFFF
    dq 0x00CF92000000FFFF
boot_gdtr:
    dw 31
    dd boot_gdt

; ---- NIC / PCI state --------------------------------------------------
nic_bus:        dd 0xFFFFFFFF
pci_vendor:     dw 0
pci_device:     dw 0
nic_bar0:       dd 0
e1000_base:     dd 0
nic_mac:        times 6 db 0
nic_rx_head:    dd 0
nic_rx_len:     dd 0
tsc_start_lo:   dd 0
tsc_start_hi:   dd 0
tsc_check:      dd 0
ata_chunk:      dd 0

; ---- end of stage 2 ---------------------------------------------------
; The build script checks this file stays within 16 KB (32 sectors).
stage2_end:
