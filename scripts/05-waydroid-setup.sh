#!/usr/bin/env bash
# 05-waydroid-setup.sh — install Waydroid (Android apps in a container) on MxnOS
# or any Linux Mint 22.x system. RUN ON REAL HARDWARE after installing MxnOS —
# NOT on the headless build VM (Waydroid needs a display + systemd session).
# Usage: sudo ./05-waydroid-setup.sh [--gapps]
#   --gapps  also install Google apps (community GAPPS image, NOT official Google;
#            Play Services on uncertified devices can be flaky — vanilla is the
#            honest default).
set -euo pipefail

GAPPS=false
[ "${1:-}" = "--gapps" ] && GAPPS=true

echo "== 1. Kernel check: binder + ashmem/memfd =="
KCFG="/boot/config-$(uname -r)"
if [ -f "$KCFG" ]; then
    grep -i -e android -e memfd -e ashmem "$KCFG" | grep -E "BINDER|ASHMEM|MEMFD" || echo "  (no Android options found in kernel config — Waydroid may fail; see PLAN.md §10.4)"
else
    echo "  (kernel config not found at $KCFG — skipping check)"
fi

echo "== 2. Load binder module =="
modprobe binder_linux || echo "  (modprobe failed — check kernel support)"
echo binder_linux > /etc/modules-load.d/binder.conf
lsmod | grep -e binder_linux -e ashmem_linux || echo "  (binder/ashmem not shown in lsmod yet)"

echo "== 3. Display check: Waydroid needs Wayland =="
echo "  Current session type: ${XDG_SESSION_TYPE:-unknown}"
if [ "${XDG_SESSION_TYPE:-}" != "wayland" ]; then
    echo "  You are on X11 (Cinnamon default). Waydroid needs a Wayland compositor."
    echo "  Installing weston (nested Wayland compositor) as the workaround..."
    apt-get update && apt-get install -y weston
    echo "  After this script, run: weston --socket=mysocket"
    echo "  and then run the 'waydroid session start' step INSIDE the weston window."
fi

echo "== 4. Install Waydroid (from Waydroid's own repo — not in Ubuntu 24.04 archive) =="
curl -s https://repo.waydro.id | bash
apt-get update && apt-get install -y waydroid

echo "== 5. Initialise the Android image (~1 GB download) =="
if [ "$GAPPS" = true ]; then
    echo "  WARNING: GAPPS is a community image, not official Google."
    waydroid init -s GAPPS
else
    waydroid init
fi

echo "== 6. Enable the container service =="
systemctl enable --now waydroid-container

echo "== Done. Start it with: waydroid session start =="
echo "   Then launch apps from the Waydroid launcher, or: waydroid app install <app.apk>"
echo "   If the session fails with 'wayland-0 doesn't exist', you are not in a"
echo "   Wayland session — use the weston window (step 3) and retry inside it."
