# Building Osdrop

Every command on this page is run by CI on each pull request. If a step here fails on a fresh
clone, that is a bug — please open an issue.

| Part | Built on | Toolchain |
|------|----------|-----------|
| `core/`, `windows/shared/` | macOS and Windows | CMake ≥ 3.28, Ninja, Clang or MSVC (C++20) |
| `macos/` (Mac, iPhone and iPad apps) | macOS | Xcode 16 or later (Swift 6), XcodeGen |
| `windows/engine`, `windows/input`, `windows/service` | Windows | Visual Studio 2022 or later (MSVC), CMake, Ninja |
| `windows/app` | Windows | .NET 10 SDK |
| `android/` | macOS, Windows or Linux | JDK 17–21, Android SDK 36, NDK 28.2, CMake 3.31 |

## macOS

### Requirements

- macOS 14 Sonoma or later.
- Xcode 16 or later, opened once so it finishes installing components.
- [Homebrew](https://brew.sh).

Install the build tools in a terminal:

```sh
brew install cmake ninja xcodegen uv
```

### Build and test

In a terminal:

```sh
git clone https://github.com/akinalpfdn/osdrop.git
cd osdrop

# Shared core (CMake build + GoogleTest)
cd core
cmake --preset debug
cmake --build --preset debug
ctest --preset debug
cd ..

# Windows libraries that build on every host (GoogleTest)
cd windows
cmake --preset portable
cmake --build --preset portable
ctest --preset portable
cd ..

# Shared core as a Swift package (Swift tests)
swift test

# Menu bar app
cd macos
xcodegen generate
xcodebuild -project Osdrop.xcodeproj -scheme Osdrop -destination 'platform=macOS' \
  -derivedDataPath DerivedData test
open DerivedData/Build/Products/Debug/Osdrop.app
```

The app has no Dock icon; it appears in the menu bar as two half arrows crossing a vertical line.
Its menu opens by itself at the first launch (after the permissions window, when that shows) and
when the app is opened again while it runs. The menu shows the app and core versions, the computers
in this Mac's group, the Macs and PCs nearby that run Osdrop (with **Pair**), and a Quit button. A
pairing opens a window with the code on both computers. The app bundle also carries
`OsdropCaptureGuard` in `Contents/MacOS`, built by the same scheme.

Osdrop finds other computers with Bonjour, so macOS asks for Local Network access the first time
(System Settings › Privacy & Security › Local Network); while it is off, the menu says so and
nothing is found. The identity and the group are stored in the Keychain under
`com.akinalpfdn.osdrop`; the arrangement in the app's preferences.

Osdrop reads and sends input, so it asks for Accessibility access (System Settings › Privacy &
Security › Accessibility); the menu shows a button that opens the right pane. Debug builds have a
**Developer…** menu item with the input tools of Phase 1 and **Mesh…** with this Mac's sessions. Tests that move the real cursor are in a
separate scheme and never run in CI; see [`TESTING.md`](TESTING.md) → Hardware tests.

To work in Xcode, run `xcodegen generate` in `macos/` and open `Osdrop.xcodeproj`. The project is
generated from `macos/project.yml` and is not committed: re-run `xcodegen generate` after pulling
changes or adding files.

### Code signing for local development

The committed configuration signs ad hoc, so any clone builds without an Apple account. macOS
binds privacy permissions such as Accessibility to the code signature, and ad hoc signatures change
on every build, so regular development needs a stable identity. Create
`macos/Config/Signing.local.xcconfig` (it is gitignored):

```
CODE_SIGN_STYLE = Automatic
CODE_SIGN_IDENTITY = Apple Development
DEVELOPMENT_TEAM = <your team ID>
```

Then run `xcodegen generate` again. Maintainers who also publish releases sign Debug builds with
the release identity (`CODE_SIGN_STYLE = Manual`, `CODE_SIGN_IDENTITY = Developer ID Application`),
so a development build and an installed release share the same permissions.

### Formatting and lint

```sh
scripts/format.sh   # apply clang-format and swift-format in place
scripts/lint.sh     # check formatting, run clang-tidy, check UI tokens and translations
```

Besides formatting and clang-tidy (on `core` and `windows/shared`), `lint.sh` fails when a Mac view
or the shell's XAML uses a literal visual value instead of a theme token
(`scripts/check_ui_tokens.sh`), when Swift code uses a localization key that is not in the string
catalog, and when any string lacks its English or Turkish translation
(`scripts/check_localization.py`). `scripts/lint.sh` is exactly what CI runs. Tool versions are
pinned inside it and fetched with `uv` on first use.

## Windows

### Requirements

- Windows 10 22H2 or Windows 11.
- [Visual Studio 2022 or later](https://visualstudio.microsoft.com/) with the
  **Desktop development with C++** workload. It includes MSVC, CMake and Ninja.
- [.NET 10 SDK](https://dotnet.microsoft.com/download/dotnet/10.0).
- [Git for Windows](https://git-scm.com/download/win).
- [uv](https://docs.astral.sh/uv/) for clang-tidy (`winget install astral-sh.uv`).

### Build and test

In a PowerShell command line:

```powershell
git clone https://github.com/akinalpfdn/osdrop.git
cd osdrop

# Allow the repository's helper script for this PowerShell session only.
Set-ExecutionPolicy -Scope Process -ExecutionPolicy Bypass
# Load the Visual Studio x64 compiler environment (also safe inside "Developer PowerShell for VS").
. .\scripts\windows\Enter-DevShell.ps1

# Native engine, input process, service and tests
cd windows
cmake --preset debug
cmake --build --preset debug
ctest --preset debug
python ..\scripts\run_clang_tidy.py windows/build/debug core/src windows/

# WPF shell
cd app
dotnet format Osdrop.slnx --verify-no-changes
dotnet build Osdrop.slnx -c Release
dotnet test --solution Osdrop.slnx -c Release --no-build
dotnet run --project Osdrop.App -c Release
```

The shell shows Osdrop's icon (a screen edge with a half arrow crossing it each way) in the
notification area; it opens no window, except the panel at its first start on the PC and when it is
started again while it runs. A click opens the panel: where the mouse and keyboard are, quick
switches, the group and nearby computers, and the way to Settings; **Mesh…** sits at its bottom in
Debug builds. Right-click the icon to open the panel or Settings, or to quit. Windows may hide new
icons in the overflow menu (the `^` arrow on the taskbar).

The icons in `windows/app/Osdrop.App/Assets` are drawn from the Mac menu bar icon's geometry by
`uvx --with pillow python scripts/windows/make_icons.py`; run it again after changing that icon.

Native binaries land in `windows/build/<preset>/bin/`; .NET builds land in `bin/` folders. The
shell build copies `OsdropEngine.dll`, `OsdropInput.exe`, `OsdropService.exe` and
`OsdropInputTool.exe` from `windows/build/debug/bin` next to `Osdrop.exe`; pass
`-p:OsdropNativeBin=<folder>` to `dotnet build` to take them from another preset.

#### Firewall rule for development builds

Installed builds will get their firewall rule from the installer (Phase 19). A development build
has none, so Windows Defender Firewall asks the first time Osdrop listens, or blocks other
computers silently when nobody answers. Allow the development build on private networks once, in
an administrator PowerShell command line in `windows\app`:

```powershell
New-NetFirewallRule -DisplayName "Osdrop (development)" -Direction Inbound -Action Allow `
  -Profile Private -Program "$PWD\Osdrop.App\bin\Release\net10.0-windows\Osdrop.exe"
```

Remove it with `Remove-NetFirewallRule -DisplayName "Osdrop (development)"`. The network must be
set to Private (Settings › Network & internet › your network › Private network); DNS-SD and the
rule do not apply on Public networks.

#### Input service for development

Other computers control this PC through `OsdropInput`, which `OsdropService` keeps running as
SYSTEM in the signed-in session. `OsdropInput` accepts pipe clients only from its own folder, so
install the service from the shell's output folder, in an administrator PowerShell command line in
`windows\app`:

```powershell
.\Osdrop.App\bin\Release\net10.0-windows\OsdropService.exe --install
```

Run the same command again after rebuilding: it stops the service, points it at the folder and
starts it, so the new `OsdropInput` is used (`--stop` only stops it; `--uninstall` removes it).
Until the service runs, other computers see this PC as not accepting control. Logs are in
`%ProgramData%\Osdrop\logs` (`service.log`, `input.log`).

`OsdropInputTool.exe` in the same folder checks the input process without another computer (quit
Osdrop first: `OsdropInput` serves one client at a time, and Osdrop stays connected):
`stats` prints the hook callbacks' timings, and `capture 15` captures this PC's mouse and keyboard
for up to 15 seconds (Esc ends it; nothing acts on this PC meanwhile), then plays them back here.
`monitor 1600 1000 20` has `OsdropService` add a virtual monitor of that size for 20 seconds; it
needs the Virtual Display Driver, which Osplay and Osdrop's installer install. For a development
build's service to add it, put `MttVDD.inf`, `mttvdd.cat` and `MttVDD.dll` of the release pinned in
`scripts/windows/Build-Installer.ps1` into a `driver` folder next to `OsdropService.exe`.

The engine keeps its state in `%APPDATA%\Osdrop`: the identity and the group sealed with DPAPI for
the signed-in user, and the arrangement as it is. Deleting the folder makes the PC a new computer
that has to be paired again.

### Formatting

`dotnet format` covers C#. C++ and Swift formatting is checked by the macOS CI job; on Windows,
format a C++ file with the pinned version from `scripts/lint.sh`, for example
`uvx clang-format@23.1.3 -i windows\engine\src\capi\engine_capi.cpp`.

## iPhone and iPad

The iOS app is a target of the Mac's project (`macos/OsdropPhone`, with its share extension in
`macos/OsdropPhoneShare`); it builds `core` from the same Swift package. In a terminal, after
`xcodegen generate` in `macos/`:

```sh
cd macos
xcodebuild -project Osdrop.xcodeproj -scheme OsdropPhone \
  -destination 'platform=iOS Simulator,name=iPhone 17' test
```

To run it on a device, add to `macos/Config/Signing.local.xcconfig`:

```
CODE_SIGN_STYLE[sdk=iphoneos*] = Automatic
CODE_SIGN_IDENTITY[sdk=iphoneos*] = Apple Development
```

then build for the device with `-allowProvisioningUpdates`, so Xcode registers the App Group
`group.com.akinalpfdn.osdrop` and creates the development profiles. The app runs on iOS 17 or later,
on iPhone and iPad, and talks to Osdrop 0.2 or later on the computers.

## Android

The phone app needs JDK 17 to 21 (Android Studio's bundled JDK works; Gradle 8.14 does not run on
newer ones), the Android SDK with platform 36, NDK 28.2.13676358 and CMake 3.31.6 (Android Studio ›
SDK Manager › SDK Tools, or `sdkmanager "ndk;28.2.13676358" "cmake;3.31.6"`). The NDK builds `core`
from the same CMake sources for every ABI. In a terminal on macOS, with Android Studio's JDK:

```sh
export JAVA_HOME="/Applications/Android Studio.app/Contents/jbr/Contents/Home"
cd android
./gradlew assembleDebug testDebugUnitTest lintDebug
adb install -r app/build/outputs/apk/debug/app-debug.apk
```

Or open the `android` folder in Android Studio and run on a phone with USB debugging on. The app
runs on Android 12 or later and talks to Osdrop 0.2 or later on the computers; a computer on 0.1
does not see the phone. A debug build cannot update a release build already on the phone (their
signatures differ): uninstall the release first.

## Continuous integration

`.github/workflows/ci.yml` runs on every pull request and every push to `main`. A pull request
runs only the jobs its changes can affect (`scripts/ci_changed_areas.sh`): `core/`, `protocol/` and
`Package.swift` run every job, `macos/` the macOS job, `windows/` and `scripts/windows/` the macOS
job's lint and portable tests and the Windows job, and documentation none. Tooling, CI and any
other file run everything, as does every push to `main`. A skipped job counts as passed for the
required checks. The jobs:

- **macOS** — core build and tests, portable Windows libraries and tests, `scripts/lint.sh`,
  `swift test`, app build and tests.
- **macOS sanitizers** — core tests under AddressSanitizer with UndefinedBehaviorSanitizer, and
  under ThreadSanitizer.
- **Windows** — core, engine, input process and service with MSVC (`/W4 /WX`), all native tests,
  clang-tidy on core and Windows code, `dotnet format` check, shell build with analyzers as errors
  and shell tests (every string loads in English and Turkish).
- **Decoder fuzzing** — every decoder, the crypto parsers, the group and the layout for 30 seconds
  each with libFuzzer, seeded with the protocol fixtures.
