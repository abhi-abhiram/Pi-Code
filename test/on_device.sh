#!/system/bin/sh
# Typed into the app by test/android.sh, so it runs exactly as a user's command would.
cd "$HOME"
{
    id
    check() { n=$1; shift; r=$("$@" 2>&1 </dev/null) && echo "ok $n: $(echo "$r" | head -2 | tr '\n' ' ')" || echo "FAIL $n: $(echo "$r" | tail -15)"; }
    check preload test -n "$LD_PRELOAD"
    check download env -u LD_PRELOAD CLASSPATH="$LEAN_APK" app_process /system/bin dev.lean.term.Fetch https://github.com/abhi-abhiram/Pi-Code/raw/main/README.md r.md
    check downloaded grep -c Pi r.md
    env -u LD_PRELOAD CLASSPATH="$LEAN_APK" app_process /system/bin dev.lean.term.Fetch https://github.com/abhi-abhiram/nope/x r2 && echo "FAIL 404 not noticed" || echo "ok 404 noticed"
    check node node -e 'console.log(process.version, process.platform, process.arch, process.execPath)'
    check https node -e 'fetch("https://registry.npmjs.org/is-odd/latest").then(r=>{console.log(r.status);if(!r.ok)process.exit(1)}).catch(e=>{console.log(e);process.exit(1)})'
    check npm npm --version
    check bash bash -c 'echo $BASH_VERSION'
    check rg rg --version
    check fd fd --version
    check git git --version
    rm -rf t; check clone git clone -q --depth 1 https://github.com/octocat/Hello-World t
    check files ls t/README
    printf '#!/usr/bin/env node\nconsole.log("shebang works")\n' > x.js; chmod 755 x.js; check shebang bash -c ./x.js
    printf '#!/bin/sh\necho sh works\n' > y.sh; chmod 755 y.sh; check sh-script node -e 'console.log(require("child_process").execFileSync("./y.sh").toString())'
    check npm-install npm install --no-audit --no-fund --prefix n cowsay
    check npm-bin n/node_modules/.bin/cowsay moo
    check commit bash -c 'cd t && echo hi > new && git add new && git -c user.name=a -c user.email=a@b.c commit -qm x && git log --oneline | head -1'
    check system ls /system/bin/sh
    check pi pi --version
    check pi-help pi --help
    echo FINISHED
} > "$HOME/log.txt" 2>&1
