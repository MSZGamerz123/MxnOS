# MxnOS

**MxnOS is my own operating system.**

## Made with KIRO — my own programming language

The from-scratch kernel in this repo (`mxnos/`) is written in **KIRO, a programming language I built myself** — its own lexer, parser, interpreter and a KIRO-to-C compiler that produces native binaries with no Python needed at runtime.

- KIRO: https://github.com/MSZGamerz123/Kiro
- The kernel is written in KIRO (`kernel.kiro`) and compiled to native code with the KIRO compiler. A small freestanding C shim (`krt.c`) gives the generated code its `printf`/`malloc`, VGA text output and serial port — no message text lives in the shim.

## Two tracks

| Track | What it is | Where |
|---|---|---|
| **(1) Mint-based MxnOS — the usable OS** | Linux Mint 22.3 "Zena" remastered and rebranded as MxnOS. This is the OS people can install and use. | `scripts/`, `files/`, `PLAN.md` (this folder) |
| **(2) KIRO kernel — the from-scratch OS** | A tiny kernel written in KIRO. M1 boots and prints "Hello, MxnOS"; M2 reads real keyboard input. The learning track. | `mxnos/` |

## Track 1 — Mint-based MxnOS v0.1

- **Base:** Linux Mint 22.3 "Zena" (Cinnamon 6.6.4), Ubuntu 24.04.3 LTS, kernel 6.14, security updates until April 2029.
- **Identity:** OS name `MxnOS` everywhere (`os-release`, `lsb-release`, `issue`, GRUB menu), own navy + gold branding, own wallpaper, boot splash and login background. No Mint artwork shipped.
- **Method:** manual chroot remaster — unpack the ISO's `filesystem.squashfs`, customise inside a chroot, repack, rebuild the ISO. The scripts in `scripts/` do it step by step:
  - `01-download-verify.sh` — download the Mint ISO + verify its SHA-256
  - `02-extract.sh` — extract the ISO and filesystem
  - `03-customize.sh` (+ `customize-inner.sh`) — branding, packages, settings
  - `04-repack.sh` — rebuild the ISO
  - `05-waydroid-setup.sh` — optional Android-apps support (Waydroid) after install
- **Status:** v0.1 ISO built and boot-verified in QEMU (branded GRUB "Welcome to MxnOS v0.1", live boot, text login reached). The ISO itself is **not in this repo** (3.5 GB) — build it with the scripts above. See `BUILD-REPORT.md` for the full build log.
- **Open issue:** the graphical desktop (LightDM/Cinnamon) stayed black in QEMU while the text login works — under diagnosis.
- **Legal:** Linux Mint is open source (GPL) and encourages forking. The "Linux Mint" name and logo are trademarked, so this derivative uses its own name (MxnOS) and its own artwork, and never claims to be Linux Mint.

## Track 2 — KIRO kernel (M1 + M2)

- **M1:** kernel boots in QEMU, prints `Hello, MxnOS` + `MxnOS v0.1 - kernel M1`.
- **M2:** real keyboard input — a PS/2 driver in `krt.c` polls port 0x60, turns scancodes into ASCII, and KIRO's `input()` reads a line until an empty line stops the loop.
- **Build it:** `cd mxnos && ./build.sh` — kernel.kiro → KIRO compiler → C → bootable ISO → QEMU.
- **Roadmap:** M3 shell (help/about/clear) → M4 real memory management.

## The hybrid vision

Android runs on a Linux kernel, so there is nothing to mix — the plan is one Linux kernel running the Linux desktop and Android apps side by side (Waydroid container). Native Windows apps without a Wine-style layer would need an NT-compatible layer (ReactOS-style) — a years-long project, not part of v1.
