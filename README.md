# Unreal Tournament 2004 Modernized

An unofficial, non-commercial port of Unreal Tournament 2004 (build 3369) to modern hardware and operating systems. It is a fan project, made out of appreciation for a game that is now more than twenty years old.

## What it is

- Windows (x86, x64), Linux (x86, x64, arm64), macOS (Apple Silicon), Android (arm64), iOS and iPadOS (arm64), the web (WebAssembly), Xbox in Developer Mode and Nintendo Switch homebrew.
- SDL3 for windows and input, OpenGL ES 3 for rendering (ANGLE on Windows and macOS, where it runs on Metal, WebGL 2 on the web), OpenAL for sound, Bullet behind the Karma physics API.
- Network compatible with retail build 3369. WebRTC transport next to UDP, so browsers can join and host.
- No editor. The command line tools of `ucc` are kept.

The game content is not part of this repository or its releases. The first start downloads it or takes it from a UT2004 install.

## Download

The [releases](https://github.com/K-Adam/UT2004/releases) carry a build for each platform, and the web version runs at <https://ut2004.dev>.

| File | Platform |
|---|---|
| `UT2004-<version>-win64.msi` | Windows x64 installer, for everyone on the PC or only for you. Remove it under Installed apps. |
| `UT2004-<version>-win64.zip` | The same without an installer. Unpack it and start `System/UT2004.exe`. |
| `UT2004-<version>-linux64.tar.gz`, `-linux-arm64.tar.gz` | Linux x64 and arm64, built on Ubuntu 22.04. Unpack it and run `./install.sh` (or `sudo ./install.sh --system` for everyone), then start `ut2004`. The installed folder has an `uninstall.sh`. SDL 3, speexdsp and Bullet are included, the other libraries come from your distribution: OpenAL, Vorbis, OpenGL ES, libgomp, OpenSSL 3 (`openssl3-libs` on Fedora 45 and newer, `openssl-3` on Arch) and curl. |
| `UT2004-<version>-mac-arm64.dmg` | macOS 11 or newer on Apple Silicon. Open it and drag `UT2004.app` to Applications. The app is not notarized, so on the first start macOS refuses it: open System Settings, Privacy & Security, and choose Open Anyway. Or run `xattr -dr com.apple.quarantine /Applications/UT2004.app` in Terminal. |
| `UT2004-<version>-android.apk` | Android 9 or newer on arm64. |
| `UT2004-<version>-xbox.appx` | Xbox One and Series X\|S in Developer Mode, with `Microsoft.VCLibs.x64.14.00.appx`, the C++ runtime it needs. See [Run](#run). |
| `UT2004-<version>-switch.zip` | Nintendo Switch homebrew, see [Run](#run). |
| `UT2004-<version>-ios.ipa` | iOS and iPadOS 15 or newer, for sideloading, see [iOS](#ios). |
| `UT2004-<version>-web.zip` | The files of the web page. Only the page at `ut2004.dev` gets the hosted content: on another domain the browser blocks the downloads from `assets.ut2004.dev`, and on localhost the page looks for a local content link instead. In both cases it offers to import a zip of a retail install. Only pages on the origins the web master allows get the server list and can host or join games through it. |

On the first start the game asks for its content. It can download the full game from the Internet Archive, either [a zip of the game](https://archive.org/details/ut2004-3369) (3.8 GB, about 10 GB of free space while it unpacks) or the [Editor's Choice Edition DVD image](https://archive.org/details/ut-2004-ece-dvd) (5.8 GB, about 12 GB), whichever a short test finds faster, with the other as the fallback, use the folder of a UT2004 install in place, or unpack a zip of such a folder or an ISO of the game disc. A download installs only the retail files listed in `System/StockPackages.ini` and leaves out any that differ from their MD5 there. The Android, iOS, Xbox and Switch apps also offer a set of ten maps (1 GB). The Android app takes an archive or folder on the device, on iOS the content folders of an install can be copied into the UT2004 folder in the Files app.

### iOS

The app is not in the App Store. Install the `.ipa` with [AltStore](https://altstore.io), [SideStore](https://sidestore.io) or [Sideloadly](https://sideloadly.io), which sign it with your own Apple ID. A free Apple ID works:

- iOS 16 and newer ask for Developer Mode first, under Settings, Privacy & Security.
- The signature lasts 7 days, after that the app has to be refreshed in the tool you installed it with. Your settings and content stay.
- A free Apple ID can have three sideloaded apps at a time, AltStore and SideStore count as one of them.

Without the multicast entitlement, which a free Apple ID can't get, the server browser may not find games on the local network. Internet servers and joining by address work. The app can host a game while it is in the foreground, it can't run a dedicated server, and iOS suspends it in the background. The ring/silent switch mutes it until voice chat first opens the microphone.

## Build

Third party libraries come from [vcpkg](https://github.com/microsoft/vcpkg) on Windows, macOS, Android and the web (`VCPKG_ROOT` must point to it), and from the system packages on Linux. Clone with `git submodule update --init`.

| Target | Needs | Configure | Build |
|---|---|---|---|
| Windows x64 | Visual Studio 2022 | `cmake --preset win64` | `cmake --build --preset win64-release` |
| Windows x86 | Visual Studio 2022 | `cmake --preset win32` | `cmake --build --preset win32-release` |
| Linux | GCC, Ninja, CMake 3.26, SDL 3.4 | `cmake --preset linux64` | `cmake --build --preset linux64-release` |
| macOS arm64 | Xcode, Ninja, CMake 3.26 | `cmake --preset mac-arm64` | `cmake --build --preset mac-arm64-release` |
| Android arm64 | JDK 17, SDK platform 36, NDK r28c | `cmake --preset android-arm64` | `cmake --build --preset android-arm64-release` |
| iOS arm64 | Xcode, Ninja, CMake 3.26 | `cmake --preset ios-arm64` | `cmake --build --preset ios-arm64-release` |
| iOS Simulator | Xcode, Ninja, CMake 3.26 | `cmake --preset ios-sim-arm64` | `cmake --build --preset ios-sim-arm64-release` |
| Web | emsdk 7.0.0 | `cmake --preset web` | `cmake --build --preset web-release` |
| Xbox (UWP) | Visual Studio 2022 with the Universal Windows Platform C++ tools | `cmake --preset uwp` | `cmake --build --preset uwp-release` gives `build/uwp/layout/`, which `Add-AppxPackage -Register build\uwp\layout\AppxManifest.xml` installs on a PC in Developer Mode. With `-DUT_UWP_PFX=` set to a certificate for `CN=UT2004`, target `ut_uwp_package` makes the signed `build/uwp/UT2004.appx` |
| Nintendo Switch | devkitPro devkitA64 with libnx and the switch portlibs, or the `devkitpro/devkita64` Docker image | `cmake --preset switch` | `cmake --build --preset switch-release`, or `cmake --build --preset switch-release --target ut_switch_zip` for `build/switch/UT2004-<version>-switch.zip` |

Linux packages on Debian and Ubuntu: `build-essential ninja-build pkg-config zlib1g-dev libvorbis-dev libopenal-dev libgles-dev libsquish-dev libssl-dev libcurl4-openssl-dev nlohmann-json3-dev libspeexdsp-dev`, plus SDL 3.4 or newer.

The x86 presets are not built in CI.

The output lands in `build/<preset>/System/`. `cpack --preset mac-arm64` makes the macOS disk image. The Android build writes `build/android-arm64/UT2004.apk`, the iOS builds write `build/<preset>/UT2004.ipa` and the app it holds to `build/<preset>/ipa/Payload/UT2004.app`, and the web build writes `build/web/`.

For the simulator, `xcrun simctl install booted build/ios-sim-arm64/ipa/Payload/UT2004.app`. Its OpenGL ES runs on the CPU, so the game is very slow there, a device draws with its GPU.

### Checks and releases

`python3 Tools/tidy.py` runs clang-tidy with the checks in `.clang-tidy` (Linux, needs Clang). GitHub Actions runs it on every push to `main` and every pull request and then builds and packages every platform. A tag like `v1.0.0` or `v1.0.0-rc.1` also publishes the files as a release and the web build to GitHub Pages.

The Windows installer is the `msi` target (`cmake --build --preset win64-release --target msi`). It needs the [WiX](https://wixtoolset.org) .NET tool with its UI and Util extensions on the path.

### Script packages

Online play needs UnrealScript packages identical to retail, so `Scripts/` holds the retail packages plus this port's two fix packages, and every build copies them to `build/Scripts/`. After changing `GUI2K4Fix` or `XAdminFix`, set `UT_RETAIL_DIR` to your UT2004 install (the compiler loads its content) and run `cmake --build --preset <build preset> --target ucc_make`. It compiles those two and puts them back into `Scripts/`.

A NaN or out-of-range float converted to `int` or `byte`, or passed to `Ceil` or `Round`, gives a platform-dependent result. x86 and x64 give -2147483648 (0 as a byte), while arm64 and the web saturate and give 0 for NaN. Scripts should not rely on it.

## Run

Without an installer, start `UT2004.exe` (`ut2004-bin` on Linux and macOS) in the `System` folder of a release, or in `build/<preset>/System/` of your own build. On macOS a release is `UT2004.app`.

A dedicated server is `UCC server DM-Rankin` (`ucc-bin` on Linux, and `UT2004.app/Contents/MacOS/ucc-bin` on macOS). It does not ask for content, so start the game once on that machine or add the `Paths=` lines of your content to its `UT2004.ini`.

Players download the packages they lack over the game connection, which is slow. With `bEnabled=True` under `[IpDrv.PackageServer]` in `UT2004.ini` the server also answers HTTP on `ListenPort` (default 80) with those packages compressed, and tells clients to download from it, overriding `RedirectToURL`. It serves nothing else. Behind a router, forward that TCP port and set `Host` to the public address or name. A port under 1024 needs root on Linux.

Web players can only download over HTTPS, from the package server or a `RedirectToURL` of your own. Put a TLS reverse proxy in front of the package server and set `Host` to its full address, for example `Host=https://files.example.com/`. Retail clients read that address as plain HTTP on port 80, so keep the package server reachable there under the same path.

The web page is served from any static host, for example `python -m http.server 8000 -d build/web`.

On an Xbox:
1. Switch the console to Developer Mode with the Dev Mode Activation app from the Microsoft Store. It needs a Microsoft developer account.
2. In Dev Home, open the Remote Access settings and turn on the Device Portal, then open the address it shows in a browser on your PC.
3. Under Add, choose `UT2004-<version>-xbox.appx`, then add `Microsoft.VCLibs.x64.14.00.appx` as a dependency and install.
4. In Dev Home, select UT2004, press View, choose View details and set the App type to Game. As an App it only gets 1 GB of memory.
5. The first start offers to download the game content: ten maps (1 GB) or the full game. A newer release installs over the old one and keeps the content.

On a Switch with homebrew:
1. Unpack the release's Switch zip to the root of the SD card.
2. Hold R while starting any game to open the homebrew menu, and start UT2004 there. The album leaves too little memory.
3. The first start offers to download the game content: ten maps (1 GB) or the full game (3.8 GB, needs 13 GB free). To skip it, copy the `Animations`, `Maps`, `Music`, `Sounds`, `Speech`, `StaticMeshes` and `Textures` folders of a UT2004 install into `switch/ut2004/` first.
4. Optional: for an icon on the HOME Menu, create a forwarder on your own console with a homebrew tool such as [Sphaira](https://github.com/ITotalJustice/sphaira). This project does not provide one.

The web page starts what its address names after the `#`:

| Link | Starts |
|---|---|
| `https://ut2004.dev/#join=<id>` | The server with that link id |
| `https://ut2004.dev/#join=<ip>:<port>` | The server the web master lists at that address |
| `https://ut2004.dev/#map=DM-Rankin` | A map of the content the page has |

While playing, the address becomes the link to the current map or listed server. In the menu, on an unlisted server and while hosting it has no `#` part.

<https://master.ut2004.dev> lists the servers on the web master by game type, with their map and players. Selecting a server with a join link opens it on <https://ut2004.dev>.

A server listed on the web master logs its link as `Join link:` and keeps it across restarts and address changes through `LinkToken` in `[IpDrv.MasterServerLink]` of `UT2004.ini`, as long as its port stays the same. Servers with a copied ini and the same port share a link until one deletes its `LinkToken`.

A server with a domain name can set `ServerDomain=play.example.com` in `[IpDrv.MasterServerLink]`. It advertises the name as the `Domain` server detail. The web master lists the name once its DNS A record is the address the server posts from, and players then join, see and keep the server in their favorites by the name, so it is found again after its address changes. Up to 64 characters, lowercase letters, digits, `-` and `.`.

## Files and logs

| Platform | Settings, saves and `UT2004.log` |
|---|---|
| Windows | the `System` folder the game runs from, or `%LocalAppData%\UT2004\System` when that folder is read-only, as in an install for everyone |
| Linux | `~/.ut2004/System/` (next to the binary with `-nohomedir`) |
| macOS | `~/Library/Application Support/UT2004/System/` (next to the binary with `-nohomedir`) |
| Android | `Android/data/org.ut2004.game/files/UT2004/System/` |
| iOS | `UT2004/System/` in the Files app, On My iPhone or On My iPad |
| Web | the browser's IndexedDB for the page |
| Xbox | `LocalState\UT2004\System` of the app, in the File explorer of the Device Portal |
| Switch | `switch/ut2004/System/` on the SD card |

When an online game freezes or drops, send `UT2004.log` from the host and from the player who saw it. `Long frame` there means the game stalled on that device, `Connection silent` how long nothing arrived from the other side. On the web the browser console shows the same log.

Downloaded game content goes next to that `System` folder. Uninstalling keeps your settings, saves and the downloaded content, delete the folder to remove them.

## Network connections

The game only connects when you use an online feature. These are the defaults in `System/Default.ini`, and all of them can be changed or emptied there.

| What | Where | When |
|---|---|---|
| Community master servers | The masters in `MasterServerList` (port 28902) | The server browser is open, or you host an advertised server |
| Web master | `master.ut2004.dev`, and the STUN and relay servers it names. When the web master names none, the STUN server is `StunServer` in the ini | The same, for servers and clients that use WebRTC. Game data goes through the relay only when a host can't be reached directly. An advertised server tests its WebRTC port through the relay at start, and keeps a connection to the web master open for players to join through when that port is closed |
| Content host | `assets.ut2004.dev` | First launch on Android, iOS, the web, the Xbox and the Switch, and joining a server that uses stock content you do not have |
| Internet Archive | `archive.org` | First start, if you pick the download of the full game |
| Game servers | The server you pick | Joining a game |

The first start makes up a player name and a random stats password, so servers that track stats can list you without a prompt. Turn it off under Settings, Game, if you do not want that. There is no telemetry.

## Licensing

See `NOTICE.md`. In short: Epic's code and content stay Epic's, the files this port added are under the Mozilla Public License 2.0, and third party libraries keep their own licenses (`System/THIRD_PARTY.md`).

Security reports: see `SECURITY.md`.

## Ownership

Unreal, Unreal Tournament, Unreal Tournament 2004 and the Unreal Engine are trademarks or registered trademarks of Epic Games, Inc. The original source code and all game content belong to Epic Games, Inc. or their respective owners. This project is not affiliated with, endorsed by, or sponsored by Epic Games, Inc. Xbox is a trademark of Microsoft Corporation. This project is not affiliated with, endorsed by, or sponsored by Microsoft. Nintendo Switch is a trademark of Nintendo. This project is not affiliated with, endorsed by, or sponsored by Nintendo.

This repository grants no license to the original code or content. Third-party components remain under their own licenses.

I could not reach Epic Games about this project. If you represent Epic Games and have any request or concern about this repository, including a request to take it down, please contact me at contact@ut2004.dev. I will respond promptly and comply with any reasonable request.

## Free of charge

This project is free of charge and is not sold or monetized in any way.
