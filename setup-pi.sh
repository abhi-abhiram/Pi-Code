#!/system/bin/sh
# Installs Node.js, Git, Bash and the Pi coding agent into Lean Term's own folder.
#   curl -fsSL https://raw.githubusercontent.com/abhi-abhiram/Pi-Code/main/setup-pi.sh | sh
# Run it again to update or repair. To remove everything: rm -rf /data/data/dev.lean.term/usr
set -e
APP=/data/data/dev.lean.term
USR=$APP/usr
NEW=$APP/usr.new
URL=https://github.com/abhi-abhiram/Pi-Code/releases/download/pi-runtime

fail() { echo "setup-pi: $*" >&2; exit 1; }

[ -w "$APP" ] || fail "this only works inside Lean Term"
case $(getprop ro.product.cpu.abilist64) in
    *arm64-v8a*) arch=aarch64 ;;
    *x86_64*) arch=x86_64 ;;
    *) fail "Pi needs a 64-bit phone, and this one runs 32-bit Android" ;;
esac
free=$(df -k "$APP" | tail -1 | awk '{print $4}' 2>/dev/null || true)
case $free in ''|*[!0-9]*) ;; *) [ "$free" -gt 700000 ] || fail "please free up about 700 MB first" ;; esac

rm -rf "$NEW"
mkdir -p "$NEW"
if [ -n "$PI_BUNDLE" ]; then
    tar xzf "$PI_BUNDLE" -C "$NEW"
else
    echo "Downloading Pi and Node.js. Keep this app open."
    file=$APP/cache/pi.tar.gz
    mkdir -p "$APP/cache"
    curl -fL --retry 3 --progress-bar -o "$file" "$URL/pi-$arch.tar.gz" || fail "download failed, check your connection and run this again"
    echo "Unpacking..."
    tar xzf "$file" -C "$NEW" || { rm -f "$file"; fail "the download was damaged, run this again"; }
    rm -f "$file"
fi
rm -rf "$USR.old"
[ ! -e "$USR" ] || mv "$USR" "$USR.old"
mv "$NEW" "$USR"
rm -rf "$USR.old"

line="[ -f $USR/etc/lean.sh ] && . $USR/etc/lean.sh"
grep -qF "$line" "$HOME/.shrc" 2>/dev/null || echo "$line" >> "$HOME/.shrc"

"$USR/bin/node" --version >/dev/null || fail "Node.js did not start on this phone"
echo
echo "Done. Now type:   . ~/.shrc   and then:   pi"
