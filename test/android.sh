#!/bin/bash
# Installs the app on an emulator and drives it through the keyboard, like a person would.
set -x
APP=/data/data/dev.lean.term
shot() { adb exec-out screencap -p > "$1.png"; python3 - "$1" <<'P'
import sys, base64
from PIL import Image
n = sys.argv[1]; i = Image.open(n + ".png").convert("RGB"); i.thumbnail((720, 1280)); i.save(n + ".jpg", quality=60)
b = base64.b64encode(open(n + ".jpg", "rb").read()).decode()
print("SHOT " + n)
for k in range(0, len(b), 200): print("IMG " + b[k:k + 200])
print("ENDSHOT")
P
}
enter() { adb shell "input text '$1'"; sleep 1; adb shell input keyevent 66; }
adb root; sleep 3; adb wait-for-device
adb install -r lean-term.apk || exit 1
adb logcat -c
adb shell am start -W -n dev.lean.term/.MainActivity
sleep 20
adb push pi-x86_64.tar.gz /data/local/tmp/b.tgz >/dev/null
adb push test/on_device.sh /data/local/tmp/ >/dev/null
adb shell "U=\$(stat -c %u $APP); cd $APP/files && cp /data/local/tmp/b.tgz /data/local/tmp/on_device.sh . && chown \$U:\$U b.tgz on_device.sh && chmod 600 b.tgz on_device.sh && restorecon -R $APP/files; ls -la $APP/files; which curl tar gzip awk"
enter 'echo%shello;%sls%s/'
sleep 2; shot first
enter "echo%s'background%s=%s202840'%s>>%slean.conf" ; sleep 2
adb shell "echo 'background = 202840' >> $APP/files/lean.conf"; sleep 2; shot recoloured
enter 'clear'
enter 'PI_BUNDLE=b.tgz%ssetup-pi'
for i in $(seq 40); do sleep 3; adb shell "test -f $APP/usr/bin/node && grep -q lean.sh $APP/files/.shrc" && break; done
sleep 4; shot setup
enter '.%s~/.shrc'; sleep 3
enter 'sh%son_device.sh'
for i in $(seq 90); do sleep 5; adb shell "cat $APP/files/log.txt" 2>/dev/null | grep -q FINISHED && break; done
echo "===== LOG"; adb shell "cat $APP/files/log.txt"; echo "===== END"
enter 'clear'
enter 'pi'; sleep 25; shot pi
adb shell "input text '/help'"; sleep 3; shot pi-typed
adb logcat -d -b crash | tail -40
adb logcat -d | grep -iE 'dev.lean.term|libterm|avc: denied' | grep -v 'chatty' | tail -25
adb shell "cat $APP/files/log.txt" | grep -q '^FAIL' && exit 1
adb shell "cat $APP/files/log.txt" | grep -q FINISHED
