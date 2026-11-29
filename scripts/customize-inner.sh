#!/usr/bin/env bash
# customize-inner.sh — runs INSIDE the chroot (as root) on the unpacked Mint system.
# It is copied into work/edit/ by 02-extract.sh and executed by 03-customize.sh.
# What it does: rebrand to MxnOS, remove Mint artwork, install the v1 package list.
set -euo pipefail

echo "== [chroot] MxnOS customize-inner =="

# --- 1. Identity files (already staged by 02-extract.sh from files/etc-mxnos/) ---
# files land at /etc/lsb-release, /etc/os-release, /etc/issue, /etc/issue.net,
# /etc/motd and /usr/share/mxnos/ (branding note). Nothing else to do here.

# --- 2. Remove Mint branding packages (names confirmed live with dpkg -l) ---
echo "-- Removing Mint artwork/theme packages --"
for pkg in $(dpkg -l 2>/dev/null | awk '/^ii/ {print $2}' | grep -E '^(mint-artwork|mint-backgrounds|grub2-theme-mint|mint-mdm-themes)' || true); do
    echo "  purging $pkg"
    DEBIAN_FRONTEND=noninteractive apt-get purge -y "$pkg" || echo "  (could not purge $pkg — continuing)"
done

# --- 3. Install the v1 package list ---
echo "-- Installing packages from /mxnos-packages.txt --"
apt-get update
grep -v '^#' /mxnos-packages.txt | grep -v '^$' | grep '^ADD ' | cut -d' ' -f2- | tr '\n' ' ' > /tmp/mxnos-add.txt || true
if [ -s /tmp/mxnos-add.txt ]; then
    DEBIAN_FRONTEND=noninteractive apt-get install -y $(cat /tmp/mxnos-add.txt)
fi

# --- 4. Set the default hostname ---
echo "mxnos" > /etc/hostname
sed -i 's/127.0.1.1.*/127.0.1.1\tmxnos/' /etc/hosts || echo "127.0.1.1	mxnos" >> /etc/hosts

# --- 4b. v0.2 Windows 11-style GUI (added 2026-11-28) ---
# Theme repos must be staged at /tmp/Win11-gtk-theme and /tmp/Win11-icon-theme
# inside the chroot before this runs (host copies them from work/theme-src/).
# Upstreams (GPL-3.0): yeyushengfan258/Win11-gtk-theme @ 49e30de,
# yeyushengfan258/Win11-icon-theme @ a5b460a. Installers were READ, never
# piped to bash. Gotchas found the hard way:
# - upstream install.sh rejects '-t blue' (no such variant); default IS blue,
#   so use '-t default'.
# - the icon repo at a5b460a has NO bold/ dir, so do NOT pass -b.
echo "-- v0.2: installing Win11 theme build deps --"
DEBIAN_FRONTEND=noninteractive apt-get install -y sassc gtk2-engines-murrine gnome-themes-extra
if [ -x /tmp/Win11-gtk-theme/install.sh ]; then
    echo "-- v0.2: installing Win11 GTK theme (round windows, light+dark) --"
    (cd /tmp/Win11-gtk-theme && ./install.sh -d /usr/share/themes -n Win11 -t default -c light -c dark -s standard --tweaks round)
else
    echo "  (Win11 GTK theme repo not staged at /tmp — skipping)"
fi
if [ -x /tmp/Win11-icon-theme/install.sh ]; then
    echo "-- v0.2: installing Win11 icon theme --"
    (cd /tmp/Win11-icon-theme && ./install.sh -d /usr/share/icons -n Win11 -t default)
else
    echo "  (Win11 icon theme repo not staged at /tmp — skipping)"
fi
# Defaults (wallpaper + theme + centered panel) come from
# /usr/share/glib-2.0/schemas/90-mxnos.gschema.override (v0.2); recompile:
glib-compile-schemas /usr/share/glib-2.0/schemas

# --- 5. Cleanup: no apt caches, no machine-id, no old logs in the image ---
apt-get clean
rm -rf /var/lib/apt/lists/* /tmp/* /var/tmp/*
rm -f /etc/machine-id /var/lib/dbus/machine-id
rm -f /mxnos-packages.txt /mxnos-customize-inner.sh

echo "== [chroot] customize-inner done =="
