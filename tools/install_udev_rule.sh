#!/bin/sh
# Lets the logged-in user reach an AlphaSmart Neo over USB without sudo
# (matneo-usb, neotools, Chrome's WebUSB): a udev rule for both of the Neo's
# identities, keyboard mode 081E:BD04 and direct mode 081E:BD01
# (docs/usb-transfer.md). Run as yourself; it asks for sudo only to write the
# rule. Does nothing if the rule is already there.
set -eu

rule_file=/etc/udev/rules.d/50-alphasmart.rules
rules='SUBSYSTEMS=="usb", ATTRS{idVendor}=="081e", ATTRS{idProduct}=="bd01", TAG+="uaccess"
SUBSYSTEMS=="usb", ATTRS{idVendor}=="081e", ATTRS{idProduct}=="bd04", TAG+="uaccess"'

if [ -f "$rule_file" ] && [ "$(cat "$rule_file")" = "$rules" ]; then
    echo "$rule_file is already in place; nothing to do."
    exit 0
fi

if [ -f "$rule_file" ]; then
    echo "$rule_file exists with other content:"
    sed 's/^/  /' "$rule_file"
    printf 'Replace it with matneo'\''s rule? [y/N] '
    read -r answer
    case "$answer" in
        y|Y|yes) ;;
        *) echo "Left unchanged."; exit 1 ;;
    esac
fi

sudo=""
[ "$(id -u)" -eq 0 ] || sudo=sudo
printf '%s\n' "$rules" | $sudo tee "$rule_file" >/dev/null
$sudo udevadm control --reload
$sudo udevadm trigger --subsystem-match=usb --attr-match=idVendor=081e || true
echo "Wrote $rule_file. Unplug the Neo and plug it in again."
