# Switch Home

**English** | [Português](README.pt-BR.md)

A HOME menu (launcher) for Nintendo Switch with Atmosphère. It replaces qlaunch: lists games and homebrew, opens hbmenu and shows what is running on the console. Portuguese and English UI, no eShop, News or NSO.

Website: **https://eqnx-emu.github.io/switch-home/**

![Switch Home Games tab](https://eqnx-emu.github.io/switch-home/img/games.jpg)

Built in C++ with [libnx](https://github.com/switchbrew/libnx) and [borealis](https://github.com/natinusala/borealis).

## Features

- **Games and homebrew** in separate tabs, with custom order and folders.
- **Themes**: light, dark or automatic by time of day, with optional background music.
- **Own profile**: name and picture only inside Switch Home.
- **Settings from your phone**: the Phone item shows a QR code; change picture, name and theme in the browser.
- **Lock screen** with the paused game, Wi-Fi and battery.
- **System tab**: hbmenu, controllers, user, Mii, settings, power options and console info.
- **Sysmodules**: what is running, RAM used by each one, and on/off at boot.
- **Updates** straight from GitHub (see below).
- **Store** pinned in the homebrew tab: browse, install, update and remove apps from the Homebrew App Store catalog.
- Works with a controller and with the touchscreen.

## Install

1. Download `switch-home-sd.zip` from the [latest Release](../../releases/latest).
2. Extract it to the root of the SD card. It creates:
   - `atmosphere/contents/0100000000001000/exefs.nsp`: the program, which replaces the official HOME menu (qlaunch).
   - `switch/switch-home/romfs.bin`: fonts, shaders and images.
3. Reboot the console.

**To go back to the official HOME menu:** delete the `atmosphere/contents/0100000000001000` folder and reboot.

## Updates (OTA)

In **Sistema > Atualizar** (System > Update), Switch Home checks the latest Release of this repository. If there is a new version, it:

1. Downloads `exefs.nsp` and `romfs.bin`.
2. Verifies both files.
3. Keeps the current HOME as `exefs.nsp.bak`.
4. Reboots the console.

It also checks quietly at startup and tells you when a new version is out.

**To roll back:** delete `exefs.nsp` and rename `exefs.nsp.bak` to `exefs.nsp`.

## Build

Requires devkitPro with `switch-dev`, `switch-curl`, `switch-glm` and `uam`.

```sh
git clone --recursive https://github.com/eqnx-emu/switch-home
cmake -S switch-home -B switch-home/build -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Switch.cmake
cmake --build switch-home/build --target release        # exefs.nsp + romfs.bin
cmake --build switch-home/build --target switch-home.nro # homebrew build to test from hbmenu
```

Switch Home's changes to borealis live in `patches/` and are applied by CMake automatically.

## Releasing a version

```sh
git tag v0.7.0 && git push origin v0.7.0
```

GitHub Actions builds it and creates the Release with `exefs.nsp`, `romfs.bin` and `switch-home-sd.zip`.

## Website

The website lives in the `gh-pages` branch and is served by GitHub Pages.

## License

Switch Home is free software under the [GNU GPL v3](LICENSE). borealis is Apache-2.0 and nx-hbloader is ISC (see `loader/LICENSE-nx-hbloader.md`).

The store uses the catalog of the [Homebrew App Store](https://hb-app.store) by [fortheusers](https://github.com/fortheusers); its logo is theirs and is used to credit the source. Switch Home is not affiliated with that project.

---

Independent project, not affiliated with Nintendo.
