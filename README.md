# WebTILP Desktop

Native Qt 6 desktop app for Kubuntu. It talks to TI calculators over USB
through tilibs and libusb. There is no Electron and no WebUSB.

The product app is in `qt-native/`. The portable download is an AppImage.
`qt-native/packaging/install-kubuntu.sh` can install the app for the
current user or for every user, add a desktop launcher, and install the
udev rules. The AppImage runs without that install.

## What works on a TI-84 Plus CE

- Connect
- Directory list
- Send and receive
- Delete after confirm
- Screenshot
- Remote keys, including local 2nd and ALPHA translation
- A slow screen preview that yields to keys

The preview waits at least 4 seconds after each frame. That is slower
than 0.5 Hz and is not a measured frame rate.

## What the libraries cannot do

- CE OS download or recovery
- TI-Nspire leave exam mode
- 68k rename or attribute changes
- The Zero firmware updater
- Live serial backup for TI-82, TI-83, TI-85, or TI-86

## Build and test

```bash
cmake -S qt-native -B qt-native/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build qt-native/build
ctest --test-dir qt-native/build --output-on-failure
WEBTILP_MOCK=1 ./qt-native/build/webtlp-qt
./qt-native/build/webtlp-qt --smoke-mock
```

CI builds the app and runs the unit tests on push and pull request. The
tests do not need a calculator or USB.

## Kubuntu download package

```bash
./qt-native/packaging/make-dist.sh
# → qt-native/packaging/dist/webtlp-qt-*-linux-x86_64.tar.gz
```

Install with `qt-native/packaging/install-kubuntu.sh`. Full steps:
`qt-native/README.md` and the tarball’s `INSTALL-KUBUNTU.md`.

## License

tilibs are GPLv2. A binary that links them inherits those obligations.
See `qt-native/README.md` for build dependencies and hardware notes.
