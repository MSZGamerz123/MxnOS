# MxnOS — booting a Linux kernel: design

**Status: DESIGN ONLY — nothing here has been built or tested yet.**
**Date:** 2026-12-01. **Author:** Dash (for Manjot Singh, MSZGamerz123).

## 0. What "boot a Linux kernel" means here — read this first

There are two different things people mean by this, and they are
not the same job:

1. **Rewrite the Linux kernel in KIRO.** Millions of lines of C
   (drivers, filesystems, networking, memory management). Not
   possible — not in a day, not in a year, not by one person.
   **This design does NOT attempt that.**
2. **Build a bootloader stage in KIRO that loads a real Linux
   kernel (a bzImage file) and hands control to it** — the job
   GRUB does today. The Linux kernel stays exactly what it is
   (written in C, by the Linux project); MxnOS just becomes the
   program that starts it. **This is what this design is for.**

So the goal is: `MxnOS shell  →  boot linux  →  Linux kernel
starts and prints its own boot messages`. After the hand-off,
MxnOS is gone — Linux owns the machine. That is what a bootloader
does, and it is an honest, demonstrable milestone.

The Mint-based MxnOS v0.4 is a **separate track** with a stock
Linux 6.14 kernel. Nothing in this design touches it, and nobody
should claim its kernel was rewritten.

## 1. Where we are (M1–M3, all verified in QEMU)

| Milestone | What it is | Verified |
|---|---|---|
| M1 | Kernel boots in QEMU, prints `Hello, MxnOS` | 2026-11-28, `./build.sh` exit 0 |
| M2 | PS/2 keyboard input, `input()` reads real keys | 2026-11-28, `./test_m2.py` exit 0 |
| M3 | Shell: `help` / `about` / `clear` / `exit`, unknown-command handling | 2026-12-01, `./build.sh` + `./test_m3.py` exit 0 |

M3 is the last step before bootloader work starts. The next
milestones are M4 (below) and then the boot stage.

## 2. Gap analysis — what KIRO cannot do yet

Read from `compiler.py` (771 lines), `lexer.py` / `parser.py`
(KIRO v0.3: `let`, `print`, `if`/`else`, `while`, `func`,
`return`, lists, `input`, `len`), `boot.s`, `krt.c` / `krt.h`
and `linker.ld`. Everything in this section was checked against
that code, not guessed.

### 2.1 The KIRO language

- **No pointers, no raw memory access.** There is no way in KIRO
  to say "read the byte at address 0x100000" or "write this byte
  there". A bootloader's whole job is moving bytes to exact
  addresses — KIRO cannot express that today.
- **No integer types. Every number is a double.** The compiler
  stores every KIRO number as a C `double` (`KVal.num`). The
  Linux boot protocol is exact byte offsets and 8/16/32-bit
  fields (e.g. magic `0xAA55` at offset `0x1FE`, `code32_start`
  at `0x214`). Doubles cannot hold those fields safely, and
  KIRO has no `u8` / `u16` / `u32` / `u64`.
- **No bitwise operators** (`&`, `|`, `^`, `<<`, `>>`) and **no
  hex literals** (`0x100000` is not a KIRO number). Both are
  needed constantly in boot code (flags, addresses, masks).
- **No byte buffers.** KIRO lists are dynamic arrays of boxed
  `KVal` values (number / text / list / function) — not bytes.
  There is no `[u8; N]`, no way to hold a 512-byte sector or a
  setup header as bytes.
- **No file I/O, no disk access.** KIRO has no `open` / `read`
  and no way to reach a disk. There is no ATA driver, no
  ISO9660/FAT/ext filesystem, and no way to find a `bzImage`
  file on the CD from KIRO.
- **No inline assembly, no register control.** KIRO cannot set
  a CPU register, load a GDT, switch off paging, do a far jump,
  or run `cli` / `inb` / `outb`. All of that lives in C/assembly
  today (`boot.s`, `krt.c`).
- **No structs.** The boot protocol is one struct after another
  (`setup_header`, `boot_params`, e820 entries). KIRO has no
  way to lay fields out at fixed byte offsets.
- **No text indexing/slicing.** `list[i]` works on lists only;
  `text[i]` does not exist, so parsing a header out of a byte
  string is not expressible.
- **No `break`, no bare call statements.** A call like
  `greet()` alone on a line is not a statement — calls work
  only inside `let` / `print`. Minor, but it shapes how shell
  commands are written.
- **While loops are capped** at 100,000 iterations by the
  compiler's guard (`k_error("while loop ran too long")`). A
  byte-copy loop over a multi-megabyte kernel would hit that
  cap unless the copy is done in the C shim.
- **No modules/imports.** One file, one program.

### 2.2 The compiler

- It emits a boxed `KVal` for **every** value, with `malloc`
  behind every string/list. That is fine for a shell; it is
  the wrong shape for byte-exact boot structures.
- `k_input` calls `fgets(stdin)`. In the kernel, `fgets` is
  the keyboard. There is no second input source (disk) wired
  to any KIRO builtin.
- The generated C is compiled freestanding with the shim
  headers (`-I.`), so the compiler itself needs **no** change
  for M3 — but any new KIRO builtin (e.g. a memory peek/poke)
  is a compiler change plus a `krt.c` change, together.

### 2.3 The runtime (`krt.c`, 714 lines) and boot code

- **No disk driver.** No ATA PIO/DMA, no ATAPI, no ISO9660.
  The kernel cannot read any file from the CD it booted from.
- **No memory map.** `boot.s` sets up the stack and calls
  `main()` — and **throws away the Multiboot info pointer**
  (EBX). GRUB hands us the memory map (e820), the module list
  and the command line in that struct, and we currently ignore
  all of it. The bootloader stage needs it.
- **No GDT / paging / long mode.** We run on GRUB's GDT, in
  32-bit protected mode, paging off. There is no IDT either —
  keyboard input is polling (`0x64`/`0x60`), not IRQ1.
- **Bump allocator, 256 KB, `free()` does nothing.** A real
  bzImage is several megabytes (a tiny one ~8 MB; Mint's 6.14
  is far bigger). It does not fit in a 256 KB heap, and the
  heap is not even the right tool — a bootloader copies the
  kernel to a fixed physical address, it does not `malloc` it.
- **One 16 KB stack, one flat address space.** The kernel
  itself is linked at **1 MB (0x100000)** — see §4 for why
  that collides with Linux.
- **VGA text only (0xB8000, 80×25).** No framebuffer, no mode
  setting. Linux will take over the display itself, so this
  is a limit of the shell, not of the boot stage.

### 2.4 What we do NOT need (to avoid over-building)

- **No decompression in the bootloader.** The bzImage file
  already contains its compressed payload; the kernel's own
  real-mode setup code decompresses it after we jump to it.
  We only move the file's bytes.
- **No initrd for the first proof.** The first Linux boot
  should be a tiny kernel with no initrd and `console=ttyS0`,
  so success is one line in the serial log, not a whole
  userspace.
- **No 64-bit boot protocol for the first proof.** The
  32-bit protocol (§3.3) is the practical route from a
  32-bit GRUB-loaded stage. Long mode comes later, if ever.

## 3. The Linux x86 boot protocol (primary source)

Source: The Linux Kernel documentation, "The Linux/x86 Boot
Protocol", https://www.kernel.org/doc/html/latest/arch/x86/boot.html
(protocol versions 2.00–2.15; current text). Summary only — the
doc is authoritative where this summary is short.

### 3.1 The bzImage file layout

```
offset 0x0000: boot sector, 512 bytes
                magic 0xAA55 at offset 0x1FE
offset 0x0200: setup code (real-mode), (setup_sects + 1) * 512 bytes total
offset 0x01F1: setup_header starts (setup_sects at 0x1F1)
                protocol version at 0x206
                loadflags at 0x211 — bit 0 (0x01) = LOAD_HIGH (bzImage)
                code32_start at 0x214 — default 0x100000
offset (setup_sects + 1) * 512: protected-mode kernel (the bulk)
                if setup_sects == 0, treat it as 4
```

- `is_bzImage = (protocol >= 0x0200) && (loadflags & 0x01)`
- bzImage protected-mode part loads at **0x100000**;
  zImage/Image at 0x10000.

### 3.2 Memory layout the loader must build (protocol ≥ 2.02)

```
0x100000  +------------------------+  protected-mode kernel (bzImage)
          |  I/O memory hole       |
0x0A0000  +------------------------+
          |  (BIOS / EBDA — leave alone)
          |  command line          |
X+0x10000 +------------------------+
          |  Stack/heap            |  real-mode setup's stack/heap
X+0x08000 +------------------------+
          |  Kernel setup          |  real-mode setup code
          |  Kernel boot sector    |
X         +------------------------+  X = low, as low as the loader permits
```

- Real-mode setup is relocatable to any address between
  0x10000 and end of low memory (protocol ≥ 2.02).
- Keep the "memory ceiling" low; do not use memory above
  0x9A000 for old kernels. Use INT 12h to check low memory
  (only possible before leaving real mode — GRUB has already
  left it, so our stage must get the map from Multiboot
  instead; see §4).
- `boot_params` ("zero page", 4096 bytes, all zero to start):
  the setup header (from file offset 0x01F1) is copied into
  it; then the loader fills in: `type_of_loader`,
  `loadflags |= 0x80` (CAN_USE_HEAP, protocol ≥ 2.01),
  `heap_end` (0xe000 for the layout above),
  `cmd_line_ptr` (protocol ≥ 2.02; address must be between
  end of setup heap and 0xA0000), `ramdisk_image` /
  `ramdisk_size` if an initrd is loaded, video mode, and the
  e820 memory-map entries.

### 3.3 Entry — the 32-bit boot protocol (§1.13, the route for us)

After `boot_params` is built and the kernel is loaded:

- CPU in **32-bit protected mode, paging disabled**.
- A GDT is loaded with descriptors for `__BOOT_CS (0x10)`
  and `__BOOT_DS (0x18)`, both 4 GB flat segments;
  `__BOOT_CS` execute/read, `__BOOT_DS` read/write.
- `CS = __BOOT_CS`; `DS = ES = SS = __BOOT_DS`;
  interrupts disabled.
- **`%esi` = base address of `struct boot_params`**;
  `%ebp = %edi = %ebx = 0`.
- Jump to the **32-bit kernel entry point = start address
  of the loaded kernel** (for a bzImage loaded at 0x100000,
  that is 0x100000 — but see the collision in §4).

The older 16-bit entry (§1.11) jumps far to `seg + 0x20`
with `ds = es = ss = seg` and `sp = heap_end`. We do **not**
use it: returning to real mode from protected mode is a
whole extra job, and the 32-bit protocol exists exactly so
a protected-mode loader (which is what GRUB gives us) can
hand off directly.

The 64-bit protocol (§1.14) is different again: entry =
loaded kernel + 0x200, CPU in 64-bit mode **with paging
enabled** and identity mapping, `%rsi = boot_params`.
**Out of scope** until MxnOS itself can enter long mode.

### 3.4 What the kernel prints when it works

With `console=ttyS0` on the command line, the Linux
kernel's first lines go to the serial port — the same
serial log QEMU already saves for us. The proof string is
`Linux version ...` in `serial.log`. No display driver, no
initrd and no userspace are needed to prove the hand-off
worked.

## 4. The design — bootloader stage in stages

### 4.1 The key shortcut: let GRUB read the disk (Stage B1)

Writing an ATA driver + ISO9660 filesystem just to *find*
the bzImage is the biggest single job in a from-scratch
bootloader, and it is not needed for the first proof.
GRUB already reads the disk. GRUB can load **extra files as
Multiboot modules** alongside our kernel, and it tells us
where they are through the Multiboot info struct (EBX) —
which we currently throw away.

So the first Linux boot is:

```
GRUB loads:  (1) mxnos.kernel  (2) bzImage  (as a Multiboot module)
                |
boot.s passes EBX (Multiboot info) into the kernel
                |
krt.c parses the module list: bzImage address + size
                |
KIRO shell command: boot linux
                |
C shim (new file bootload.c):
  - parse the bzImage setup header at the module address
  - check magic 0xAA55, protocol >= 2.02, LOAD_HIGH set
  - copy real-mode setup to low memory (e.g. 0x90000)
  - copy protected-mode kernel to its load address
  - build boot_params (zero page) + command line
  - fill e820 entries from the Multiboot memory map
  - set up GDT (__BOOT_CS/__BOOT_DS), disable interrupts,
    set ESI = boot_params, zero EBP/EDI/EBX
  - jump to the 32-bit entry point — never returns
```

KIRO's role is the **command and the policy** ("boot
linux", which file, which command line). The byte-moving
and register-setting live in C/assembly shims, because
KIRO cannot express them (§2.1). That split is honest and
must be stated that way in the README and in any
presentation: *the bootloader stage is driven from KIRO;
its byte-level work is a C shim, the same way `krt.c`
already is.*

### 4.2 The 1 MB collision — an open design issue, not a solved one

Our kernel is linked at **0x100000** (linker.ld: `. = 1M`),
and a bzImage's protected-mode part also loads at
**0x100000** by default. They cannot both be there.

Options, in order of preference (to be settled by
experiment, not by assertion):

1. **Load Linux higher, using its relocatable support**
   (protocol 2.05: `relocatable_kernel`, `kernel_alignment`;
   2.10: `init_size`, `pref_address`). Load the protected-mode
   kernel at e.g. 0x1000000 (16 MB) if RAM allows, and enter
   at that address. Needs care: `code32_start` and the
   setup header's expectations must be followed, and the
   kernel must actually be relocatable (check the header
   fields on the real file, do not assume).
2. **Move MxnOS itself.** Link our kernel elsewhere (e.g.
   0x200000) so 0x100000 is free for Linux. Simple in the
   linker, but GRUB/Multiboot and our stack/heap assumptions
   move with it — verify by booting MxnOS alone first.
3. **Copy Linux over MxnOS last.** Load Linux to a staging
   area, then copy it down to 0x100000 as the very last act
   before jumping (MxnOS is finished at that point, so
   overwriting it is safe). This is a classic bootloader
   trick, but the copy code itself must not live in the
   region being overwritten.

**Do not pick one in this document.** The right answer
depends on the actual bzImage's header fields, which we
have not read yet (no bzImage is on disk in this workspace
— see §5).

### 4.3 The honest order of work

| Step | What | Why first | Proof |
|---|---|---|---|
| M4 | Real allocator in `krt.c` (free lists / first-fit, `free()` really frees) + a byte-buffer type the shell can use | The 256 KB bump allocator cannot hold boot structures, and `free()` doing nothing will leak every shell command's strings | `./build.sh` + `./test_m3.py` still exit 0; a new allocator test (allocate/free/reuse) on host + QEMU |
| M4b | KIRO gains the smallest possible low-level builtins: integer values and `peek`/`poke`-style byte access, OR a deliberate decision that byte work stays in C shims | Without one of these, KIRO cannot even *inspect* a setup header | New KIRO test programs compile + run on host and in QEMU |
| M5 | Pass EBX (Multiboot info) into the kernel; parse memory map + module list in `krt.c`; shell command to list modules (`modules`) | This is the whole "let GRUB read the disk" shortcut — without it there is no bzImage to load | QEMU boot with a dummy module file; `modules` lists it with address + size |
| M6 | `bootload.c`: setup-header parsing + validation (magic, protocol, LOAD_HIGH) on a module, reporting only — no jumping yet | Proves we can read a real bzImage header before betting the machine on it | Shell command `bootinfo` prints protocol version, setup_sects, load address |
| M7 | Full hand-off: copy setup + protected-mode kernel, build `boot_params` + e820 + command line, GDT, jump via the 32-bit protocol | The actual Linux boot | Serial log contains `Linux version ...` from the real kernel |
| M8 (later, optional) | Own disk driver (ATA PIO + ISO9660) so MxnOS can find bzImage without GRUB modules | Removes the GRUB crutch; only after M7 works | Same Linux boot, but with no Multiboot module — file read from the CD by our own driver |

**Do not attempt M7 before M4–M6 are verified.** A jump to a
wrong address with a wrong `boot_params` does not print an
error — it hangs or triple-faults, and there is nothing to
debug from.

### 4.4 What the shell gains

- `boot linux` — run the hand-off (M7). Before M7 it must
  print a plain "not ready yet" message, never jump.
- `bootinfo` — parse + print a loaded bzImage's header (M6).
- `modules` — list Multiboot modules GRUB loaded (M5).
- `memmap` — print the memory map from Multiboot (M5).

## 5. What is NOT here yet (facts, 2026-12-01)

- **No bzImage exists in this workspace.** Searched
  `~/workspace` for `vmlinuz*` / `bzImage` — none found.
  The Mint ISO contains a Linux kernel, but extracting it
  is a separate step (unsquashfs the Mint filesystem, or
  take the kernel from the ISO's `/casper/vmlinuz`), and a
  full Mint 6.14 kernel + initrd is the *wrong* first
  target: it is huge and needs an initrd, modules and a
  root filesystem. The right first target is a **tiny
  kernel** (e.g. `make tinyconfig` bzImage, ~8 MB, no
  initrd, `console=ttyS0`), built on a machine with a
  kernel tree — not downloaded blindly.
- **No Linux kernel has been loaded by MxnOS.** Nothing in
  this repo jumps to Linux. Any claim otherwise would be
  false.
- **No 64-bit support, no paging, no interrupts, no disk
  driver, no filesystem.** See §2.
- **The toolchain gap found during M3 is fixed**: this VM
  had lost `qemu-system-i386`, `grub-mkrescue`, `xorriso`
  and 32-bit gcc libs since 2026-11-28; they were
  reinstalled 2026-12-01 (`qemu-system-x86`, `grub-common`,
  `grub-pc-bin`, `xorriso`, `gcc-multilib`). The first M3
  build failed for exactly that reason — the ISO GRUB
  built had no El Torito boot image ("Could not read from
  CDROM (code 0004)" in SeaBIOS) — and was fixed by
  installing `grub-pc-bin`. `build.sh` itself was unchanged
  except for the M3 host check. This is recorded so the
  next person does not re-diagnose it.

## 6. Test plan (for M5–M7, when they are built)

1. Build a tiny bzImage (`tinyconfig`, `console=ttyS0`,
   no initrd) and place it as a GRUB Multiboot module in
   the ISO (`grub.cfg`: `module /boot/bzImage`).
2. Boot in QEMU, run `modules` — the bzImage must be
   listed with a plausible address and size.
3. Run `bootinfo` — protocol ≥ 2.02, `LOAD_HIGH` set,
   `setup_sects` sane, load address printed.
4. Run `boot linux` — QEMU serial log must contain
   `Linux version ...` within ~10 s. If it hangs, the
   failure is in `boot_params`/GDT/entry, not in Linux.
5. Regression: `./build.sh` and `./test_m3.py` still
   pass — the shell must still work when Linux is *not*
   booted.

## Sources

- The Linux/x86 Boot Protocol (kernel.org, latest):
  https://www.kernel.org/doc/html/latest/arch/x86/boot.html
  — memory layout (§1.1), sample boot configuration
  (§1.8), loading the rest of the kernel (§1.9), running
  the kernel (§1.11), 32-bit boot protocol (§1.13),
  64-bit boot protocol (§1.14).
- GRUB's Linux loading (`stage2/boot.c`, GRUB 0.97):
  shows the same header checks a loader must do
  (setup_sects default 4, `LOAD_HIGH`, `code32_start`).
- MxnOS source read for this design: `~/workspace/kiro/`
  (`compiler.py`, `lexer.py`, `parser.py`),
  `~/workspace/kiro/mxnos/` (`kernel.kiro`, `boot.s`,
  `krt.c`, `krt.h`, `linker.ld`, `build.sh`, `README.md`).
