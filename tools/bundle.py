#!/usr/bin/env python3
"""Builds pi-<arch>.tar.gz: Termux's Android builds of Node.js, Git and Bash, moved to our folder, plus Pi.

Termux programs have their install path compiled in. Ours is shorter, so padding it with slashes
keeps every string the same length and the files can be patched in place.
"""
import hashlib, os, re, shutil, stat, subprocess, sys, tarfile, urllib.request

arch, pi_version = sys.argv[1], sys.argv[2]
REPO = "https://packages.termux.dev/apt/termux-main/"
OLD, NEW = b"/data/data/com.termux/files/usr", b"/data/data/dev.lean.term/usr///"
OLD_HOME, NEW_HOME = b"/data/data/com.termux/files/home", b"/data/data/dev.lean.term/files//"
assert len(OLD) == len(NEW) and len(OLD_HOME) == len(NEW_HOME)
WANT = ["nodejs-lts", "npm", "git", "bash", "ca-certificates", "ripgrep", "fd", "termux-exec"]
SKIP = {"nodejs",  # nodejs-lts is the one we ship
        "termux-tools", "termux-keyring", "termux-licenses", "termux-core", "termux-am", "termux-am-socket",
        "dpkg", "apt", "coreutils", "dash", "command-not-found", "bash-completion"}
DROP = re.compile(r"^(include/|share/(man|doc|info|locale|bash-completion|zsh|fish|gitweb|git-gui|gitk|vim|emacs)/"
                  r"|lib/(pkgconfig|cmake)/|libexec/installed-tests/|.*\.(a|la)$)")


def get(path):
    with urllib.request.urlopen(REPO + path, timeout=120) as r:
        return r.read()


index, provides = {}, {}
for block in get(f"dists/stable/main/binary-{arch}/Packages").decode().split("\n\n"):
    f = dict(re.findall(r"^([A-Za-z0-9-]+): (.*)$", block, re.M))
    if f:
        index[f["Package"]] = f
        for p in filter(None, re.split(r",\s*", f.get("Provides", ""))):
            provides.setdefault(p.split()[0], f["Package"])

todo, chosen = list(WANT), {}
while todo:
    n = todo.pop(0)
    n = n if n in index else provides.get(n, n)
    if n in chosen or n in SKIP:
        continue
    if n not in index:
        print("not packaged separately:", n)
        continue
    chosen[n] = index[n]
    for d in filter(None, re.split(r",\s*", index[n].get("Depends", ""))):
        todo.append(re.split(r"[ (|]", d)[0])

out = f"stage-{arch}"
shutil.rmtree(out, ignore_errors=True)
os.makedirs(out)
for n, f in sorted(chosen.items()):
    deb = get(f["Filename"])
    assert hashlib.sha256(deb).hexdigest() == f["SHA256"], n
    open("tmp.deb", "wb").write(deb)
    subprocess.run(["dpkg-deb", "-x", "tmp.deb", "tmp.root"], check=True)
    root = "tmp.root" + OLD.decode()
    if os.path.isdir(root):
        subprocess.run(["cp", "-a", root + "/.", out], check=True)
    shutil.rmtree("tmp.root")
    print(f"{n} {f['Version']}")

subprocess.run(["npm", "install", "-g", "--prefix", out, "--ignore-scripts", "--os=android",
                "--cpu=" + {"aarch64": "arm64"}.get(arch, "x64"), "--no-audit", "--no-fund",
                f"@earendil-works/pi-coding-agent@{pi_version}"], check=True)
pi = "lib/node_modules/@earendil-works/pi-coding-agent"
import json
entry = json.load(open(f"{out}/{pi}/package.json"))["bin"]["pi"]
usr = "/data/data/dev.lean.term/usr"


def write(path, text, mode=0o644):
    path = os.path.join(out, path)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if os.path.lexists(path):
        os.remove(path)
    open(path, "w").write(text)
    os.chmod(path, mode)


write("bin/pi", f'#!/system/bin/sh\nexec {usr}/bin/node {usr}/{pi}/{entry} "$@"\n', 0o755)
for n in ("env", "sh"):  # where scripts starting with #!/usr/bin/env or #!/bin/sh are sent
    if not os.path.lexists(f"{out}/bin/{n}"):
        os.symlink(f"/system/bin/{n}", f"{out}/bin/{n}")
write("etc/lean.sh", f"""# Read by ~/.shrc
export PREFIX={usr}
export PATH={usr}/bin:$PATH
export SHELL={usr}/bin/bash
export TERMUX__ROOTFS=/data/data/dev.lean.term TERMUX__PREFIX={usr}
export SSL_CERT_FILE={usr}/etc/tls/cert.pem
export GIT_EXEC_PATH={usr}/libexec/git-core
# Lets scripts that start with #!/usr/bin/env or #!/bin/sh run on Android
for f in {usr}/lib/libtermux-exec-ld-preload.so {usr}/lib/libtermux-exec.so; do
    [ -f $f ] && export LD_PRELOAD=$f && break
done
unset f
# This shell started without that library, so start it again with it. Interactive shells only.
case $- in *i*) if [ -z "$LEAN_READY" ]; then export LEAN_READY=1; exec /system/bin/sh; fi ;; esac
""")
write("NOTICE", "These programs are unmodified Termux builds, apart from the install path inside them.\n"
      "Sources and licences: https://github.com/termux/termux-packages\n\n" +
      "".join(f"{n} {f['Version']}  {f.get('Homepage', '')}\n" for n, f in sorted(chosen.items())) +
      f"pi {pi_version}  https://github.com/earendil-works/pi (MIT)\n")

patched = 0
for d, _, files in os.walk(out, topdown=False):
    for name in files + _:
        p = os.path.join(d, name)
        rel = os.path.relpath(p, out)
        if os.path.islink(p):
            t = os.readlink(p).encode()
            if t.startswith(OLD):
                os.remove(p)
                os.symlink(t.replace(OLD, NEW).decode(), p)
        elif os.path.isfile(p):
            if DROP.match(rel):
                os.remove(p)
                continue
            b = open(p, "rb").read()
            if OLD in b or OLD_HOME in b:
                mode = os.stat(p).st_mode
                os.chmod(p, mode | stat.S_IWUSR)
                open(p, "wb").write(b.replace(OLD, NEW).replace(OLD_HOME, NEW_HOME))
                os.chmod(p, mode)
                patched += 1
print("patched", patched, "files")
name = f"pi-{arch}.tar.gz"
with tarfile.open(name, "w:gz", compresslevel=9, format=tarfile.GNU_FORMAT) as t:
    def clean(i):
        i.uid = i.gid = 0
        i.uname = i.gname = ""
        return i
    for e in sorted(os.listdir(out)):
        t.add(os.path.join(out, e), arcname=e, filter=clean)
subprocess.run(["du", "-sh", out, name])
