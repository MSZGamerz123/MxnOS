# MxnOS — Mint-based track (PLAN)

**Date:** 2026-11-28. **Status:** base ISO downloading here, plan + scripts ready.
**Owner:** Manjot Singh (MSZGamerz123).

## 0. Two tracks — do not mix them

| Track | What it is | Where |
|---|---|---|
| **(1) Mint-based MxnOS — MAIN track** | A real, usable OS: Linux Mint remastered and rebranded as MxnOS. This is the OS people can install and use. | `~/workspace/mxnos-mint/` (this folder) |
| **(2) KIRO from-scratch kernel — LEARNING track** | A tiny kernel written in Manjot's own language KIRO. M1 "Hello, MxnOS" and M2 keyboard input are done and verified in QEMU. Kept separate; nothing from here goes into it. | `~/workspace/kiro/mxnos/` — **do not touch** |

The long-term **hybrid vision** (Linux apps native + Windows apps native, no Wine) lives on track (1): Linux apps already run natively on a Mint base. Windows apps natively would need an NT-compatible layer (ReactOS-style) — a years-long project, NOT part of v1. The Windows kernel is closed-source Microsoft software and cannot be copied or reverse-engineered into MxnOS.

## 1. Base: Linux Mint 22.3 "Zena" (verified 2026-11-28)

- **Release:** Linux Mint 22.3, codename **"Zena"**, released 11 January 2026 (stable, not beta).
- **Edition:** **Cinnamon** (the default/flagship edition; Cinnamon 6.6.4). MATE 1.26 and Xfce 4.18 editions also exist — Cinnamon is the pick.
- **Base:** Ubuntu **24.04.3 LTS** ("Noble Numbat"). Mint 22.x is an LTS series.
- **Kernel:** Linux **6.14** (from Ubuntu 24.04.3's HWE stack; Mint 22.3 tracks Ubuntu's newer point-release kernels).
- **Support:** security updates until **April 2029**.
- **ISO file:** `linuxmint-22.3-cinnamon-64bit.iso`
- **ISO size:** 3,091,660,800 bytes (~2.9 GB).
- **SHA-256:** `a081ab202cfda17f6924128dbd2de8b63518ac0531bcfe3f1a1b88097c459bd4`
  (from the official `sha256sum.txt`; verify with `sha256sum -b` after download, and GPG-check `sha256sum.txt.gpg` against the Mint signing key fingerprint `27DE B156 44C6 B3CF 3BD7 D291 300F 846B A25B AE09`.)
- **Download:** https://linuxmint.com/download.php → Cinnamon Edition.
  Mirror used here: `https://mirror.cpsc.ucalgary.ca/mirror/linuxmint.com/releases/stable/22.3/linuxmint-22.3-cinnamon-64bit.iso`
- **Next Mint:** 23 "Alfa" is expected December 2026 on Ubuntu 26.04 LTS — not released yet, so 22.3 is the correct base today. (Mint 22.3 is the last of the 22.x series; the A–Z codename series ended with "Zena".)

## 2. Is this legal? Forking rules (checked against Mint's own forum/blog)

- **Yes — Linux Mint is open source.** All software Mint develops is under the **GPL**; the team explicitly encourages forking and reuse.
- **The one hard rule — rebrand:** the name "Linux Mint" is **trademarked**, and the logo/artwork are **copyrighted**. A derivative MUST:
  - use a **different name** — MxnOS already does this;
  - make its **own logo and artwork** (no Mint logo in splash screens, boot menus, or default wallpaper);
  - remove Mint branding packages (`mint-artwork-*`, `grub2-theme-mint`, `mint-backgrounds-*`, etc.);
  - edit `/etc` identity files (`lsb-release`, `issue`, `issue.net`, `motd`, `os-release`) to say MxnOS;
  - not claim to be Linux Mint or use Mint support channels for MxnOS problems.
- **Changed Mint tools:** if we modify a Mint-developed program, rename that program/package too (so nobody mistakes our build for an official Mint release).
- Unmodified official ISOs can be redistributed freely; modified ones cannot keep the Mint name. That is the whole rule — follow it and the fork is clean.

## 3. Tools compared — how to remaster a Mint ISO

| Tool | What it is | Good for | Limits | Verdict |
|---|---|---|---|---|
| **Manual chroot remaster** (unsquashfs → chroot → mksquashfs → xorriso) | The classic process: unpack the ISO's `filesystem.squashfs`, change things inside a chroot, repack, rebuild the ISO. All CLI, fully scriptable. | Full control, reproducible, works headless on a server/VM, teaches the real process. | Command-line only; you must know the steps (this plan + scripts cover them). | ✅ **CHOSEN for v1** — it is the only option that runs on this VM (no desktop here) and it is exactly what Cubic does under the hood. |
| **Cubic** (Custom Ubuntu ISO Creator) | GUI tool (PPA `cubic-wizard/release`). Same chroot process behind a graphical wizard: project dir → pick ISO → chroot terminal → Kernel/Preseed/Boot tabs → build ISO, with a built-in QEMU test button. | Easiest on a desktop; good for a beginner. | Needs a graphical desktop (GTK). Cannot run headless on this VM. EFI ISO output needs an EFI host. | ⏳ **Laptop option** — if Manjot runs it inside a Mint live session/VM on his Windows laptop. Same result as the scripts; just a GUI around it. |
| **live-build** (Debian's tool) | Config-driven: package lists + hooks → builds a live ISO from scratch. | Reproducible "build from config" style; used by Debian derivatives. | Complex; Mint's own build scripts are **not public**, so there is no official Mint live-build config to start from — you'd be rebuilding Mint's choices by hand. Overkill for v1. | ❌ Not for v1. Revisit only if we ever build from packages instead of remastering. |
| **mintConstructor** | Mint's own old remastering tool. | Was the official way years ago. | Unmaintained/dead; the Mint team no longer publishes it or its workflow. | ❌ Do not use. |
| **Mint's own ISO build scripts** | How the Mint team builds official ISOs. | Would be the "true" way. | **Not published** (confirmed on Mint forums: no public repo, no build logs). Cannot use what doesn't exist. | ❌ Unavailable. |

**Bottom line:** v1 = manual chroot remaster, driven by the scripts in `scripts/`. Cubic does the same steps with a GUI and is the fallback on a desktop machine.

## 4. What "modify the kernel" means for a distro (honest version)

There are three levels, and they are very different jobs:

1. **Keep Mint's kernel, customise around it (v1 — what we do).** The stock kernel 6.14 stays untouched. We change the name, artwork, default apps, default settings, and add/remove packages. The kernel is still "Mint's kernel" — and that is fine: Ubuntu, Pop!_OS, Zorin and dozens of real distros all ship a mostly-stock Ubuntu kernel at first. This is what "based on Linux Mint" actually means in v1.
2. **Kernel config changes (v2).** Rebuild the same 6.14 kernel with a different `.config`: turn drivers on/off, change the scheduler/preemption, enable/disable features (e.g. a low-latency or performance profile). This is a real, demonstrable change: you can show the config diff and the new kernel version string. Needs a kernel build (~30–60 min on a laptop, more in a VM) and a test boot in QEMU.
3. **Kernel patches / custom code (later).** Apply or write patches (a new driver, a scheduler tweak, a new syscall). This is the deepest level and the slowest. It only makes sense after v1 and v2 are solid — and it is where the KIRO learning track (writing kernel code by hand) starts to connect with the Mint track.

**What v1 does NOT do:** it does not write a kernel, does not patch the kernel, and does not touch the KIRO from-scratch kernel. Anyone who says "we modified the kernel" for v1 is overselling — v1 modifies the *distribution*, and the kernel work comes in v2.

## 5. Feasibility verdict — measured on this VM (2026-11-28)

| Check | Result |
|---|---|
| Download speed, fast CDN (Cloudflare, 10 MB) | 3.7 MB/s |
| Download speed, **real Mint mirror** (Calgary, first 50 MB of the ISO) | **16.2 MB/s (~130 Mbps)** |
| Full ISO (3.09 GB) at that speed | **~3–4 minutes** |
| Disk space free | 95 GB (ISO needs ~3 GB + ~10–15 GB working space) |
| `xorriso` (ISO rebuild) | installed |
| `qemu-system-x86_64` (test boot) | installed |
| `squashfs-tools` (unsquashfs/mksquashfs) | NOT installed → install with `sudo apt install squashfs-tools` |
| `debootstrap`, `chroot` | present |
| Desktop for Cubic | none (headless VM) → Cubic cannot run here |

**Verdict: BUILD HERE.** The old "~30 KB/s" crawl was for Twitch/YouTube VODs, not Mint mirrors — the mirror is fast. The full ISO is being downloaded to this folder right now and will be checksum-verified. Remastering (chroot path) and QEMU test boots all happen on this VM. The Windows laptop is only needed later, to write the finished ISO to a USB stick and boot it on real hardware.

## 6. What MxnOS v1 (Mint-based) contains

- **Base:** Linux Mint 22.3 Cinnamon, kernel 6.14, Ubuntu 24.04.3 LTS, updates until April 2029.
- **Identity (all Mint branding replaced):**
  - OS name `MxnOS` everywhere: `/etc/lsb-release`, `/etc/os-release`, `/etc/issue`, `/etc/issue.net`, `/etc/motd`, GRUB menu entry, installer strings.
  - Own wallpaper, boot splash and login background (to be made — see `files/branding/README.md`; no Mint artwork shipped).
  - Own GRUB theme (replaces `grub2-theme-mint`).
  - Version: `MxnOS v0.1 (based on Linux Mint 22.3 "Zena")`.
- **Default apps (v1 list in `files/packages.txt`):** stock Mint apps, plus dev tools a student actually uses — `git`, `gcc`, `python3`, `code` (VS Code) if it installs cleanly, `qemu-system-x86` for testing the KIRO kernel. LibreOffice/Firefox stay (removing them saves little and hurts usability).
- **Removed:** Mint artwork/background/theme packages, and any Mint-branded splash.
- **What stays stock:** the installer (Mint's Ubiquity-based installer, rebranded strings only), Update Manager, Software Manager, Timeshift, the Cinnamon desktop itself.
- **Kernel:** stock Mint 6.14 in v1 (see §4). Kernel config work is v2.
- **NOT in v1:** Windows apps (no Wine preinstalled as a "hybrid" claim — Wine may be offered as an optional install later, honestly labelled as a translation layer, not native); no custom kernel patches; no KIRO kernel code in the ISO.

## 7. Build steps (what actually happens)

```
1. scripts/01-download-verify.sh   download ISO + sha256sum.txt, verify hash (+ GPG optional)
2. scripts/02-extract.sh           mount/extract ISO, unsquashfs filesystem.squashfs -> edit/
3. scripts/03-customize.sh         run INSIDE the chroot: branding, packages, settings
4. scripts/04-repack.sh            mksquashfs new filesystem, rebuild ISO with xorriso
5. qemu-system-x86_64 -cdrom mxnos-v0.1.iso -m 2048 -boot d
                                   boot the new ISO, check the MxnOS name on screen,
                                   install to a virtual disk to prove the installer works
```

Each script prints what it is doing and stops on error (`set -euo pipefail`).
Working space needed: ~15 GB. All work happens under `~/workspace/mxnos-mint/work/` (git-ignored, not committed).

## 8. Interview one-liner

> "MxnOS is my own Linux distribution, based on Linux Mint 22.3 on Ubuntu 24.04 LTS with kernel 6.14. I remastered the live ISO — unpacked the SquashFS filesystem, rebranded it, changed the default packages and settings, rebuilt the ISO and tested it in QEMU. Mint is GPL open source, so forking it is legal as long as I use my own name and artwork, which I did. Separately, I also wrote a tiny kernel from scratch in my own language KIRO — that is my learning track; the Mint-based MxnOS is the usable OS."

## 9. Next concrete steps

1. ✅ ISO download + checksum DONE 2026-11-28 08:48 IST: 3,091,660,800 bytes in 19.4 min (~2.65 MB/s, HTTP 200), sha256 `a081ab20…` verified matching the official value.
2. Install `squashfs-tools` (`sudo apt install squashfs-tools`).
3. Run `scripts/02-extract.sh` (needs sudo for mount/chroot).
4. Fill in branding assets (wallpaper/splash/logo — needs Manjot's pick or a generated image).
5. Run the customize + repack scripts, boot in QEMU, screenshot the MxnOS desktop.
6. Decide GitHub: a repo for the remaster scripts/configs (NOT the 3 GB ISO — GitHub can't host that; the ISO goes to a file host or stays local).

## 10. Android + Linux hybrid — the real picture (added 2026-11-28)

### 10.1 The key fact: there are not two kernels to mix

- Android runs on a **Linux kernel**. Google's "Android Common Kernel" is a Linux kernel plus Android patches (the binder IPC driver, ashmem, wakelocks and friends). Modern Android uses the Generic Kernel Image (GKI): one Google-maintained kernel, vendor code as loadable modules.
- So "mixing the Android kernel with the Linux kernel" is a category error — it is the same kernel family. The hybrid is **ONE Linux kernel running TWO userspaces side by side**: the Linux desktop (Cinnamon + Linux apps) and the Android system (apps + the ART runtime) in a container. That is exactly what Waydroid and ChromeOS do.

### 10.2 Android is open source — with honest caveats

- **AOSP** (Android Open Source Project): public source. Most userspace is under the **Apache License 2.0**; the Linux kernel underneath is **GPLv2** (vendors must publish their kernel changes). Google leads the project and writes most of the code.
- **NOT in AOSP: Google Mobile Services** — Play Store, Play Services, Gmail, Maps, Chrome. Those are proprietary, licensed separately, and need Google certification. A pure AOSP build boots into a recognisably Android-shaped but oddly empty device, and many apps depend on Play Services and break without it. The "Android" trademark and the compatibility program also belong to Google.
- Since 2025 Google develops mostly in private branches and publishes source in periodic drops.
- **AOSP source is huge:** ~1,000 Git repos managed by the `repo` tool. A full sync is ~100+ GB; a full build needs ~400 GB of disk and ~64 GB of RAM. **Not fetchable on this VM** (95 GB free, 7.7 GB RAM) — and not needed: Waydroid ships a prebuilt Android image, so we never download AOSP.

### 10.3 Real paths compared (checked Nov 2026)

| Path | What it is | Android version | Status | Fits MxnOS? |
|---|---|---|---|---|
| **Waydroid** | Android in an LXC container, sharing the host Linux kernel. Near-native speed, no VM. | 13 (LineageOS 20); release 1.6.3, May 2026 | Active | ✅ **YES — the pick.** Installs as packages on Mint. |
| **Android-x86** | Android ported to PC hardware, boots as its own OS. | 9 Pie (last stable 9.0-r2, March 2020) | Dormant since ~2022 | ❌ Old, past security support. No. |
| **Bliss OS** | Desktop Android based on Android-x86. | 16.9 = Android 13 | Public images **PAUSED since Aug 2026** ("lockdown" rebuild); archives only | ⏳ Wait for relaunch; not a base today. |
| **FydeOS** | ChromiumOS fork; runs web + Android + Linux apps. | v22 (Jan 2026) | Active | Reference only — different base (ChromiumOS, not Mint). Study it, don't base on it. |
| **ChromeOS** | Google's own: one Linux kernel, Android in a container/VM (ARCVM), Linux apps in a Debian container (Crostini). | current | Active, Google-only | Reference design — the model Waydroid imitates. |
| **Windows Subsystem for Android** | Microsoft's Android-on-Windows. | — | **ENDED March 2025** | Dead. Confirms containers, not kernel-mixing, is how the industry does it. |

### 10.4 Waydroid on Mint — requirements and the Cinnamon problem

- **Kernel:** needs `binder` plus `ashmem` or `memfd`. Check with `grep -i -e android -e memfd -e ashmem "/boot/config-$(uname -r)"`. The `binder_linux` module usually auto-loads; otherwise `sudo modprobe binder_linux` (and persist it in `/etc/modules-load.d/binder.conf`).
- **Display: Waydroid is a Wayland app.** Mint's Cinnamon runs on X11 by default (Cinnamon 6.6's Wayland support is still maturing). Two workarounds: (a) run a **nested Wayland compositor (weston)** inside the X11 session — `sudo apt install weston`, then `weston --socket=mysocket` and run Waydroid inside that window; (b) use a Wayland session if one is offered at login.
- **Install on Mint 22.3 (Ubuntu 24.04 base):** Waydroid is NOT in Ubuntu 24.04's own archive. Add Waydroid's repo: `curl -s https://repo.waydro.id | sudo bash`, then `sudo apt install waydroid`. Use the **Ubuntu base codename (noble)**, not the Mint codename.
- **Then:** `sudo waydroid init` (downloads the ~1 GB Android image), `sudo systemctl enable --now waydroid-container`, `waydroid session start`.
- **ARM apps:** most Android apps are Java/Kotlin and run on any CPU. ARM-only native games need translation (libhoudini/libndk) and may lag or crash. Intel/AMD GPUs with Mesa work; NVIDIA proprietary drivers can black-screen.
- **Google apps:** `waydroid init -s GAPPS` installs a community GAPPS image — it is NOT official Google, and Play Services on uncertified devices can be flaky (some apps refuse to run). Honest default: **VANILLA first** (no Google apps), F-Droid/Aurora Store for apps; GAPPS only if a specific app needs it.

### 10.5 What this means for MxnOS v1

- **v1 does NOT ship Waydroid preinstalled** — the Android image is ~1 GB and it needs the binder modules plus the Wayland workaround. Instead, v1 ships `scripts/05-waydroid-setup.sh`, run after installing MxnOS on real hardware: it checks the kernel, installs Waydroid + weston, and initialises the image. That keeps the ISO small and the choice in the user's hands.
- The v2 kernel-config work (§4) can enable the Android options (e.g. `CONFIG_ANDROID_BINDER_IPC`) explicitly in the MxnOS kernel config — that IS a real, demonstrable kernel change for the hybrid story.
- **Interview line:** "Android runs on a Linux kernel, so there is nothing to mix — I run Android apps in a Waydroid container that shares the same kernel as the Linux desktop. One kernel, two userspaces."

### 10.6 What we do NOT do here

- No AOSP download (too big for this VM; not needed).
- No Bliss/Android-x86 ISO (stale / paused).
- No Waydroid install on this VM (headless, no Wayland/desktop, no systemd session here) — the setup script is for real hardware after MxnOS is installed.

**Sources:** source.android.com (AOSP); waydro.id docs; github.com/Emerald-dev0/waydroid-linux; androidhire.com (Waydroid 1.6.3 / Android 13, Nov 2026); pbxscience.com, xtendedview.com, pcnmobile.com (Bliss OS paused Aug 2026; Android-x86 dormant).

## Sources

- https://linuxmint.com/download.php (official download page, 22.3)
- https://mirror.cpsc.ucalgary.ca/mirror/linuxmint.com/releases/stable/22.3/ (mirror listing: ISO size 3,091,660,800 bytes, sha256sum.txt)
- https://www.theregister.com/software/2026/01/16/linux-mint-team-officially-releases-223-zena/ (22.3 release: Ubuntu 24.04.3, kernel 6.14, Cinnamon 6.6)
- https://forums.linuxmint.com/viewtopic.php?t=265504 (forking rules, from the Mint team)
- https://blog.linuxmint.com/?p=209 (branding rules for derivatives)
- https://itsfoss.com/create-custom-linux-mint-iso/ (Cubic walkthrough on Mint)
- https://en.wikipedia.org/wiki/Software_remastering (remastering process; mintConstructor note)
