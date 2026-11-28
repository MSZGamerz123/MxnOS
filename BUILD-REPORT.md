# MxnOS v0.1 — build report (2026-11-28)

Base: Linux Mint 22.3 "Zena" (Cinnamon 6.6.4, Ubuntu 24.04.3 LTS, kernel 6.14).
Source ISO SHA-256 verified against official: a081ab202cfda17f6924128dbd2de8b63518ac0531bcfe3f1a1b88097c459bd4.

## What was built
- ISO: `mxnos-v0.1.iso` — 3,459,317,760 bytes
  SHA-256: 1bca67e42c8ad7d35e5da210c7abff5568dbd54181f87497b94bd3fc9439c8b9
- Branding: MxnOS v0.1 (navy + gold, golden-brain art), hostname `mxnos`,
  live user `mint`, GRUB menu "Welcome to MxnOS v0.1", `.disk/info`
  "MxnOS v0.1 \"Zena\" - Release amd64", patched initrd (MxnOS Plymouth theme),
  filesystem.manifest regenerated (2,052 packages).
- Build: manual chroot remaster, `scripts/01-download-verify.sh` … `05-waydroid-setup.sh`,
  repack `scripts/04-repack.sh` (mksquashfs gzip, 2 procs, 1G mem) + xorriso.
  Repack exit 0, 2026-11-28 10:20 IST. Volume id "MxnOS v0.1".

## Boot verification (QEMU 8.2.2, headless, -m 1536, -smp 2)
- GRUB menu boots and shows MxnOS branding — proof/grub-mxnos-v0.1.png
- Live system boots from the ISO: casper finds disc label
  "MxnOS v0.1 _Zena_ - Release amd64"; systemd reaches late-stage services
  (ubiquity installer, NetworkManager, polkit, upower) — proof/boot-systemd-420s.png
- Text login reached: "MxnOS v0.1 (based on Linux Mint 22.3 Zena) mxnos tty2",
  login prompt for user `mint` — proof/live-login-tty2.png

## Known issue (open, not yet diagnosed)
- The graphical desktop (LightDM/Cinnamon on VT7) never appeared in QEMU
  after 600 s — screen stays black. Text login works. Not yet determined
  whether this is a QEMU std-VGA artifact or a real defect (e.g. the edited
  slick-greeter.conf breaking LightDM). Needs one interactive boot: log in on
  tty2 (live user `mint`, empty password) and check `systemctl status lightdm`.
- One non-fatal boot error seen: systemd-networkd-wait-online failed (no network
  in QEMU) — expected. Cosmetic "No such file or directory" lines from
  update-notifier/apt-check during live boot.

## Build notes
- Two agents repacked the same output file concurrently on 2026-11-28 ~09:47;
  the collision corrupted the first gzip run ("gzip uncompress failed", error -3)
  and left the second writing to a deleted inode. Both were stopped; a single
  detached repack (work/run-repack-detached.sh) then finished cleanly.
- A cell restart ~09:29 wiped /usr/bin/mksquashfs, xorriso, qemu-system-x86_64;
  restored from /var/cache/apt/archives via dpkg -i. QEMU 8.2.2 verified working.
- Do NOT push MxnOS to GitHub (user declined once; needs his explicit say-so).
