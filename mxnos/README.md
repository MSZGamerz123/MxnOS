# MxnOS — milestones M1–M2: "Hello, MxnOS" + keyboard input

MxnOS is an operating system written in KIRO, Manjot's own programming
language. M1 is the first proof that it works: the kernel boots in
QEMU and prints `Hello, MxnOS` on the virtual screen. M2 adds a real
keyboard: what you type appears on screen, and KIRO's `input()` reads
it for real.

## Files

| File | What it is |
|---|---|
| `kernel.kiro` | The kernel itself, written in KIRO. M2: prints hello, then loops — reads a line with `input()`, prints it back, stops on an empty line. |
| `boot.s` | ~40 lines of assembly: Multiboot header, stack setup, calls `main`. |
| `linker.ld` | Puts the kernel at 1 MB, Multiboot header first. |
| `grub.cfg` | GRUB menu: one entry, loads the kernel. |
| `krt.c` / `krt.h` | The freestanding runtime (see below). M2: PS/2 keyboard driver + real `fgets()`. |
| `stdio.h`, `stdlib.h`, `string.h`, `math.h` | Shim headers — ours, not the computer's. |
| `build.sh` | Builds everything and boots it in QEMU. |
| `test_m2.py` | The M2 keyboard proof: boots the ISO and types real keys through the QEMU monitor. |
| `mxnos.iso` | The bootable image (built, not source). |
| `shot.png` | Screenshot of the boot from the latest `./build.sh` run. |
| `serial.log` | The boot from the latest `./build.sh` run, from the serial port. |
| `m2-shot.png` | Screenshot after typing in M2 (proof). |
| `m2-serial.log` | The typed lines, from the serial port (proof). |

## Build and run

```bash
./build.sh      # build + boot + hello check (exit 0)
./test_m2.py    # the keyboard proof: real keys typed into QEMU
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
  - `malloc` / `calloc` / `realloc` — a **bump allocator**: one fixed
    256 KB heap, handed out slice by slice. `free()` does nothing;
    memory is never given back. That is fine for M1 (two short
    prints); M4 builds a real allocator.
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

## What is NOT done yet

- M3: shell (`help`, `about`, `clear`).
- M4: real memory management (malloc/free).
- M5: filesystem, multitasking.

## Interview one-liner

"I built my own language KIRO, then a compiler that turns KIRO into
native machine code, then wrote a kernel in KIRO. GRUB loads the
kernel, the kernel talks to hardware directly — VGA memory for the
screen, port 0x60 for the keyboard — and runs a shell on top. For the
kernel I wrote a small freestanding runtime that gives the compiled
KIRO code its printf and malloc on bare metal, with no operating
system underneath."
