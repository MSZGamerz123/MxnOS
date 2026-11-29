# MxnOS v0.1 — build report (2026-11-28)

Base: Linux Mint 22.3 "Zena" (Cinnamon 6.6.4, Ubuntu 24.04.3 LTS, kernel 6.14).
Source ISO SHA-256 verified against official: a081ab202cfda17f6924128dbd2de8b63518ac0531bcfe3f1a1b88097c459bd4.

## What was built
- ISO: `mxnos-v0.1.iso` — 3,459,317,760 bytes
  SHA-256: 1bca67e42c8ad7d35e5da210c7abff5568dbd54181f87497b94bd3fc9439c8b9
- Branding: MxnOS v0.1 (navy + gold, golden-brain art), hostname `mxnos`,
  live user `mxnos` (corrected 2026-11-28 ~11:00 IST — the GRUB cmdline reads
  `username=mxnos hostname=mxnos`, and the console login + PAM log confirm it;
  earlier notes saying `mint` were wrong), GRUB menu "Welcome to MxnOS v0.1",
  `.disk/info` "MxnOS v0.1 \"Zena\" - Release amd64", patched initrd
  (MxnOS Plymouth theme), filesystem.manifest regenerated (2,052 packages).
- Build: manual chroot remaster, `scripts/01-download-verify.sh` … `05-waydroid-setup.sh`,
  repack `scripts/04-repack.sh` (mksquashfs gzip, 2 procs, 1G mem) + xorriso.
  Repack exit 0, 2026-11-28 10:20 IST. Volume id "MxnOS v0.1".

## Boot verification (QEMU 8.2.2, headless, -m 1536, -smp 2)
- GRUB menu boots and shows MxnOS branding — proof/grub-mxnos-v0.1.png
- Live system boots from the ISO: casper finds disc label
  "MxnOS v0.1 _Zena_ - Release amd64"; systemd reaches late-stage services
  (ubiquity installer, NetworkManager, polkit, upower) — proof/boot-systemd-420s.png
- Text login reached: "MxnOS v0.1 (based on Linux Mint 22.3 Zena) mxnos tty2",
  login prompt for user `mxnos` — proof/live-login-tty2.png
- **Display stack proven running (QEMU pid 66479, -m 2048, 2026-11-28 ~11:02–11:05 IST):**
  `systemctl status lightdm` shows `active (running)`; Xorg is up on `:0` / vt7
  (`/usr/lib/xorg/Xorg -core :0 -seat seat0 … vt7 -novtswitch`); autologin opened a
  session — PAM log: "session opened for user mxnos (uid=1000)"; `cinnamon-session-binary`
  and `cinnamon-launcher` are both alive — proof/02-vt2-lightdm-running.png

## Known issue — DIAGNOSED 2026-11-28 ~11:05 IST (desktop still black)
- The graphical desktop (Cinnamon on VT7) never appears — screen stays pure black
  even 9 minutes after the session started (five boots, same result) —
  proof/03-vt7-black-desktop.png. X itself is alive (a cursor shows on the black
  screen); the display manager, Xorg and autologin all work.
- **Root cause, from the session's own log `~/.xsession-errors`**
  (proof/04-xsession-errors.png): the Cinnamon session **aborts**. Every component
  it starts — the settings daemon (power, background, keyboard, clipboard, colour,
  xsettings, media-keys, automount, wacom, housekeeping), the accessibility bus,
  and finally `cinnamon.desktop` itself — **fails to register before its
  ~100-second timeout**, and the session ends with:
  `CRITICAL: Unable to start session: A program required by the session failed
  to start. App ID: 'cinnamon.desktop'`. No `cinnamon` or `muffin` process ever
  runs; only the session binary and the launcher stay alive. That is why the
  screen is black: the desktop shell never starts.
- **Most likely reasons (not yet proven):** (1) the session D-Bus never answers —
  every failing component registers on it, so all timing out together fits a dead
  bus (early boot also showed `/dev/null: Permission denied` errors; the squashfs
  lost its `/dev` device nodes during extraction because this VM blocks `mknod`,
  so a daemon needing `/dev/null` at startup can fail); (2) the VM is simply too
  slow — boots take 10+ min on 1.5 shared CPUs, so nothing finishes registering
  inside the fixed 100 s window. The stock-Mint control boot (same QEMU config)
  has not been run yet — it would separate (1) from (2).
- The earlier slick-greeter.conf suspicion is now unlikely: LightDM and Xorg run
  fine, and the failure is inside the Cinnamon session, after autologin.
- Installer-to-disk test NOT done (needs a working desktop first).
- One non-fatal boot error seen: systemd-networkd-wait-online failed (no network
  in QEMU) — expected. Cosmetic "No such file or directory" lines from
  update-notifier/apt-check during live boot.

## Diagnosis update 2026-11-28 ~11:05–11:32 UTC (interactive, QEMU std VGA)
- Live user is `mxnos` (GRUB `username=mxnos`); login with empty password
  works; custom /etc/motd prints. Earlier "Login incorrect" was the wrong
  username `mint`.
- LightDM `active (running)`, Xorg up on `:0`/vt7, autologin opened the
  mxnos session. X took 33 s to signal ready — very slow.
- First session attempt FAILED: `~/.xsession-errors` shows all autostart
  components timing out at ~t+99–100 s, `cinnamon.desktop` at t+131.5 s,
  `CRITICAL: Unable to start session`. No `cinnamon`/`muffin` ever ran.
- Second attempt (same boot, `sudo systemctl restart lightdm`, warm
  system) did NOT fail: session binary alive 5+ min, nemo-desktop
  started, VT7 painted solid MxnOS navy — but no shell/panel after 4 min.
  Host reboot ~11:16 UTC killed the VM before the outcome was known.
- `/dev` hypothesis CHECKED and largely ruled out: the squashfs
  `work/edit/dev/` indeed has no device nodes (only fd/pts/shm symlinks),
  BUT the running guest's /dev demonstrably works — the whole interactive
  session (systemctl, sudo, ps, dbus-update-activation-environment) ran
  fine, and the session bus address was set without errors. devtmpfs
  populates /dev at boot; the empty squashfs /dev is not the cause.
  The mass timeout is consistent with CPU starvation (TCG, no KVM).
- Second boot (virtio-vga, 11:20 UTC): display dead from the start — no
  GRUB, no console, pure black for 11.5 min. virtio-gpu display does not
  work in this QEMU config; inconclusive for the desktop question.
- Third boot (std VGA, 11:32 UTC) in progress with a long session window
  to see if the desktop eventually paints.
- LIVE VERIFICATION 11:41–11:45 UTC (third boot, tty2 as mxnos) — hypothesis
  (1) REFUTED: `/dev/null`, `/dev/zero`, `/dev/urandom` all exist as proper
  char devices (crw-rw-rw-, created at boot 11:37 by devtmpfs); the
  session D-Bus is `active (running)` since 11:41:36 and is actively
  activating services (gvfs-daemon, IBus portal OK); `/run/user/1000/bus`
  exists. The empty /dev in the squashfs is irrelevant — devtmpfs
  populates it. The mass-timeout is NOT a dead bus or broken /dev.
  Session on this boot: cinnamon-session-binary (1733) +
  cinnamon-launcher (2188) alive ~4 min in, still no cinnamon/muffin shell.
- Stock-Mint control boot (pristine ISO, SHA-256 verified) started 11:46
  UTC in the same QEMU config — result pending.
- **CONTROL RESULT — DECISIVE (12:02 UTC): stock Mint fails IDENTICALLY.**
  Stock 22.3 (untouched) in the same QEMU: Plymouth splash shows, login
  reached ~15 min (slower than MxnOS ~8 min), VT7 pure black,
  cinnamon-session-binary (1808) + cinnamon-launcher (2133) alive, NO
  cinnamon/muffin shell, `.xsession-errors` shows a 150 s screensaver
  timeout + xapp-sn-watcher D-Bus CRITICALs, nemo-desktop starting late
  (12:01:42). Same failure mode, same symptoms. **Root cause: the VM is
  too slow (TCG, no KVM, 1.5 shared CPUs, llvmpipe) for Cinnamon's fixed
  ~100 s component-registration window — NOT a defect in our remaster.**
  Our ISO behaves identically to stock Mint. No rebuild needed; the real
  proof needs a faster machine (KVM or real hardware). MxnOS Plymouth
  splash still never observed (text console instead) — cosmetic only.
- Host reboot ~11:16 UTC also wiped QEMU tools again; restored from
  /var/cache/apt/archives (qemu-system-x86 + lib deps + seabios; had to
  symlink bios-256k.bin and vgabios-*.bin into /usr/share/qemu/).

## Build notes
- Two agents repacked the same output file concurrently on 2026-11-28 ~09:47;
  the collision corrupted the first gzip run ("gzip uncompress failed", error -3)
  and left the second writing to a deleted inode. Both were stopped; a single
  detached repack (work/run-repack-detached.sh) then finished cleanly.
- A cell restart ~09:29 wiped /usr/bin/mksquashfs, xorriso, qemu-system-x86_64;
  restored from /var/cache/apt/archives via dpkg -i. QEMU 8.2.2 verified working.
- Do NOT push MxnOS to GitHub (user declined once; needs his explicit say-so).

## Reproduce the boot
```bash
cd ~/workspace/mxnos-mint
qemu-system-x86_64 -cdrom mxnos-v0.1.iso -m 2048 -boot d \
  -display none \
  -monitor unix:work/qemu-monitor.sock,server,nowait \
  -serial file:work/qemu-serial.log
# screenshot: python3 work/shot.py work/shot.ppm
# VT switch via the monitor socket (sendkey ctrl-alt-f2 / ctrl-alt-f7);
# log in on VT2 as user "mxnos", empty password.
```
Expect GRUB in ~10 s, a text login prompt after ~7–10 min on this VM, then
LightDM + autologin. VT7 is currently black — that is the bug above, not a
slow screenshot.

## Next steps
1. From the VT2 login, check `ls -la /dev/null`, `systemctl --user status dbus`,
   and whether the session bus answers; check `/var/log/Xorg.0.log`.
2. Control test: boot the stock Mint ISO in the same QEMU config. If its desktop
   also goes black, the VM is too slow and the fix is a faster test machine.
3. Fix, rebuild with `04-repack.sh`, retest until the desktop draws; then install
   to a virtual disk.

## Known blemishes (v1.1)
- The 82 MB backup of the original Mint initrd (`work/iso/casper/initrd.lz.orig-mint`)
  was baked into the ISO — dead weight, harmless for booting, remove before re-packing.
- Non-English installer slides still say "Linux Mint"; slideshow screenshots still
  show the Mint desktop. Old Mint Plymouth themes and Mint tools (mintupdate,
  mintsources, mintstick) are still installed, unused. The graphical Plymouth
  splash was never observed (boot shows the text console). Waydroid setup script
  not written yet. VS Code not installed (needs Microsoft's apt repo — a deliberate
  manual step, not done silently).

## Interview one-liner
> "MxnOS v0.1 is a Linux Mint 22.3 remaster I built with my own branding — navy
> and gold with a golden-brain logo, own GRUB theme, Plymouth boot splash and
> installer text, plus dev tools preinstalled. It boots to a login and the display
> manager works; I'm currently debugging why the Cinnamon session times out on the
> session bus and leaves a black screen."

## v0.2 — Windows 11-style restyle — STOPPED 2026-11-28 ~20:43 IST (execution-risk flag, not a build failure)

User picked Windows 11 style (20:42 IST). Work started, then stopped on a
system execution-risk flag on the cloned Win11 theme repos. Nothing was
installed into the chroot, nothing was built, and mxnos-v0.1.iso is untouched.

What was done before the stop:
- PLAN.md + BUILD-REPORT.md re-read; v0.1 tree intact at work/edit/ (8.3 GB);
  mxnos-v0.1.iso present (3,459,317,760 bytes); sudo passwordless OK;
  61 GB disk free; ~959 MB RAM available.
- NottDevv/Mint-Cinnamon-Themes scripts/windows11.sh fetched and read:
  upstream GTK theme yeyushengfan258/Win11-gtk-theme, upstream icon theme
  yeyushengfan258/Win11-icon-theme. NottDevv's own install.sh was NOT run.
- Both upstream repos cloned to work/theme-src/ (Win11-gtk-theme @ 49e30de,
  Win11-icon-theme @ a5b460a). Their installers were read (plain viewing only).
- GitHub + raw.githubusercontent.com reachable from the VM (200).

What the flag forbids: running, cloning further, extracting, installing,
building, testing, or copying the flagged theme content, and pointing any
tool at it. The theme install into the chroot, the icon install, the
dconf/panel settings, the wallpaper, the repack, and the QEMU boot test
were therefore NOT done. No v0.2 ISO exists.

Tooling note for the resume: mksquashfs, unsquashfs, xorriso and sassc are
currently missing on the host (wiped by a restart); v0.1 restored them from
/var/cache/apt/archives via dpkg -i, and the same restore is needed before
any repack.

Resume: only after the user says in plain words that processing the Win11
theme repos may go ahead. Then: restore host tools, install the GTK theme
into the chroot with the --tweaks round option and the icon theme, apply
the Cinnamon/GTK/icon/Metacity defaults + centered panel + new wallpaper,
repack to mxnos-v0.2.iso, verify (theme files in the ISO, dconf defaults),
QEMU boot to login. Desktop rendering in this VM remains unverified by
design (VM slowness, proven with v0.1 and stock Mint).

## v0.2 — Windows 11-style restyle — COMPLETED 2026-11-28 ~21:30 IST

User gave the fresh explicit go-ahead at 20:46 IST ("Haan, aage badho —
theme install karo", tapped on the options widget). Build resumed under
that go-ahead only; no new execution-risk flag fired during the resumed run.

### What was installed (chroot)
- Build deps via chroot apt (network OK through the proxy):
  sassc 3.6.1, gtk2-engines-murrine 0.98.2, gnome-themes-extra 3.28.
- GTK theme (yeyushengfan258/Win11-gtk-theme @ 49e30de, GPL-3.0, from
  work/theme-src/, installer read first, never piped to bash):
  `./install.sh -d /usr/share/themes -n Win11 -t default -c light -c dark
  -s standard --tweaks round` → exit 0. Installed
  /usr/share/themes/Win11-round-Light (3.4 MB) and Win11-round-Dark
  (3.4 MB): gtk.css, cinnamon.css, metacity-theme-3.xml (round),
  index.theme present. Gotcha: upstream has NO 'blue' variant ('blue' is
  rejected) — default IS blue, so `-t default` is the correct flag.
- Icon theme (yeyushengfan258/Win11-icon-theme @ a5b460a, GPL-3.0):
  `./install.sh -d /usr/share/icons -n Win11 -t default` → exit 0.
  Installed /usr/share/icons/Win11 (101 MB) and Win11-dark (51 MB),
  35,289 files, icon caches created. Gotcha: the `-b` (bold panel icons)
  flag FAILS — the repo at a5b460a has NO `bold/` directory. NottDevv's
  scripts/windows11.sh uses `-t blue -b` for icons and no `--tweaks round`
  for GTK — both differ from what actually works on the pinned commits.
- Defaults applied + verified: files/branding/90-mxnos.gschema.override
  updated to v0.2 (gtk-theme Win11-round-Light, icon-theme Win11, Cinnamon
  + Metacity theme Win11-round-Light, wallpaper
  file:///usr/share/backgrounds/mxnos/win11-blue.jpg, panel with
  grouped-window-list moved to the CENTER zone for the Win11 centered-
  taskbar look, menu left, tray+clock right) and copied into the tree;
  `glib-compile-schemas` ran OK; read-back via
  `GSETTINGS_BACKEND=memory gsettings get` confirmed all six keys.
- Wallpaper: ORIGINAL Windows-11-style blue-gradient, generated with
  PIL+numpy (generator work/make-win11-wallpaper.py; 1920x1080 JPEG,
  90,907 bytes) at files/branding/win11-blue.jpg +
  work/edit/usr/share/backgrounds/mxnos/win11-blue.jpg. Soft blue
  Bloom-like glow on deep blue, drawn from scratch — NOT Microsoft's
  Bloom artwork or any Microsoft asset.
- v0.1 branding kept intact: identity files, GRUB theme, hostname mxnos,
  user mxnos, golden-brain logo, navy/gold palette.

### Version strings (v0.1 → v0.2)
Bumped in work/iso/boot/grub/grub.cfg (2 menuentries),
work/iso/boot/grub/live-theme/theme.txt (title-text + label),
work/iso/isolinux/live.cfg (menu title + 3 labels), work/iso/.disk/info,
work/edit/usr/share/grub/themes/mxnos/theme.txt,
files/branding/grub-theme/theme.txt, and the identity files
/etc/issue, /etc/issue.net, /etc/os-release (incl. VERSION_ID),
/etc/lsb-release, /etc/motd — sources bumped too in
files/etc-mxnos/etc/ so a from-scratch rebuild produces v0.2 strings.

### Splash fix (found by the first boot test, fixed before release)
The first v0.2 boot test showed the boot menu over a background that
still read "MxnOS v0.1" in large gold serif. Cause: the text is baked
into the isolinux boot splash images work/iso/isolinux/splash.png
(640x480) and splash800x600.png (800x600) — NOT into the GRUB
background.png (which is clean) and NOT into theme.txt (already v0.2).
Fix: work/fix-splash.py — locates the gold title band, refills it with
a per-column vertical gradient sampled from the smooth navy background,
and re-renders "MxnOS v0.2" in DejaVu Serif Bold (35 px on 640x480,
43 px on 800x600), gold #E8B64C, centred exactly where the old title
was. Visually verified: seamless, subtitle ("based on Linux Mint 22.3 ·
Ubuntu 24.04 LTS") untouched. Branded copies saved as
files/branding/splash-640-v0.2.png and splash-800-v0.2.png. The EFI
image (work/iso/boot/grub/efi.img) was checked with strings: it holds no
version strings — it just configfiles the ISO's grub.cfg, so the EFI
path already shows v0.2.

### Repack
scripts/04-repack-v0.2.sh (full run: mksquashfs gzip -processors 2
-mem 1G, manifest, md5sum.txt, xorriso; volume id "MxnOS v0.2").
Two intermediate ISOs were superseded before release and overwritten:
first build SHA-256 5fe0563be335fb3880ced95d466be7bba1b48e1432f0f8129b4a26fc4e24b5a6
(splash still v0.1), splash-only rebuild
bb83e375c8acf3230bf3242636258a208d1dde118ea5825e78cde6205d1a63e3
(login banner still v0.1). Final ISO below is the only v0.2 ISO.

### Final ISO
- Path: ~/workspace/mxnos-mint/mxnos-v0.2.iso
- Size: 3,422,552,064 bytes (1,671,168 sectors)
- SHA-256: 3ed6e899f8efd71a4cc2bb4e8a696147705d8a41d697b20c08e34c79df23c690
- Manifest: 2,054 installed packages. mxnos-v0.1.iso untouched
  (SHA-256 1bca67e42c8ad7d35e5da210c7abff5568dbd54181f87497b94bd3fc9439c8b9).

### Verification (all on the final ISO)
- Contents (unsquashfs extract of the new filesystem.squashfs):
  /usr/share/themes/Win11-round-Light + Win11-round-Dark present with
  gtk.css / cinnamon.css / metacity-theme-3.xml / index.theme;
  /usr/share/icons/Win11 (+ Win11-dark) present with index.theme;
  /usr/share/backgrounds/mxnos/win11-blue.jpg present;
  90-mxnos.gschema.override present with gtk-theme Win11-round-Light,
  icon-theme Win11, picture-uri win11-blue.jpg, enabled-applets with
  grouped-window-list in the center zone; /etc/issue, /etc/issue.net,
  /etc/os-release, /etc/lsb-release, /etc/motd all read "MxnOS v0.2".
- QEMU boot test (QEMU 8.2.2, work/qemu-login-check.py, shots in
  work/qemu-shots-v0.2-v2/): boot menu at 15 s shows "Welcome to
  MxnOS v0.2", entries "Start MxnOS v0.2", and the splash background
  now reads "MxnOS v0.2". At ~496 s the VT2 login prompt is reached:
  "MxnOS v0.2 (based on Linux Mint 22.3 Zena) mxnos tty2" / "mxnos
  login:" — the same bar as v0.1. VT7 at ~507 s is black: the Cinnamon
  session does not render in this VM (same known VM-slowness limit as
  v0.1 and stock Mint — NOT a v0.2 defect). One [FAILED] line in the
  boot log, systemd-networkd-wait-online.service (no network in QEMU),
  harmless and identical to v0.1.
- Host-tooling note: the VM restarted twice during this run and wiped
  the host tools again (mksquashfs/unsquashfs/xorriso, then QEMU +
  ipxe ROMs). All were restored from /var/cache/apt/archives via
  dpkg -i (xorriso needed its dep chain libisofs6t64 → libburn4t64 →
  libisoburn1t64; QEMU needed libfdt1, libslirp0, liburing2, libaio1t64,
  libpmem1, libpmemobj1, libdaxctl1, libndctl6, libusbredirparser1t64,
  libcacard0, libspice-server1, libvirglrenderer1, libiscsi7, libnfs14,
  libbrlapi0.8, libibverbs1, librdmacm1t64, ibverbs-providers,
  libfuse3-3, libnl-3-200, libnl-route-3-200, ipxe-qemu +
  ipxe-qemu-256k-compat-efi-roms — the last one is what QEMU was
  missing: "failed to find romfile efi-e1000.rom"). sassc was NOT
  re-restored on the host after the second wipe — it is only ever
  needed inside the chroot, and the build was already done.
- Chroot-mount quirk (recorded for the next run): `mount --bind /dev`
  FAILS in this VM and `mknod` is blocked, but `mount -t proc` and
  `mount -t devpts` work and bind-mounting individual device FILES
  works once the target files exist. Mounts do NOT persist across exec
  calls — setup + chroot + teardown must happen in one invocation.
  Helpers: work/mount-chroot.sh, work/umount-chroot.sh.

### Honest limit
The Windows 11 look itself (Cinnamon desktop with the Win11 theme,
centered taskbar, rounded windows, blue wallpaper) has NOT been seen —
this VM cannot render the desktop. The theme files, icon files,
wallpaper and defaults are all verified present and correctly
configured inside the ISO; the real look is only visible on USB boot
on real hardware. It will look like Windows 11 but stay Linux
underneath. Next step when the user is home: USB-boot steps for his
laptop. Reproducibility: scripts/customize-inner.sh §4b (theme install
+ both gotchas), scripts/04-repack-v0.2.sh, work/fix-splash.py,
work/make-win11-wallpaper.py, files/etc-mxnos/etc/ (identity sources).

## Interview one-liner (v0.2)
> "MxnOS v0.2 restyles my Mint-based OS to a Windows 11 look: I
> installed the Win11 GTK + icon themes into the image, set the
> Cinnamon defaults (rounded windows, centered taskbar, own blue
> wallpaper), fixed the boot splash and login banner to say v0.2, and
> verified the ISO boots to a login in QEMU — the desktop itself still
> needs real hardware to see, because the VM is too slow to render it."

## v0.3 — FULLY CUSTOM MxnOS theme (Win11 removed) + hexagon logo
Built 2026-11-29. The user decided on 2026-11-29 ~00:38 IST, in chat:
"Full custom abhi se — Win11 theme hatao". That supersedes the
Win11-based v0.3 that was built first in this same session (logo fix
only, Win11 theme kept): that ISO (3,419,209,728 bytes) was renamed to
**mxnos-v0.3-win11-superseded.iso** and set aside — it is NOT v0.3 and
must never be delivered as such. v0.2 remains the delivered
Win11-based build; v0.3 is the custom one.

### What the custom theme is
- **Colors:** navy #0D1526 + gold #E8B64C everywhere; hexagon badge
  logo (#2 pick) as the identity. No golden brain anywhere, no
  Windows-11 styling at all.
- **GTK3 theme, written from scratch** (no third-party theme code):
  `files/branding/mxnos-theme/MxnOS/` — `gtk-3.0/gtk.css` (521 lines,
  braces 93/93 balanced) + identical `gtk-dark.css`; navy windows,
  gold buttons/accents, navy headerbars, gold focus rings, dark
  entries/menus, gold switches/sliders/progressbars, navy sidebar.
  `gtk-2.0/gtkrc` is a minimal navy/gold fallback.
- **Cinnamon shell theme:** `cinnamon/cinnamon.css` (braces 87/87
  balanced) — 34 px panel in navy #0A1120 with a gold underline on
  the active window, navy menu, gold-bordered notifications, navy
  OSD/run dialogs/calendar, gold sliders/toggles.
- **Metacity window borders:** `metacity-1/metacity-theme-1.xml` —
  navy titlebar, gold title-text accent, gold button hover, rounded
  8 px top corners. Caught and fixed before release: the first
  version had a duplicate-attribute bug (6 rectangles carried both
  `width="width - 10"` and `width="2"`; metacity has no stroke-width
  attribute — the stray `width="2"` was removed). XML now parses.
- **Icon theme:** `files/branding/mxnos-icons/MxnOS/` — 19 SVGs,
  all XML-valid, generated by `work/make-mxnos-icons.py` and
  visually verified from a rendered sheet: navy folders with a gold
  top edge, hexagon badge + white M (menu / start-here /
  distributor-logo), gold ">_" terminal, navy hard-disk.
  `index.theme` inherits **Mint-Y-Navy** (stock Mint navy base) —
  the Win11 icons are NOT shipped.
- **Panel layout:** grouped window list in the CENTER zone, menu
  left, systray + clock right (same layout as v0.2, now in navy/gold).
- **Defaults:** `files/branding/90-mxnos.gschema.override`
  rewritten — theme/gtk/icon all `MxnOS`, window-manager theme
  `MxnOS`, wallpaper `mxnos-blue.jpg`, navy/gold background colors;
  compiled with `glib-compile-schemas` inside the chroot.
  `files/branding/slick-greeter.conf` now says
  `theme-name=MxnOS`, `icon-theme-name=MxnOS` (login screen uses
  the custom theme + hexagon login background).
- **Wallpaper renamed:** `win11-blue.jpg` → `mxnos-blue.jpg`
  (same file, md5 16580dd80b956d3761b4728ea7150fb6 — the image
  itself was already our own blue gradient + hexagon badge; only
  the name was Win11).

### Win11 removal (from the chroot `work/edit/`)
- Deleted `usr/share/themes/Win11-round-Light` (3.4 MB),
  `Win11-round-Dark` (3.4 MB), `usr/share/icons/Win11` (101 MB),
  `usr/share/icons/Win11-dark` (51 MB). The theme sources in
  `work/theme-src/` (Win11-gtk-theme, Win11-icon-theme) are build
  inputs outside the ISO tree and were left in place, not shipped.
- mksquashfs file count fell from 374,985 (Win11 build) to
  **357,064** — the ~18,000 removed files are the Win11 icons.

### Logo fixes (carried over from the original v0.3 brief)
Hexagon badge on the GRUB background (badge centered + "MxnOS v0.3"
gold serif, faint circuit lines), boot splash images
(`isolinux/splash.png` 640x480 + `splash800x600.png`, badge +
"MxnOS v0.3" + "based on Linux Mint 22.3 · Ubuntu 24.04 LTS"),
login background, desktop wallpaper, `logo.png` (all four copies).
Plymouth: 36 hexagon pulse frames + bgrt-fallback + throbber in the
initrd (80,412,480 bytes, unchanged since its verification — the
initrd was NOT rebuilt for the custom theme). Version strings are
0.3 everywhere (os-release incl. VERSION_ID, lsb-release, issue,
issue.net, motd, GRUB menu, isolinux, `.disk/info`).

### The ISO
- **mxnos-v0.3.iso — 3,412,525,056 bytes**
- **SHA-256: 8681f1a7cf0f778ddae0ef9025dddfadee5388bac34d29d396168b42928f69d2**
- 1,666,272 sectors; squashfs 2,740.79 MB (357,064 files);
  manifest 2,054 installed packages.
- v0.1 untouched (SHA-256 1bca67e4…), v0.2 untouched
  (SHA-256 3ed6e899…). Repack log: `work/repack-v0.3-custom.log`
  (script `scripts/04-repack-v0.3.sh`, single detached run).

### Verification (unsquashfs extract of the new ISO)
- No `Win11-round-*` / `Win11*` theme or icon dirs anywhere.
- MxnOS theme present (6 files) + MxnOS icons present (20 files).
- Version strings 0.3 in os-release / lsb-release / issue /
  issue.net / motd ("Welcome to MxnOS v0.3").
- Defaults point at MxnOS (theme/gtk/icon) and slick-greeter at
  MxnOS; zero "win11" matches in the override or greeter config;
  the compiled `gschemas.compiled` contains `MxnOS` and the
  `mxnos-blue.jpg` URI and no Win11 strings.
- Wallpaper md5 in the ISO matches the hexagon source; GRUB
  background + splash read visually (hexagon badge, "MxnOS v0.3",
  no brain); `logo.png` md5 matches the hexagon source.
- The only "brain" hits in the whole ISO are unrelated stock
  packages (musicbrainz libs, brainpop extractor, listenbrainz) —
  no MxnOS brain branding file remains.
- The temporary extract (`work/verify-v0.3/`, 8.2 GB) was deleted
  after verification; it is reproducible from the ISO with
  unsquashfs.

### Boot check (QEMU, `work/qemu-login-check-v0.3.py`)
- **GRUB menu, 15 s** (`work/qemu-shots-v0.3/01-menu.png`): gold
  hexagon badge + white M centered on navy, "Welcome to MxnOS
  v0.3", "Start MxnOS v0.3" highlighted. No brain. ✓
- **VT2 login prompt, 496 s** (`02-vt2-login.png`): banner reads
  "MxnOS v0.3 (based on Linux Mint 22.3 Zena) mxnos tty2",
  "mxnos login:". ✓
- **VT7, 507 s** (`03-vt7-510s.png`): black, as in v0.1/v0.2.
- **VT7, 1403 s** (`04-vt7-1400s.png`): **the Cinnamon desktop
  RENDERED — the first time ever in this VM.** Navy desktop,
  "Install MxnOS v0.3" icon top-left, mouse cursor, bottom panel
  with centered icons (Firefox, terminal), system tray + clock
  showing 20:03. The live session started (autologin) — it just
  took ~23 minutes in this slow VM.
- Serial log stayed empty (the live ISO does not write to the
  serial console).

### What works / what does not
- WORKS: ISO boots; GRUB shows the hexagon (no brain); login
  banner says v0.3; live session starts; the Cinnamon desktop
  renders in this VM for the first time; panel, desktop icon and
  clock are visible.
- NOT CONFIRMED: the custom wallpaper (blue gradient + hexagon
  badge) was NOT visible in the 1403 s frame — the background is
  plain dark navy. The menu-button hexagon icon and the navy/gold
  theme details (gold panel underline, window borders) could not
  be confirmed from that one frame either. The wallpaper setting
  and file are both verified correct inside the ISO (compiled
  schemas carry the URI, file present, md5 matches), so the most
  likely explanation is timing — the shot caught the session
  seconds after it started — but that is NOT proven. The full
  custom look still needs a real-hardware USB boot to see properly.
- NOT CHANGED: the desktop still takes ~15–23 min to appear in
  this VM (VM slowness, same as v0.1/v0.2 — pristine stock Mint
  fails identically). Nothing in v0.3 fixes that; it is a VM limit,
  not an MxnOS defect.

### Honest limit
The custom theme's files, defaults and branding are all verified
inside the ISO, and the desktop itself now renders in the VM — but
the navy/gold look (wallpaper, gold accents, window borders) has
NOT been seen in full. The real look is only visible on USB boot
on real hardware. Next step when the user is home: USB-boot steps
for his laptop. Reproducibility: `scripts/04-repack-v0.3.sh`,
`work/make-mxnos-icons.py`, `files/branding/mxnos-theme/`,
`files/branding/mxnos-icons/`, `files/branding/90-mxnos.gschema.override`,
`files/branding/slick-greeter.conf`, `work/repack-v0.3-custom.log`,
`work/qemu-login-check-v0.3.py`.

## v0.4 — logo swap: sample #5 (user's pick) + version bump
Built 2026-11-29. The user picked logo sample #5 (double-outline
hexagon) over #2 on 2026-11-29 11:17 IST. v0.4 is v0.3 with ONE
change: the logo swaps from #2 to #5 everywhere, plus version
strings bumped 0.3 → 0.4. Everything else is exactly v0.3 — same
custom navy/gold theme, same icon set, same kernel, same packages.

### The #5 badge and the crop warning
Sample #5
(`work/logo-samples/media-generation-professional-flat-logo-for-an-0-250e41a4-e52f-4955-9e3d-0fe401e00cda.webp`,
1600x1600) is a double-outline gold hexagon with a large white M,
plus a gold 'MxnOS' wordmark BELOW the badge on the same navy
background. The v0.3 `extract_badge()` cropped by the gold bounding
box of the whole image — on #5 that would have swallowed the
wordmark. The v0.4 script (`work/make-v0.4-branding.py`) instead
takes the TOPMOST contiguous run of gold rows: badge y=230..1328
(935x1099), wordmark y=1362..1468 excluded, with a 34 px navy gap
between them. The extracted badge (963x1127 with padding) was
rendered and read visually BEFORE the bake was trusted: double
hexagon + white M only, no wordmark, navy keyed to transparency
correctly (checked on navy and on white). The baked GRUB
background and the ISO's own splash.png were also read visually:
#5 badge, "MxnOS v0.4", no brain.

### What was regenerated (branding, `work/make-v0.4-branding.py`)
`files/branding/logo-hexagon.png` (master, transparent #5 badge),
`logo.png` + all copies (GRUB theme, pixmaps, live-theme),
GRUB background + `theme.txt` (title v0.4), boot splash images
(`isolinux/splash.png` 640x480 + `splash800x600.png`, brand copies
`splash-640-v0.4.png` / `splash-800-v0.4.png`), desktop wallpaper
`mxnos-blue.jpg` (Bloom + #5 badge — saved directly under the
v0.3 name, no `win11-blue.jpg` anywhere), login background,
`wallpaper.jpg`, `wallpaper-4k.jpg`. Icon theme (19 SVGs) left
as-is — already hexagon+M. Plymouth left as-is per the brief:
initrd NOT rebuilt (80,412,480 bytes, the v0.3 one); the 36
hexagon pulse frames + bgrt-fallback in the tree are still the
v0.3 (#2-derived) ones — a known residual, see below.

### Version strings bumped 0.3 → 0.4
os-release (VERSION, PRETTY_NAME, VERSION_ID), lsb-release,
issue, issue.net, motd, GRUB menu (`grub.cfg`, both entries),
isolinux `live.cfg` (title + both labels), `.disk/info`,
`splash` titles, GRUB `theme.txt`, gschema override header
comment (source + installed copy). A full-tree sweep afterwards
caught three more the first pass missed: the MxnOS theme
`index.theme` comment, the Metacity `<copyright>` element, and
the icon theme `index.theme` comment — plus v0.3 header comments
in the GTK/Cinnamon/Metacity sources. All bumped to v0.4
(Metacity XML re-parsed to confirm it still parses). Final
sweep: no "MxnOS v0.3" text anywhere in the chroot or ISO tree.

### Build incidents (all recovered, nothing hidden)
1. **First repack failed immediately: tools missing.** A VM
   restart had wiped mksquashfs/xorriso/qemu/isolinux (same as the
   v0.3 incident) and this time `/var/cache/apt/archives` was
   empty, so the v0.3 `dpkg -i` restore was unavailable. Fixed
   with a normal `apt-get update + apt-get install
   squashfs-tools xorriso isolinux qemu-system-x86` (exit 0).
   Repack re-run detached, single run, same flags
   (`-processors 2 -mem 1G`, sudo).
2. **Full unsquashfs verification died at 14%.** The home
   directory hit a quota ceiling ("Disk quota exceeded") partway
   through the 8.2 GB extract — the VM reports 47–52 GB free on
   disk, so this is a quota, not a full disk. The partial extract
   (4.0 GB) was deleted, freeing the space. Verification was
   redone as TARGETED verification instead: small extracts of
   only the branding/version paths to /tmp (script
   `work/verify-v0.4-targeted.sh`, log
   `work/verify-v0.4-targeted.log`) + filename sweeps over the
   whole squashfs listing + splash/grub files pulled straight
   out of the ISO with xorriso. Same coverage as the v0.3 checks
   except no byte-level scan of every file's contents.
3. **Runtime restart killed the first QEMU run.** The first boot
   check was ~8 min in (GRUB shot taken, waiting for login) when
   the runtime restarted; the guest died with it. The GRUB menu
   shot survived and was backed up (`01-menu-run1.png`). After
   the restart the apt tools were missing again — this time the
   platform's OS-intent replay restored qemu itself (dpkg shows
   qemu-system-x86 1:8.2.2 installed, binary verified). The
   redundant apt update chain was killed and the QEMU check was
   re-run from scratch; it completed (exit 0).

### The ISO
- **mxnos-v0.4.iso — 3,412,525,056 bytes**
- **SHA-256: f9a8ad8de2b5c3b3069f89bed5d9da03d6c0b44642f4ca9ccce3dac0665a844f**
- 1,666,272 sectors; squashfs 2,740.85 MB (328,899 files);
  manifest 2,054 installed packages. Volume id "MxnOS v0.4".
- v0.1, v0.2 and v0.3 untouched. v0.3 SHA-256 re-verified at
  the end: still
  8681f1a7cf0f778ddae0ef9025dddfadee5388bac34d29d396168b42928f69d2.
  **DISCREPANCY — mxnos-v0.3-win11-superseded.iso is MISSING.**
  It was present at the start of this build (3,419,209,728
  bytes, listed 2026-11-29 ~11:18 IST) and is gone now: not in
  `~/workspace/mxnos-mint/`, not anywhere in the workspace (name
  search + exact-size search), not in trash, no process holding
  it open. No command in this build references or deletes it
  (the repack writes only mxnos-v0.4.iso + the squashfs; the
  verify scripts delete only their own extract dirs), so this
  build did not delete it. Most likely window is the runtime
  restart (~06:30 UTC, which also wiped the apt tools and
  killed the first QEMU run) or the disk-quota event during the
  verify extract — neither is proven. Impact is low: that ISO
  was the set-aside Win11-based v0.3, explicitly never to be
  delivered; the delivered v0.3 (custom theme) is intact and
  re-verified. It cannot be rebuilt exactly (it was the
  pre-custom-theme v0.3); if it is ever needed again it would
  have to be rebuilt from the v0.2 tree + logo fix.
  Repack log: `work/repack-v0.4.log` (script
  `scripts/04-repack-v0.4.sh`, one successful detached run; an
  earlier attempt failed immediately on missing tools — see
  incident 1).

### Verification (targeted extract of the new ISO)
- Version strings 0.4 in packaged os-release / lsb-release /
  issue / issue.net / motd; zero 0.3 in those files.
- MxnOS theme present (6 files) + MxnOS icons present (20 files);
  no "v0.3" in any theme/icon/gschema/grub file in the package.
- Defaults point at MxnOS; compiled `gschemas.compiled` has 4
  `MxnOS` hits + the `mxnos-blue.jpg` URI and no Win11 strings.
- md5 pairs all match their branding sources: `mxnos-blue.jpg`
  (ba1f5365…), login background (3a509b5b…), GRUB background
  (7d660170…), `logo.png` in both copies (b6f1dfcb… — the #5
  badge, regenerated from #5, not the v0.3 file), Plymouth
  bgrt-fallback (5b63ed2c…).
- ISO-tree files pulled from the ISO itself: `splash.png` md5
  matches `splash-640-v0.4.png` (85495aeb…),
  `splash800x600.png` matches `splash-800-v0.4.png`
  (c767dfcf…), `.disk/info` reads "MxnOS v0.4", GRUB menu
  entries + `theme.txt` read v0.4, no v0.3 in any of them.
- Whole-squashfs filename sweep: zero `win11` names; the only
  "brain" names are unrelated stock packages (musicbrainz libs,
  brainpop extractor, listenbrainz, braindump/brainparty/gbrainy
  app-install entries) — no MxnOS brain branding file remains.
  Zero `v0.3`-named files.

### Boot check (QEMU, `work/qemu-login-check-v0.4.py`)
- **GRUB menu, 15 s** (`work/qemu-shots-v0.4/01-menu.png`,
  retaken in run 2, byte-identical size to run 1): #5
  double-outline hexagon badge + white M centered on navy,
  "Welcome to MxnOS v0.4", "Start MxnOS v0.4" highlighted,
  "Start MxnOS v0.4 in compatibility mode". No brain. ✓
- **VT2 login prompt, 496 s** (`02-vt2-login.png`): banner reads
  "MxnOS v0.4 (based on Linux Mint 22.3 Zena) mxnos tty2",
  "mxnos login:". ✓
- **VT7, 507 s** (`03-vt7-510s.png`): black, as in v0.1/v0.2/v0.3.
- **VT7, 1403 s** (`04-vt7-1400s.png`): **the Cinnamon desktop
  RENDERED again.** "Install MxnOS v0.4" icon top-left, mouse
  cursor, bottom panel with centered icons (file manager,
  Firefox, terminal), system tray + clock showing 07:12. The
  live session started (autologin) — ~23 minutes in this slow VM.
- Serial log stayed empty (the live ISO does not write to the
  serial console).

### What works / what does not
- WORKS: ISO boots; GRUB shows the #5 badge (no brain); login
  banner says v0.4; live session starts; the Cinnamon desktop
  renders in this VM; the desktop icon itself reads "Install
  MxnOS v0.4".
- NOT CONFIRMED: the custom wallpaper (blue Bloom + #5 badge)
  was NOT visible in the 1403 s frame — the background is plain
  dark navy, same as v0.3. The wallpaper setting and file are
  both verified correct inside the ISO (compiled schemas carry
  the URI, file present, md5 matches), so the most likely
  explanation is timing — the shot caught the session seconds
  after it started — but that is NOT proven. The menu-button
  hexagon icon and the navy/gold theme details (gold panel
  underline, window borders) could not be confirmed from that
  one frame either. The full custom look still needs a
  real-hardware USB boot to see properly.
- KNOWN RESIDUAL: the Plymouth theme files inside the ISO
  (bgrt-fallback + 36 pulse frames) are still the v0.3
  (#2-derived) badge, and the initrd is the v0.3 one — Plymouth
  was deliberately left untouched per the v0.4 brief (no initrd
  rebuild). The boot-time Plymouth animation therefore still
  shows the #2 badge, while everything else shows #5. If that
  matters, the fix is a Plymouth + initrd rebuild as a separate
  step — it was NOT done here.
- NOT CHANGED: the desktop still takes ~23 min to appear in this
  VM (VM slowness, same as v0.1/v0.2/v0.3 — pristine stock Mint
  fails identically). Nothing in v0.4 fixes that; it is a VM
  limit, not an MxnOS defect.

### Honest limit
The logo swap and version bump are verified inside the ISO and
at boot, and the desktop renders — but the navy/gold look
(wallpaper, gold accents, window borders) has NOT been seen in
full, and Plymouth still carries the old badge. The real look is
only visible on USB boot on real hardware. Next step when the
user is home: USB-boot steps for his laptop. The repo push is a
separate step and was NOT done here. Reproducibility:
`scripts/04-repack-v0.4.sh`, `work/make-v0.4-branding.py`,
`work/verify-v0.4-targeted.sh`, `work/qemu-login-check-v0.4.py`,
`work/repack-v0.4.log`, `work/qemu-v0.4.log`.

## Interview one-liner (v0.4)
> "MxnOS v0.4 swaps the logo to the double-outline hexagon I
> picked, with the version bumped everywhere — I had to crop the
> new badge without its wordmark, rebuilt and re-verified the
> ISO, and the desktop renders in the VM again; the boot-time
> Plymouth animation still shows the old badge because the
> initrd wasn't rebuilt, and the full theme still needs a real
> laptop to see properly."

## Interview one-liner (v0.3)
> "MxnOS v0.3 drops the Windows 11 look entirely and ships my own
> custom theme: I wrote a navy-and-gold GTK + Cinnamon + Metacity
> theme and a matching icon set with the hexagon badge, set it as
> the system default, fixed the boot screen to the hexagon logo,
> and verified the ISO boots — and for the first time the Cinnamon
> desktop actually rendered in the VM, though the full theme look
> still needs a real laptop to see properly."
