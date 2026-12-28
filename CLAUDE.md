# Lean Term

Small Android terminal in Kotlin and C. The point is to stay lean: no third-party libraries, no Compose, no AndroidX.

- Engine tests: `gcc -g -O1 -fsanitize=address,undefined test/engine_test.c -o /tmp/t && /tmp/t`. Run after any change to `term.c`, and add a check for each fixed bug.
- Build: `gradle assembleRelease` (needs the Android SDK and NDK). GitHub Actions builds every push to `main`, so without an SDK, push and read the run's log.
- Install on a connected phone: `adb install -r app/build/outputs/apk/release/app-release.apk`
- Raise `versionCode` in `app/build.gradle.kts` for every release.
- Keep `targetSdk` at 28. Higher values stop programs in the app's own folder from running.
- `Session` holds the lock around every call that takes the native handle. `term.c` is not thread-safe.
- `snapshot()` in `jni.c` and `TermView.kt` share an array layout (8 header ints, 5 per cell) and mode bits. Change both together.
- `width.h` is generated from Unicode data. Don't edit it by hand.
- Never commit a keystore or password.
- `app/src/main/assets/setup-pi` and `tools/bundle.py` install Pi, Node.js and Git into `/data/data/dev.lean.term/usr`. The `pi` workflow tests them inside the app on an emulator, then publishes the `pi-runtime` release. The package name is part of that path, so renaming it means rebuilding the bundle.
