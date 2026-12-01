# MxnOS — milestones M1–M4: "Hello, MxnOS" + keyboard + shell + real allocator

MxnOS is an operating system written in KIRO, Manjot's own programming
language. M1 is the first proof that it works: the kernel boots in
QEMU and prints `Hello, MxnOS` on the virtual screen. M2 adds a real
keyboard: what you type appears on screen, and KIRO's `input()` reads
it for real. M3 adds a shell: the kernel understands commands
(`help`, `about`, `clear`, `exit`) instead of just echoing lines.
M4 gives the kernel a real memory allocator: `free()` really frees,
and the memory comes back.

## Files

| File | What it is |
|---|---|
| `kernel.kiro` | The kernel itself, written in KIRO. M3: a shell — `help`, `about`, `clear`, `exit`; unknown commands get an answer; an empty line just asks again. |
| `boot.s` | ~40 lines of assembly: Multiboot header, stack setup, calls `main`. |
| `linker.ld` | Puts the kernel at 1 MB, Multiboot header first. |
| `grub.cfg` | GRUB menu: one entry, loads the kernel. |
| `krt.c` / `krt.h` | The freestanding runtime (see below). M2: PS/2 keyboard driver + real `fgets()`. M4: first-fit free-list allocator — `free()` really frees, blocks split and coalesce; `krt_memtest()` proves it at boot; `krt_mem_free()` / `krt_mem_used()` / `krt_mem_dump()` report on the heap. |
| `stdio.h`, `stdlib.h`, `string.h`, `math.h` | Shim headers — ours, not the computer's. |
| `build.sh` | Builds everything and boots it in QEMU. |
| `test_m2.py` | The M2 keyboard proof (retired: M3 replaced the echo loop with the shell, so its checks no longer apply). |
| `test_m3.py` | The M3 shell proof: boots the ISO and types real commands through the QEMU monitor. |
| `test_m4.py` | The M4 allocator proof: host test of the real `krt.c` + QEMU boot checking the kernel's own self-test lines and the shell on top of it. |
| `test_m4_host.c` | Host harness for M4: runs `krt_memtest()` plus a 600-cycle random alloc/free stress loop. |
| `linux-boot-design.md` | DESIGN ONLY: how a bootloader stage in KIRO could one day load a real Linux kernel (bzImage) and hand control to it. Nothing in it is built yet. |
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
  - `malloc` / `calloc` / `realloc` — since M4, a **first-fit
    free-list allocator**: one fixed 256 KB heap, chopped into
    blocks, each with a 16-byte header (size, next-free pointer,
    magic number, free flag). `malloc()` takes the first free block
    big enough and splits it if there is enough left over; `free()`
    marks the block free and glues it to any free neighbour, so the
    heap does not fill with crumbs; a double free or a wild pointer
    is caught by the magic number and ignored with a warning
    instead of corrupting the list. Before M4 this was a bump
    allocator and `free()` did nothing. The heap is still fixed
    at 256 KB, and running out still halts with an error.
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

## M4: a real allocator — free() really frees

M1–M3 ran on a bump allocator: `malloc()` handed out slices of a
256 KB heap one after another, and `free()` did nothing. Every
string the shell built (every command line, every `print` that
concatenated text) leaked its memory forever. For a shell that runs
for minutes that is fine; for anything that runs longer — and for a
bootloader that must build big structures and throw them away — it
is not. M4 replaces it.

**The design, in plain words.** The heap is still one fixed 256 KB
stretch of memory. It is chopped into blocks. Every block has a
small header in front of it (16 bytes) that says: how big the block
is, whether it is free, and where the next free block is. `malloc()`
walks the list of free blocks and takes the *first* one big enough
("first-fit"); if the block is much bigger than asked for, it is
split in two and the leftover stays free. `free()` marks its block
free again, then glues it to any free neighbour on either side
("coalescing"), so the heap does not fill up with useless crumbs.
A bad pointer (a wrong address, or the same block freed twice) is
caught by a magic number in the header and ignored with a warning,
instead of corrupting the list.

**How it is proven.** The kernel proves its own heap on every boot:
`boot.s` calls `krt_memtest()` before `main()`, and the same nine
checks also run on the host against the exact same `krt.c`
(`test_m4.py`, host part). The checks: allocate + write/read,
free-then-reallocate the same block, reuse of a freed middle hole,
coalescing of two freed neighbours into one big block, double-free
safety, reuse of fragmented holes, `realloc` keeping its data,
`calloc` returning zeroes, and the heap returning to baseline after
everything is freed. The host run adds a 600-cycle random
alloc/free stress loop that checks every block's bytes before
freeing it. `test_m4.py` (QEMU part) then boots the ISO and
checks the self-test lines in the serial log, and types `help` and
`exit` to prove the shell still works on top of the new allocator.

## Verified — M4 works

Built and booted 2026-12-02 (`./build.sh`, exit 0, then
`./test_m3.py`, exit 0, then `./test_m4.py`, exit 0). The QEMU
serial log from the build reads:

```
M4 allocator self-test:
  PASS malloc + write/read 32 bytes
  PASS free reuses the same block
  PASS freed middle block reused
  PASS neighbours coalesce into one block
Warning: double free ignored
  PASS double free ignored safely
  PASS fragmented holes reused
  PASS realloc keeps data
  PASS calloc returns zeroes
  PASS heap back to baseline after test
M4 allocator self-test: 9/9 PASS
M4 heap: 262144 bytes total, 262128 free
Hello, MxnOS
MxnOS v0.1 - kernel M4
```

(The `Warning: double free ignored` line is the deliberate test
doing a double free on purpose — the warning *is* the safety check
working. The heap line says 262128 free because one 16-byte block
header is always in use.) The host run of the same code prints the
same 9/9, plus `PASS stress: heap back to baseline after 600
cycles` and `PASS stress: 200 KB still fits after churn`.
`test_m3.py` still passes all 10 shell checks unchanged — the
shell's strings and lists all go through `malloc`/`free` now, so
the shell session itself is a live workout for the allocator.

Two real problems were found while building M4, both in the *test*,
not the allocator — and both are worth knowing about:

1. **My fragmentation test leaked on purpose-built blocks.**
   It overwrote two still-live pointers with new allocations, then
   freed the new blocks twice. The allocator correctly warned
   about the double frees and reported the leak; the test was
   rewritten to keep the new blocks in a separate array.
2. **A phantom 4 KB "leak" on the host.** The host test's first
   print went through the C library's `putchar`, which silently
   mallocs a 4 KB stdout buffer — inside *our* heap, since the
   test links our `malloc`. The allocator was innocent; the host
   output now uses the `write` system call directly, and the
   self-test measures a baseline (whatever is in use before the
   test) instead of assuming zero.

**What M4 does NOT do yet (honest):** the heap is still one
fixed 256 KB — it cannot grow, and running out still halts the
kernel instead of returning NULL. There is no byte-buffer type the
shell can use yet (KIRO has no way to hold bytes — that needs
compiler builtins, which is M4b work), and no `mem` shell command
to ask the kernel how much memory is free (`krt_mem_free()` exists
in C, KIRO just cannot call it yet). The shell's `clear` is still
30 blank lines, not a real clear. None of that is hidden here.

## What is NOT done yet

- M4b: the smallest KIRO low-level builtins (integer values,
  `peek`/`poke`-style byte access) or a deliberate decision that
  byte work stays in C shims — needed before KIRO can even inspect
  a setup header.
- M5: Multiboot-info parsing — pass EBX into the kernel, list
  modules and the memory map (`modules`, `memmap` shell commands).
- M6/M7: bzImage header validation, then the actual Linux
  hand-off. The Linux-boot bootloader stage is **designed, not
  built.** See `linux-boot-design.md`. No Linux kernel has been
  loaded by MxnOS, and no bzImage exists in this workspace yet.
- Filesystem, multitasking: still not started.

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
self-test on every boot. Next I am designing a bootloader stage so
the same kernel can one day load a real Linux kernel and hand
control to it — that is a design document so far, not built code."
