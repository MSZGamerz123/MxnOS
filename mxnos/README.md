# MxnOS — milestones M1–M7b: "Hello, MxnOS" + keyboard + shell + real allocator + booting Linux

MxnOS is an operating system written in KIRO, Manjot's own programming
language. M1 is the first proof that it works: the kernel boots in
QEMU and prints `Hello, MxnOS` on the virtual screen. M2 adds a real
keyboard: what you type appears on screen, and KIRO's `input()` reads
it for real. M3 adds a shell: the kernel understands commands
(`help`, `about`, `clear`, `exit`) instead of just echoing lines.
M4 gives the kernel a real memory allocator: `free()` really frees,
and the memory comes back. M5–M7 turn it into a bootloader: M5 reads
GRUB's Multiboot info, M6 reads a real Linux kernel header, M7 boots
that Linux kernel. M7b finishes the boot: Linux runs its first
program — a tiny `/init` that prints `Hello from MxnOS init`.

## Files

| File | What it is |
|---|---|
| `kernel.kiro` | The kernel itself, written in KIRO. M3: a shell — `help`, `about`, `clear`, `exit`; unknown commands get an answer; an empty line just asks again. |
| `boot.s` | ~40 lines of assembly: Multiboot header, stack setup, calls `main`. |
| `linker.ld` | Puts the kernel at 2 MB (moved from 1 MB in M7 so Linux can take 0x100000), Multiboot header first. |
| `grub.cfg` | GRUB menu: one entry, loads the kernel. |
| `krt.c` / `krt.h` | The freestanding runtime (see below). M2: PS/2 keyboard driver + real `fgets()`. M4: first-fit free-list allocator — `free()` really frees, blocks split and coalesce; `krt_memtest()` proves it at boot; `krt_mem_free()` / `krt_mem_used()` / `krt_mem_dump()` report on the heap. M4b: `krt_peek` / `krt_poke` (one raw byte at an address). M5: `krt_multiboot_init` + `krt_modules_print` / `krt_memmap_print` (GRUB's Multiboot info). M6: `krt_bootinfo_print` (finds the bzImage module and hands it to `bootload.c`); `krt_put_hex32` / `krt_put_hex64` exported for it. M7: `krt_bootlinux` (the `boot linux` hand-off), plus `krt_find_module` / `krt_get_mmap` / `krt_mem_upper_kb` helpers for it. |
| `bootload.c` | The M6+M7 bzImage code: M6 parses the setup header from a module in memory, validates magic / HdrS / protocol / LOAD_HIGH / code32_start, detects XZ vs gzip from the payload magic bytes, and prints every field. M7 adds the hand-off: copy setup + kernel to their load addresses, build `boot_params` + e820 + command line, check the payload really is XZ and the decompressed range fits in RAM, then jump via `bootjump.s`. M7b adds the initramfs: load it at `0x2000000`, set the ramdisk fields in `boot_params`, and extend the command line with `init=/init`. |
| `bootjump.s` | M7: the last jump — loads the GDT (`__BOOT_CS` 0x10, `__BOOT_DS` 0x18), sets ESI to the boot_params, zeroes EBP/EDI/EBX, and far-jumps to Linux. Never returns. |
| `stdio.h`, `stdlib.h`, `string.h`, `math.h` | Shim headers — ours, not the computer's. |
| `build.sh` | Builds everything and boots it in QEMU. |
| `test_m2.py` | The M2 keyboard proof (retired: M3 replaced the echo loop with the shell, so its checks no longer apply). |
| `test_m3.py` | The M3 shell proof: boots the ISO and types real commands through the QEMU monitor. |
| `test_m4.py` | The M4 allocator proof: host test of the real `krt.c` + QEMU boot checking the kernel's own self-test lines and the shell on top of it. |
| `test_m4_host.c` | Host harness for M4: runs `krt_memtest()` plus a 600-cycle random alloc/free stress loop. |
| `m4b-test.kiro` | The M4b proof program: hex literals, `int()`, `peek`/`poke` — runs in the interpreter, compiled on the host, and as a QEMU kernel. |
| `test_m4b.py` | The M4b proof: interpreter + compiled + QEMU, restores the shell kernel, then runs the M3/M4 regression. |
| `test_m5.py` | The M5 proof: host stubs + QEMU boot with the dummy module; types `modules` / `memmap` / `exit` and checks the serial log, then runs the M3/M4/M4b regression. |
| `test_m6.py` | The M6 proof: host stub + QEMU boot with the dummy and bzImage modules; types `bootinfo` / `modules` / `exit` and checks every header field in the serial log, then runs the M3/M4/M4b/M5 regression. |
| `test_m7.py` | The M7 proof: host stub + QEMU boot typing `boot linux` and checking the serial log for the hand-off lines and Linux's own `Linux version 7.3.7-mxnos-tiny` line, then the M3/M4/M4b/M5/M6 regression. |
| `init.c` | M7b: a tiny static 32-bit `/init` — prints `Hello from MxnOS init`, then an `init> ` prompt (`hello`, `poweroff`). PID 1 never exits. |
| `build_initramfs.sh` | M7b: packs `init` into `initramfs.cpio` (built, not source). |
| `initramfs.list` | M7b: the file list for the initramfs (just `/init`). |
| `test_init.py` | The M7b proof: QEMU boot typing `boot linux`, checking the serial log for `Run /init as init process`, `Hello from MxnOS init` and the `init> ` prompt, then the M3–M7 regression. |
| `grub.cfg` | GRUB menu: loads the kernel, the 256-byte `dummy.bin` module (M5) and the `bzImage` module (M6) so `bootinfo` has a real header to parse. |
| `linux-boot-design.md` | The design for the Linux hand-off (§4.3 is the milestone order). M7 built it: the KIRO kernel now boots the tiny Linux kernel in QEMU. |
| `mxnos.iso` | The bootable image (built, not source). |
| `shot.png` | Screenshot of the boot from the latest `./build.sh` run. |
| `serial.log` | The boot from the latest `./build.sh` run, from the serial port. |
| `m2-shot.png` | Screenshot after typing in M2 (proof). |
| `m2-serial.log` | The typed lines, from the serial port (proof). |
| `m3-shot.png` | Screenshot of the M3 shell (proof). |
| `m3-serial.log` | The shell session, from the serial port (proof). |

## Build and run

```bash
./build.sh      # build + boot + hello check (exit 0)
./test_m3.py    # the shell proof: real commands typed into QEMU
```

That is the whole thing: KIRO → C → kernel → ISO → QEMU. It needs
`python3`, `gcc` (32-bit), `grub-mkrescue`, `xorriso` and
`qemu-system-i386` installed.

## How KIRO becomes a kernel — the honest version

The boot flow is: power on → GRUB loads the kernel → `boot.s` sets up
a stack and calls `main()` → `main()` is the compiled KIRO program →
its `print` lines appear on screen → the CPU halts.

The tricky part is this: the KIRO compiler makes C that expects a
normal computer underneath it. Its `print` becomes `printf`, its
strings use `strdup` and `malloc`, its numbers use `snprintf` and
`strtod`. A kernel has no operating system underneath it, so none of
those functions exist yet.

The smallest honest fix is a **freestanding runtime** (`krt.c`):

- **The generated `kernel.c` is compiled unchanged.** Nothing in it
  is edited. What changes is only which headers it gets: the build
  uses `-I.`, so when the generated C says `#include <stdio.h>`,
  gcc finds *our* `stdio.h` in this directory instead of the
  computer's. The same for `stdlib.h`, `string.h` and `math.h`.
  Those four files only include `krt.h`.
- **`krt.c` implements the functions** the generated C calls:
  - `printf` / `fprintf` / `vfprintf` / `snprintf` — a small
    formatter (`%s %d %lld %c %% %g`). It writes each character to
    the VGA text buffer at `0xB8000` (memory-mapped I/O: writing a
    character there makes it appear on screen), and also to serial
    port COM1 (`0x3F8`, port I/O) so the boot can be checked from a
    log file too.
  - `malloc` / `calloc` / `realloc` — since M4, a first-fit
    free-list allocator (256 KB heap, 16-byte block headers):
    `free()` really frees, blocks split and coalesce, and a magic
    number catches double frees and wild pointers. Before M4 this
    was a bump allocator and `free()` did nothing. The heap is
    still fixed at 256 KB, and running out still halts.
  - `krt_peek` / `krt_poke` (M4b) — one raw byte at an exact
    address, for KIRO's `peek()` / `poke()` builtins.
  - `strlen`, `strcpy`, `strcat`, `strcmp`, `memcpy`, `memset`,
    `strdup` — small hand-written versions.
  - `trunc`, `fabs`, `strtod` — small hand-written versions.
  - `exit()` — halts the CPU. There is no process to return to.
  - `fgets()` — returns NULL. There is no keyboard input in M1
    (that is M2), so if KIRO code ever calls `input()`, it halts
    with an error instead of pretending to read something.
- **Number formatting is simplified**: whole numbers print as
  integers (like the interpreter); other numbers print in fixed
  notation with up to 15 significant digits — no scientific
  notation. M1 only prints text, so this is enough.
- **64-bit division is done with 32-bit operations only**, so the
  kernel never needs libgcc (32-bit libgcc is not installed here).

So when the screen says `Hello, MxnOS`, the string genuinely comes
from `kernel.kiro`. The path is: KIRO `print` → compiler's `k_print`
→ our `printf` → VGA memory `0xB8000`. The shim only provides the
plumbing the language already expects — it does not contain the
message.

## Verified — M1 works

Built and booted 2026-11-28 on this machine (`./build.sh`, exit 0).
The QEMU serial log (`serial.log`) reads:

```
Hello, MxnOS
MxnOS v0.1 - kernel M1
```

and the screenshot (`shot.png`) shows the same two lines at the top
of the virtual screen. `grub-file --is-x86-multiboot mxnos.kernel`
passes. The host check in the same build run prints the identical
two lines from the KIRO program on its own, so the kernel text is
byte-identical to what the interpreter produces.

Two real problems were found and fixed while building M1:

1. **The Multiboot header was landing at the end of the file.**
   The first build's serial log was empty and `grub-file` said the
   kernel was "NOT MULTIBOOT". The linker had put the `.multiboot`
   section at file offset `0x337c` — past the 8 KB limit the
   Multiboot spec allows — because a section that is not marked
   allocatable gets placed after all the loaded sections. Fix:
   `.multiboot` now lives *inside* the `.text` output section in
   `linker.ld`, as its very first input, so the header is at the
   start of the file where GRUB looks for it.
2. **Linker warning about an executable stack** — fixed by adding
   a `.note.GNU-stack` section to `boot.s`. (The remaining "LOAD
   segment with RWX permissions" warning is harmless for a toy
   kernel: one segment holds code and data together.)

## M2: the keyboard — how a key press becomes a letter

`kernel.kiro` now loops: it prints a prompt (`MxnOS> `), reads a
line with `input()`, prints `You typed: ...` back, and stops when you
press Enter on an empty line. The whole loop is KIRO — no C code in
the kernel decides what to print.

`input()` works because the compiler's `k_input` calls `fgets()`, and
`fgets()` in `krt.c` is now real. The path of one key press:

1. You press a key. The keyboard sends a **scancode** — a number
   that says *which* key it was, not which letter. Pressing 'm'
   sends `0x32`; letting go sends `0xB2` (the same number + `0x80`,
   a "break" code).
2. The keyboard controller holds that byte until the kernel asks for
   it. `fgets()` **polls** the status port `0x64`: bit 0 set means "a
   byte is waiting". When it is, it reads the byte from the data
   port `0x60`. This is "port I/O" — reading a numbered port, not
   memory. (Polling means the kernel waits in a loop. Real OSes use
   an interrupt, IRQ1, so the CPU can do other work while waiting —
   that needs an interrupt table, so it is a later milestone.)
3. The scancode goes through a small **scancode-set-1 table** (US
   layout) that turns it into a letter: `0x32` → `'m'`. Shift keys
   are tracked separately (left and right), Caps Lock toggles, and
   Shift + Caps Lock together cancel out for letters — like a real
   keyboard. Shifted digits give `! @ # $ ...`.
4. The letter is **echoed** on the screen the moment it is typed
   (through the same `vga_putc` that prints everything else, so it
   also lands in the serial log). Backspace erases the last letter
   from the line *and* from the screen. Enter ends the line.
5. `fgets()` returns the line, `k_input` strips the newline, and
   KIRO gets the text as a normal string.

The controller translates the keyboard's own scancode set 2 into
set 1 for us — that translation is switched on by default, so the
table above is the one every simple OS uses. Arrow keys and other
extended keys arrive with a `0xE0` prefix and are skipped; Tab, Esc,
Ctrl, Alt and the F-keys have no letter and are ignored; the Caps
Lock LED is not lit. Those are honest M2 limits, not bugs hiding.

The compiler itself did **not** change for M2: it already made
`input()` call `fgets()`. Only the shim grew a keyboard. And the
message text still comes from `kernel.kiro` — the shim contains no
words of its own, only the plumbing.

## Verified — M2 works

Built and booted 2026-11-28 (`./build.sh`, exit 0, then
`./test_m2.py`, exit 0). The test typed real keys through the QEMU
monitor: `manjot` + Enter, then `hellp`, Backspace, `o` + Enter
(to prove Backspace works), then Enter on an empty line. The serial
log (`m2-serial.log`) reads:

```
Hello, MxnOS
MxnOS v0.1 - kernel M2
Type something and press Enter. An empty line stops.
MxnOS> manjot
You typed: manjot
MxnOS> hellp\bo
You typed: hello
MxnOS>
MxnOS says goodbye.
```

(The `\b` in the log is the Backspace byte itself — the screen shows
`hello`, because the `p` was erased before `o` was typed.) The
screenshot (`m2-shot.png`) shows the same typed lines on the virtual
screen. The compiler was re-verified after M2 with no changes to it:
`hello.kiro`, `logic.kiro` and `v03.kiro` (stdin "Manjot") are still
byte-identical interpreter vs compiled, and factorial(10) is still
3628800 both ways.

## M3: the shell — the kernel understands commands

`kernel.kiro` is now a loop that reads a line and *decides* what
to do with it, instead of echoing it back:

- `help` — prints the command list.
- `about` — prints what MxnOS is (M1 hello, M2 keyboard, M3 shell).
- `clear` — prints 30 blank lines. That is honest about what it
  is: KIRO has no screen-clear primitive, so the VGA driver
  scrolls the old text away as blank lines arrive. A real clear
  (resetting the VGA cursor and blanking the buffer) needs a
  runtime call KIRO cannot express yet — that is later work, not
  hidden here.
- `exit` — leaves the shell; the kernel prints
  `MxnOS says goodbye.` and halts.
- Anything else — `Unknown command: <what you typed>` and a
  reminder to type `help`.
- An empty line just asks again (in M2 it stopped the loop).

The compiler did **not** change for M3: `if` / `else if`,
string `==`, `while` and `input()` already existed. Only
`kernel.kiro` changed, plus the tests. The host check in
`build.sh` now feeds the same commands (`help`, `about`,
`bogus`, empty line, `clear`, `exit`) to the compiled host
binary, so host and kernel agree.

## Verified — M3 works

Built and booted 2026-12-01 (`./build.sh`, exit 0, then
`./test_m3.py`, exit 0). The test typed real commands through
the QEMU monitor: `help`, `about`, `bogus`, Enter on an empty
line, `clear`, `exit`. The serial log (`m3-serial.log`) reads:

```
Hello, MxnOS
MxnOS v0.1 - kernel M3
Type help for a list of commands.
MxnOS> help
Commands:
  help  - show this list
  about - what MxnOS is
  clear - clear the screen
  exit  - leave the shell
MxnOS> about
MxnOS is an operating system written in KIRO,
Manjot's own programming language.
M1 said hello. M2 read the keyboard.
M3 is this shell.
MxnOS> bogus
Unknown command: bogus
Type help for a list of commands.
MxnOS>
Type help for a list of commands.
MxnOS> clear
                          (30 blank lines)
MxnOS> exit
MxnOS says goodbye.
```

All 10 checks in `test_m3.py` passed: boot hello, M3 version
line, help text, about text, unknown-command handling, exit,
commands in the typed order, the long run of blank lines from
`clear`, and no leftover `You typed:` from M2. The screenshot
(`m3-shot.png`) shows the same shell session on the virtual
screen. (Its top lines also show leftover SeaBIOS boot text:
the kernel writes over the VGA buffer without clearing it on
entry, so short lines leave fragments of what was there
before. Cosmetic — the serial log is the clean proof.)

One real problem was found and fixed while building M3, and
it was **not** in the kernel: this machine had lost the
32-bit/QEMU toolchain since 2026-11-28 (`qemu-system-i386`,
`grub-mkrescue`, `xorriso` and the 32-bit gcc libraries were
all gone). The first M3 build compiled fine but the serial
log was empty — SeaBIOS said `Could not read from CDROM
(code 0004)` because the ISO GRUB built had no El Torito
boot image. Fix: reinstall the toolchain
(`qemu-system-x86`, `grub-common`, `grub-pc-bin`,
`xorriso`, `gcc-multilib`). `grub-pc-bin` is the piece that
provides the BIOS boot image; without it `grub-mkrescue`
silently makes an unbootable ISO. After that, the same
`build.sh` passed unchanged.

The compiler was re-verified after M3 with no changes to it:
the M3 program's host output is byte-identical to the
interpreter's, and `v03.kiro` still produces the same
results compiled as interpreted.

## M4: a real allocator — free() really frees (verified 2 Dec 2026)

M4 replaced the bump allocator with a first-fit free-list allocator
in `krt.c`: `free()` really frees, blocks split and coalesce, and a
magic number in each block header catches double frees and wild
pointers. The kernel proves its own heap on every boot
(`boot.s` calls `krt_memtest()` before `main()`): 9/9 checks pass
on host and in QEMU, plus a 600-cycle stress loop. Verified:
`./build.sh`, `./test_m3.py` and `./test_m4.py` all exit 0.
Limits, honestly: the heap is still one fixed 256 KB and running
out still halts the kernel; there is no byte-buffer type or `mem`
command yet. Full detail lives in Manjot's private build doc, not
here.

## M4b: low-level builtins — hex, int(), peek/poke (verified 2 Dec 2026)

M4b gave KIRO the smallest low-level tools it needs to inspect
real memory: hex literals (`0xFF`), `int()` (drop the fraction),
`peek(addr)` (one byte as a number) and `poke(addr, byte)`.
In the kernel they touch real memory through `krt.c`; on the host
and in the interpreter they use a 64 KB scratch RAM, so the same
program runs safely everywhere. Verified: `m4b-test.kiro` runs in
the interpreter, as a compiled host binary, and as a QEMU kernel
— where it reads the kernel's own Multiboot magic bytes
(`02 B0 AD 1B`) at `0x200000`. Proof: `./test_m4b.py` exit 0.
Full detail lives in Manjot's private build doc, not here.

## M5: Multiboot info — the kernel asks GRUB what the machine looks like (verified 2 Dec 2026)

M5 saves what GRUB leaves in the registers at boot (EAX = magic,
EBX = Multiboot info pointer) and parses it in `krt.c`: the shell
gained `modules` (lists what GRUB loaded, with address + size)
and `memmap` (the physical memory map: start, end, type). A
256-byte dummy module rides in the ISO so `modules` has something
real to list. Verified: `./test_m5.py` exit 0 — the QEMU serial
log shows `Multiboot: magic OK`, `modules: 1 module(s)` with
`(256 bytes) dummy`, and a 6-region map starting at `0x0`
(`type 1 (available)`). On the host both commands honestly say
there is no Multiboot info. Full detail lives in Manjot's
private build doc, not here.

## M6: bootinfo — the kernel reads a real Linux kernel header (verified 2 Dec 2026)

M6 parses the setup header of a real Linux kernel (bzImage,
Linux 7.3.7-mxnos-tiny, 795,136 bytes) that GRUB loads as a
module: the shell gained `bootinfo`, which validates the boot
magic (`0xAA55`), the `HdrS` signature, the protocol (2.15),
the `LOAD_HIGH` flag and the entry address, and detects the
payload compression from its magic bytes (XZ, at file offset
`0x4079`) — then prints every field. It only reports: nothing
jumps to Linux and nothing is copied (that is M7). Verified:
`./test_m6.py` exit 0 — the QEMU serial log shows
`bootinfo: OK - header valid` with `pref_address:
0x0000000001000000` and `init_size: 3612672 bytes`. Correction
found while building M7: M6 first read three fields at offsets
8 bytes too far, and printed `pref_address 0x372000` /
`init_size 776424` / `payload 0, 0` — those were wrong; the true
values are the ones above, with `payload_offset 121` /
`payload_length 761260`. The bzImage itself is a local build
artifact, never pushed to GitHub. Full detail lives in Manjot's
private build doc, not here.

## M7: boot linux — MxnOS boots Linux (verified 2 Dec 2026)

M7 is the actual hand-off: the shell gained `boot linux`, which
copies the bzImage setup (16,384 bytes) to `0x90000` and the
protected-mode kernel (778,752 bytes) to `0x100000`, builds the
`boot_params` (command line `console=ttyS0` at `0x9E000`) and
the e820 memory map from GRUB's Multiboot map, loads a GDT and
jumps to Linux via the 32-bit boot protocol. The 1 MB collision
was resolved by moving MxnOS itself to 2 MB (`linker.ld`): the
Linux kernel is not relocatable, so Linux keeps `0x100000`.
MxnOS does not decompress the XZ payload — the kernel's own
stub does that after the jump, exactly as the boot protocol
requires. Verified: `./test_m7.py` exit 0 — the QEMU serial
log shows the hand-off lines and then Linux's own first line,
`Linux version 7.3.7-mxnos-tiny`. With no initrd and no root
filesystem the kernel then panics (`No working init found`) —
expected, not a failure. Full detail lives in Manjot's
private build doc, not here.

## M7b: Linux runs its first program — no more panic (verified 2 Dec 2026)

M7 ended in a panic because Linux had no init to run. M7b gives
it one: a tiny static 32-bit program, `init.c`, built into an
initramfs (`build_initramfs.sh`, `initramfs.list`) that `boot linux`
now loads at `0x2000000` and points to with the ramdisk fields in
`boot_params`, with the command line extended to
`console=ttyS0 init=/init`. Linux unpacks the initramfs and runs
`/init`: the serial log shows `Run /init as init process`, then
`Hello from MxnOS init` and an `init> ` prompt (`hello`,
`poweroff`). No panic. Verified: `./test_init.py` exit 0 — 19
QEMU checks, plus the M3–M7 regression. One real failure on the
way: the first boot panicked `Failed to execute /init (error -8)`
because the tiny kernel config leaves executable loading off — the
kernel was rebuilt with `CONFIG_BINFMT_ELF=y` and
`CONFIG_BINFMT_SCRIPT=y`. The bzImage and the initramfs are
binaries, so they stay local and are not in this repo. Full detail
lives in Manjot's private build doc, not here.

## What is NOT done yet

- Filesystem, multitasking: still not started.
- Disk driver (M8): next step, optional.

## Interview one-liner

"I built my own language KIRO, then a compiler that turns KIRO into
native machine code, then wrote a kernel in KIRO. GRUB loads the
kernel, the kernel talks to hardware directly — VGA memory for the
screen, port 0x60 for the keyboard — and runs a shell on top. For the
kernel I wrote a small freestanding runtime that gives the compiled
KIRO code its printf and malloc on bare metal, with no operating
system underneath. The shell understands help, about, clear and
exit. M4 replaced the bump allocator with a real one — a first-fit
free list, so free() really frees and neighbouring free blocks
merge back together, and the kernel proves its own heap with a
self-test on every boot. M5 reads the Multiboot info GRUB hands
over at boot, so the shell can list loaded modules and print the
physical memory map. M6 reads the setup header of a real Linux
kernel GRUB loaded as a module — magic, protocol, load address,
compression — and reports it. M7 is the hand-off itself: the
kernel copies the Linux setup and kernel to their load addresses,
builds the boot parameters and memory map, and jumps to Linux
via the 32-bit boot protocol — and Linux really boots: the serial
log shows `Linux version 7.3.7-mxnos-tiny`. M7b finishes the boot:
Linux runs its first program — a tiny /init that prints `Hello from
MxnOS init` — instead of panicking."
