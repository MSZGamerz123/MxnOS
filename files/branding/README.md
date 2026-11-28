# MxnOS branding — assets still to be made

Mint's rule: a derivative must NOT ship Mint's logo, splash screens, boot
menu art, or default wallpaper. MxnOS needs its own. Nothing here yet —
these files are the shopping list, not the art.

## Needed (before the first public ISO)

1. **Wallpaper** — 1920x1080 (plus a 3840x2160 version if easy), dark.
2. **GRUB splash** — dark background image for the boot menu.
3. **Login background** — for the login screen greeter.
4. **Logo** — a simple "MxnOS" mark. Suggested palette, borrowed from the
   user's own navy/gold branding (BrainHack Daily / CloudStream Dash theme):
   navy `#0D1526`, gold `#E8B64C`. Confirm with Manjot before finalising.
5. **Plymouth boot splash** (optional for v1 — can come in v1.1).

## Where they go in the remaster

- Wallpaper → `/usr/share/backgrounds/mxnos/` + set as Cinnamon default
  via `gsettings` override in `/usr/share/glib-2.0/schemas/`.
- GRUB theme → `/usr/share/grub/themes/mxnos/` + `GRUB_THEME=` in
  `/etc/default/grub` (replaces `grub2-theme-mint`).
- Login background → greeter config (`/etc/lightdm/slick-greeter.conf`).

## Do NOT include

Anything with the Linux Mint logo, the word "Mint" in artwork, or the
catchphrase "from freedom came elegance" — all are Mint's, not ours.
