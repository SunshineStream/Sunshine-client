<div align="center">
  <img
    src="sunshine-logo.svg"
    alt="Sunshine icon"
    width="256"
  />
  <h1 align="center">Sunshine</h1>
  <h4 align="center">Official Sunshine client for desktop, Android, iOS, tvOS and the original Xbox.</h4>
</div>

<div align="center">
  <a href="https://github.com/SunshineStream/Sunshine-client"><img src="https://img.shields.io/github/stars/SunshineStream/Sunshine-client.svg?logo=github&style=for-the-badge" alt="GitHub stars"></a>
  <a href="https://github.com/SunshineStream/Sunshine-client/actions/workflows/ci.yml?query=branch%3Amaster"><img src="https://img.shields.io/github/actions/workflow/status/SunshineStream/Sunshine-client/ci.yml.svg?branch=master&label=CI%20build&logo=github&style=for-the-badge" alt="GitHub Workflow Status (CI)"></a>
  <a href="https://codecov.io/gh/SunshineStream/Sunshine-client"><img src="https://img.shields.io/endpoint.svg?url=https%3A%2F%2Fapp.lizardbyte.dev%2Fdashboard%2Fshields%2Fcodecov%2FSunshine-client.json&style=for-the-badge&logo=codecov" alt="Codecov"></a>
  <a href="https://sonarcloud.io/project/overview?id=SunshineStream_Sunshine-client"><img src="https://img.shields.io/sonar/quality_gate/SunshineStream_Sunshine-client.svg?server=https%3A%2F%2Fsonarcloud.io&style=for-the-badge&logo=sonarqubecloud&label=sonarcloud" alt="SonarCloud"></a>
</div>

# Overview

The Sunshine client streams games from your Sunshine host. Select a PC to pair or open its app
library. Use a controller, keyboard, or touch navigation where the client supports it.

The client stores its settings in `sunshine-config.toml`, saved hosts in `sunshine-hosts.tsv`, and
logs in `sunshine.log`. Desktop and mobile builds use the `SunshineStream/Sunshine` per-user data
directory. The original Xbox uses Sunshine's title ID `53554E53` and saves in `E:\UDATA\53554E53\`.

- [Desktop](#desktop) (Windows, Linux, and macOS)
- [Android](#android) (phones and Android TV)
- [iOS and tvOS](#ios-and-tvos)
- [Original Xbox](#original-xbox)
- [Screenshots](docs/screenshots.md)

## Desktop

<details>
<summary>Desktop screenshots</summary>

![Sunshine startup on desktop](./docs/images/screenshots/desktop-splash.png)

![Sunshine host browser on desktop](./docs/images/screenshots/desktop-hosts.png)

</details>

The desktop and mobile builds use the SDL3 target `sunshine_client`, with per-user storage and
stream profiles up to 3840×2160 at 120 FPS. Auto codec selection negotiates H.264, HEVC, or AV1 in SDR
according to the host and available FFmpeg decoders. FFmpeg can use D3D11VA or DXVA2 on Windows,
VA-API or CUDA on Linux, VideoToolbox on Apple platforms, and MediaCodec on Android when the
target build and device provide the decoder. Hardware frames are copied into the SDL presentation
path.

For an existing build tree, run the configure preset again to pick up the renamed targets and
`SUNSHINE_` options.

SDL3 supports mapped gamepads and host-driven rumble, motion, touchpad, battery, and LED features
when the device exposes them. Its Steam Controller 2 backport exposes digital trigger clicks and
accepts the controller's haptic output reports through the SDL effect API. TV remotes use
directional navigation. A touch swipe moves focus, a tap chooses the focused item, and a hold
opens its actions. Hold for at least a second to go back.
Select a discovered PC or enter its address in **Add Host**.

On desktop, drag the window edges to resize or use the system maximize control. Menus reflow to
fit the window, and streamed video keeps its aspect ratio. Press **F11** in the menus or
**Ctrl+Alt+Shift+X** during a stream to toggle borderless fullscreen.

### Windows

In CLion, enable the **SDL client (UCRT64)** CMake profile and select **Windows Client**
to build and launch `sunshine_client`. From the UCRT64 shell, use `client-ucrt64`.
The preset downloads the pinned FFmpeg decoder package during configure.

```bash
cmake --preset client-ucrt64
cmake --build --preset client-ucrt64 --parallel
```

The release workflow signs the Windows executable with Azure Artifact Signing.

### Linux and macOS

Use `client` and enable the prebuilt package if you want to use it.

```bash
cmake --preset client -DSUNSHINE_USE_PREBUILT_FFMPEG=ON
cmake --build --preset client --parallel
```

The prebuilt option downloads the LizardByte/build-deps decoder archive pinned in `package-lock.cmake`
and verifies it against the release asset checksum. Set `FFMPEG_PREPARED_BINARIES` to an extracted
target FFmpeg prefix to build offline with that artifact.
Linux distribution uses `packaging/linux/flatpak/dev.lizardbyte.app.SunshineClient.yml`. The Flatpak
uses the decoder archive and grants device access so SDL can use raw HID for advanced controller features.
The release workflow signs, notarizes, and staples the macOS DMG.

## Android

<details>
<summary>Android screenshot</summary>

![Sunshine host browser in portrait on Android](./docs/images/screenshots/android-portrait.png)

</details>

The APK includes Android and Android TV launcher entries. See [Testing on Android and Android TV](docs/test-android.md)
for building, installing on hardware, and running in Android Studio.

## iOS and tvOS

iOS and tvOS use separate SDKs and dependency builds. See [Testing on iPhone and Apple TV](docs/test-apple-mobile.md)
for Xcode setup, development signing, and simulator builds.

## Original Xbox

<details>
<summary>Original Xbox screenshot</summary>

![Sunshine host browser in xemu](./docs/images/screenshots/xbox-hosts.png)

</details>

The Xbox ZIP and ISO include a standalone 128×128 Xbox-format `TitleImage.xbx` and dashboard
artwork. Keep `_resources/artwork/` beside `default.xbe` when installing to the hard drive.
Artwork-enabled XBMC views can pick up `poster.jpg`, `icon.png`, and `fanart-blur.jpg` there.
XBMC-Emustation's Programs view also uses `default.tbn` for the cover and `fanart.jpg` for the
background beside the executable.

The interface takes its compact navigation and PC cards from Moonlight Qt, with a library designed
for a controller and a television. Select a PC to pair or open its apps. Game covers have separate
captions, and an amber focus ring shows which card will open. Running apps carry a **PLAYING** badge.
Missing artwork uses Lucide desktop or gamepad placeholders.
Use the D-pad or left stick to navigate, **A** to select, **B** to go back and **Y** for host or app
actions. Move up from the first PC row to reach Settings, Support and Add Host.
With a keyboard, hold the arrows to navigate, use **Enter** to select, **Esc** to go back, and **M**
for host or app actions. Button hints follow the keyboard or the SDL gamepad driving the interface.
Sunshine shows shortcuts for the last keyboard or connected gamepad used for navigation. Mouse and
touch input leave these shortcuts in place. With no active keyboard or gamepad, the shortcuts are hidden.
Xbox, PlayStation, and GameCube use color glyphs. Switch Pro and Steam Controller (2nd generation)
use white legends. Glyphs vary by model for controls such as the original Xbox White and Black buttons.
Unidentified gamepads use generic glyphs for standard controls, Home, and Share.
**Settings → Input** lists connected gamepads. Open a gamepad's details to see additional buttons
reported by SDL for that model. On desktop and mobile, pair Bluetooth gamepads in the operating
system's settings.
On the hosts page, **Alt + F4** exits the client. **PgUp / PgDn** scroll the log viewer;
hold **Shift** for faster scrolling. **Backspace** dismisses a notification or changes the log pane.

An orange sun marks paired online PCs. A blue sun marks PCs awaiting pairing, and a still ash-gray
sun marks offline PCs. Icons dissolve when a PC changes status. The amber ring shows controller focus.

Settings categories have icons and the detail panel extends beside the page heading, with a fixed help
area above its options so changing values keeps the list in place. Dialogs contain their controller
actions. Number pads use compact centered columns. IPv4 entry has four
sections with fixed periods: three digits advance automatically, and **White / Black** move
between sections. A new digit replaces a section after switching to it; **X** deletes the last digit.
Sunshine hosts on the same local network appear automatically in the host list. Allow local network
access if your device asks. Use **Add Host** to enter an IPv4 address under **Host Address**. Set
**Host Port** separately for a Sunshine instance using a custom HTTP port.

The original Xbox client uses IPv4 for discovery and connections. Desktop, mobile and TV clients
also support IPv6. Enter an IPv6 literal under **IPv6 Address** and include the client interface
index for a link-local address, as in `fe80::20%4`. Set Sunshine's `address_family` to `both` on the host.

Discovery uses the name configured in Sunshine and groups reachable addresses for the same instance
and HTTP port into one tile. A discovered PC disappears when it stops responding. Pair it or save its
address with **Add Host** to keep it in the list when it goes offline.

A host paired with this client can be rediscovered at a different address or port using the server
certificate saved during PIN pairing. Clients with IPv6 support can use a verified alternate address
on a dual-stack LAN if the primary address stops responding. Select **Pair Again** under **Host
Actions** to establish a certificate pin for an older pairing or to trust a replacement certificate.

Connection, pairing and save actions appear after a host address has been entered. **Test Connection**
shows a spinning progress indicator while contacting the PC, then keeps the result visible until dismissed.
The app menu uses checkboxes for **Hide app** and **Set favorite**.

Notifications stack above the footer. Brief confirmations disappear automatically; actionable errors
stay until you press **X** to dismiss the newest card. Connection-test results stay in their dialog,
and settings show their updated values inline.

The layout scales with the output resolution and leaves a five-percent inset for television overscan.
Large libraries scroll to keep the selected game visible. Settings use a category list alongside
options and help for the selected item.

Navigation icons use [Lucide](https://lucide.dev/). CPM downloads the tagged source release declared in
`package-lock.cmake`; the inherited Renovate configuration updates its version.
Only the required SVGs and their license are packaged on the ISO.
No network connection or JavaScript runtime is needed to display the icons on the console.

### Video codec selection

**Settings → Display → Video Codec** defaults to **Auto (Prefer MPEG-2)**. Sunshine tries MPEG-2
when the host advertises it and uses standard automatic negotiation if it is unavailable or the
MPEG-2 handshake fails. Choose **Auto** for standard negotiation, which prefers H.264, then MPEG-2,
then H.263+. You can also select H.264, MPEG-2, or H.263+ directly.
An explicit choice requests only that codec and fails negotiation when it is unavailable.
Sunshine must enable `mpeg2_mode = 2` or `h263p_mode = 2` to advertise the corresponding legacy codec.
These Sunshine protocol extensions are available to any client implementing their negotiation and decoding.

The preference is saved as `streaming.video_codec` in the settings file. The default value is
`"prefer_mpeg2"`. Sunshine also reads the older `streaming.video_decoder` key for compatibility.
`video_codec` takes precedence when both exist.

### Video presentation

**Settings → Display → Video Presentation** defaults to **GPU**, which uses NV2A color conversion and
scaling with automatic software fallback. **Software** combines the decoded video and overlay on the
CPU before displaying each frame. Sunshine keeps your selection in `streaming.gpu_presentation`.

**Settings → Display → GPU Video Buffers** applies to new GPU streams at any resolution. **Auto**
tries three buffers at 720p when the packed source fits a 1280×720 buffer and uses two elsewhere. Choose **2**
to save memory or **3** to pack the next frame while the previous one waits for scanout. If Sunshine
cannot allocate the spare, it uses two buffers. The `streaming.gpu_buffer_count` settings key accepts
`0` (Auto), `2`, and `3`. The stream log reports the number of GPU buffers in use.

With 1080i enabled in the Xbox video settings, **Stream Resolution → 1920×1080** requests a
1920×1080 stream and uses native 1080i output. Sunshine uses a 16-bit RGB framebuffer in this mode
to leave memory for the H.264 decoder.

### Stream audio

Choose **Settings → Audio → Audio Mode** before starting or resuming a stream. **Stereo** keeps
left and right separate and is the default. **Mono** mixes the stereo stream locally and plays the
same signal through both outputs. The selection is saved as `streaming.audio_mode` with a value
of `stereo` or `mono`.

**Play Audio on Xbox** defaults to **On**. Turn it off to skip local audio decoding and playback.
**Play Audio on PC** defaults to **Off**. Turn it on to request playback on the host during the stream.
Saved choices take precedence. To check Xbox audio without a host, use the
[standalone audio probe](experiments/README.md#audio-playback-probe).

### Streaming controls and statistics

The default stream profile is **640×480 at 60 FPS and 3 Mbps**. Saved settings take precedence.
Changing **Settings → Display → Stream Resolution** or **Stream Frame Rate** resets **Stream Bitrate**
to a default calculated with Moonlight Android's resolution factors and pixel-count interpolation,
scaled by the selected FPS and rounded to whole Mbps. At 30 / 60 FPS, the defaults are 1 / 3 Mbps for
640x480, 2 / 3 Mbps for 720x480, 5 / 10 Mbps for 1280x720, and 10 / 20 Mbps for 1920x1080.
Bitrates are displayed in Mbps. You can then adjust **Stream Bitrate** manually; the setting is saved
until resolution or FPS changes again.
These are starting values for image quality and bandwidth, not a guarantee of Xbox decoding performance.

Press **Back/Select + Black + White (LB + RB)** together on any connected controller to open stream
controls. Release the buttons, select a choice with either stick, then press **A** to choose it.
**B** resumes playback. A USB keyboard can open the same menu with **Ctrl + Alt + Shift + Q**;
use **Tab** to cycle through all choices, arrows to select the left wheel, **Enter** to choose, and
**Esc** to go back. Center the sticks and release the buttons before resuming gameplay.
The same shortcut returns to the wheels from the keyboard, logs or exit confirmation.

| Stick | Up       | Right      | Down       | Left                   |
| ----- | -------- | ---------- | ---------- | ---------------------- |
| Left  | Keyboard | Mouse mode | View logs  | Exit                   |
| Right | Guide    | Share      | Screenshot | Enable / disable stats |

**Exit** opens a confirmation dialog: **A / Enter** disconnects, **X / Q** quits the host app and **B / Esc** cancels.
**Disconnect** leaves the application running on the PC; select its pause-marked poster to resume.
Its app action menu also offers **Quit app**. Quitting can lose unsaved progress.

Use **D-pad / left stick** to move around the on-screen keyboard, **A** to type, **X** for Backspace,
**Y** for Space, and **Start** for host Enter. **Right stick click** applies Shift to the next key;
**left stick click** toggles Caps. **White / Black (LB / RB)** move the host text cursor left / right.
**LT** cycles through letters, symbols, and PC keys, including function keys and common shortcuts.
Focus a shortcut to see its combination above the keys. **RT** moves the keyboard between the top
and bottom of the screen; **B** returns to the wheels. Keys use the host's US keyboard layout.
When using a physical keyboard, use **Tab** to change page, **Shift** for one-shot Shift, **Caps Lock**
to toggle Caps, **F2** to move the panel, **Space / Backspace** to send those keys, and **Esc** to return.

**View logs** shows live entries. Scroll upward to read older entries; return to the bottom to follow
new entries. **Guide** and **Share** send their controller buttons to the PC; their behavior depends
on the host's virtual controller and operating system.

Screenshots are saved as BMP files, excluding local menus and statistics. The default folder is
`E:\UDATA\<title-id>\screenshots`. Open **Settings > Storage > Screenshot Folder** to browse drives
and subfolders, select the current folder, or create a new folder with the on-screen keyboard or a
USB keyboard. Press **Start / Enter** to create a folder after entering its name.
**Use default location** restores the default folder. **B / Esc** cancels without changing the destination.

Open a game or app's action menu and choose **Screenshots** to view its captures. The viewer works
offline and shows the newest capture first; use **LB / RB**, left / right or **PgUp / PgDn** to browse,
and **B / Esc** to return. Use **X / Backspace / Delete** to delete the selected image after confirmation.

Screenshots save in the background. A popup shows progress, then the saved path or an error.
The wheels close automatically after screenshot, Guide, Share, statistics and mouse-mode actions.

Mouse mode uses the invoking controller's **left stick** for movement and **A / B** for left / right
clicks. Disable mouse mode through the wheels to use that controller for gameplay again.
Other gamepads and physical keyboards and mice can be used at the same time.

Sunshine streams can use up to 16 SDL-mapped gamepads, depending on what the client hardware can
connect. Modern USB gamepads include Xbox 360, Xbox One and Series, DualShock 4, DualSense,
Switch Pro, and the second-generation Steam Controller with a full-speed USB connection supported
by XBDK.

Open **Settings → Input → Devices** to see connected controllers and saved Bluetooth pairings.
Select **Pair a Bluetooth controller**, put the controller in pairing mode, and choose it when it appears.
The pairing dialog closes and a notification appears once XBDK saves the pairing.
Select a saved device to reconnect or forget it. Reconnect logging is available under **Bluetooth adapter**.
XBDK stores pairings per USB Bluetooth adapter under `E:\xbdk\bluetooth`.

With a slim Xbox Wireless Adapter connected, press the pairing buttons on the adapter and controller.
Paired controllers appear in **Devices** as **Xbox Wireless Controller (Adapter)**, with **Share** in
the name when the controller exposes that button.
Open **Settings → Input → Drivers** to see the pinned Realtek Bluetooth and Microsoft Xbox Wireless
firmware versions and their installation status. Select a driver, then **Review firmware terms** to
read the publisher's terms. Scroll with the shoulder buttons, the right stick, or **Page Up** and
**Page Down**. The triggers or **Shift** with **Page Up** and **Page Down** scroll faster. Check **I
agree to these terms** to enable **Download and install driver**. Use **B** to go back or cancel an active
download. The Xbox needs network access and a correct clock to retrieve the terms and driver.
Sunshine provisions XBDK's shared CA store under `E:\xbdk\certs` at startup and refreshes it when
online. XBDK verifies the firmware files and caches them under `E:\xbdk\drivers`.
Follow the completion notification to reconnect the adapter if needed.

Standard USB boot keyboards and three-button boot mice are supported through Xbox-to-USB adapters
attached to the controller ports. Devices must support HID boot protocol; mouse wheels, extra buttons
and nonstandard gaming devices may not work.

For xemu, open its Monitor with **~** and enter `device_add usb-kbd,id=kbd` or
`device_add usb-mouse,id=mouse` to attach an emulated USB device to an available port.
Remove them with `device_del kbd` and `device_del mouse`. See the
[xemu keyboard setup guide](https://xemu.app/docs/keyboard/) for explicit controller-port selection.

When Sunshine and xemu run on the same PC, prevent Sunshine's virtual controllers from being attached
to xemu. Disable automatic controller binding in **Input**, manually assign the physical controller,
and leave ports used for keyboards or mice unassigned to controllers to avoid USB port conflicts.

Enable **Settings → Display → Performance Stats** for a live panel during playback and additional
performance details in the summary. The panel works with GPU and software presentation, refreshes
once per second, and shows `N/A` for unavailable measurements. It includes measured incoming,
decoded and rendered FPS, video bitrate, timing, frame drops, buffering and the presentation path.
The stream header shows the requested FPS; the three FPS counters show measured rates.
Network latency is round-trip time. Present measures CPU frame preparation and submission,
including any scanout wait.
The stream menu can toggle these statistics for the current session; the saved setting sets the
initial state of the next session.

Video decoding runs on the CPU. Every stream summary reports GPU and software frame counts.
**SOFTWARE FALLBACK USED** includes the reason GPU presentation switched to software, even when
Performance Stats is disabled.

### Build the Xbox client

#### Prerequisites

1. Clone the repository with submodules, or update them after cloning.

   ```bash
   git submodule update --init --recursive
   ```

2. Follow the [XBDK installation instructions](https://github.com/XbFoundry/xbdk#install-and-use-the-sdk)
   to install the host tools and set up the Xbox package repository. Install CMake 3.24 or newer.
   On Windows, use an MSYS2 UCRT64 shell and install
   Sunshine's additional build tools.

   ```bash
   pacman -S --needed diffutils patch mingw-w64-ucrt-x86_64-make
   ```

3. Install the Xbox packages, then activate XBDK in the shell you use for Sunshine builds.

   ```bash
   source "${XDG_DATA_HOME:-$HOME/.local/share}/xbdk/activate.sh"
   xbdk-pacman -Syu \
       xbdk \
       ca-certificates-update \
       driver-firmware \
       ffmpeg \
       jitterentropy \
       libcurl \
       libusbohci \
       lwip \
       openssl \
       sdl \
       sdl_image \
       sdl_ttf \
       xbox-wireless \
       zlib
   xbdk-activate
   ```

   Add `googletest` to the install command to build the Xbox test ISO with `--xbox-coverage`.
   On Linux and macOS, ensure `patch` is available for Sunshine's Xbox adapters. Documentation builds also need Doxygen, Graphviz and Node.js.

CI uses the XBDK setup action to install the same packages. To reproduce a specific package set,
install from a fixed Pacman repository snapshot.

#### Configure

Configure the top-level project with the normal host toolchain. It delegates the Xbox build
to the installed XBDK CMake toolchain, which prepares the runtime and the image packaging tools
inside the build tree. Host tests use the host compiler. The direct Xbox presets use the same
installed toolchain. Builds can find XBDK's default installation from an IDE such as CLion
without activating a shell. On Windows, the default path is relative to the MSYS2 home directory.
For a custom installation, set `SUNSHINE_XBOX_PACKAGE_PREFIX` in a user preset to the package
prefix, such as `C:/dev/xbdk/packages/opt/xbfoundry/xbox`.

Set `XBDK_BUILD_ROOT` to a short absolute path outside the SDK installation if the workspace
path is too long.

For host and Xbox builds, CMake checks whether the compiler supports Clang's `unused-but-set-global` warning. When supported, this warning remains nonfatal for `moonlight-common-c`, whose debug counters are read only by assertions that are disabled in release builds. Other warnings retain the dependency's existing error policy.

```bash
cmake -S . -B cmake-build-release -DBUILD_DOCS=OFF -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_XBOX=ON -DBUILD_NATIVE_CLIENT=OFF
```

Optional Xbox build settings:

| CMake option                       | Default | Purpose                                                                                        |
| ---------------------------------- | ------- | ---------------------------------------------------------------------------------------------- |
| `SUNSHINE_BUILD_VIDEO_EXPERIMENTS` | `OFF`   | Build the standalone [video probes](experiments/README.md).                                    |
| `SUNSHINE_BUILD_AUDIO_EXPERIMENTS` | `OFF`   | Build the standalone [audio playback probe](experiments/README.md#audio-playback-probe).       |
| `SUNSHINE_INPUT_DIAGNOSTICS`       | `OFF`   | Show controller state and event counters. Select Software presentation to see the debug strip. |

Pass these options when configuring. Existing build directories retain cached build options until
explicitly reconfigured.

#### Build

```bash
cmake --build cmake-build-release
```

#### Combined script

This script takes care of everything, except installing the prerequisites.

```bash
./build.sh
```

The default build directory is `cmake-build-release-ucrt64` on Windows and `cmake-build-release` on
Linux and macOS. You can override it or force a clean build:

```bash
./build.sh --build-dir cmake-build-debug
./build.sh --clean
./build.sh cmake-build-custom clean
```

The build script can activate an SDK installed in the default location. If you installed XBDK
elsewhere, activate it in the current shell before building. To launch the same build from
shells outside MSYS2 on Windows, use one of these wrappers.

```bat
build-ucrt64.bat
```

```bash
./build-ucrt64.sh
```

### Dependency compatibility on Xbox

Sunshine uses the installed XBDK libraries and headers for codecs and networking,
and the CMake targets supplied by the SDL and GoogleTest packages. The guest ISO
runs Sunshine's tests and collects coverage. Sunshine registers its boot USB
keyboard and mouse drivers with SDL before initializing gamepad input.

Sunshine opts into XBDK's CPU framebuffer retention before setting the initial
display mode. Its `src/_nxdk_compat` adapters provide wall-clock, sleep,
reentrant string, and pbkit support. Sunshine registers XBDK's
[jitterentropy provider](https://github.com/XbFoundry/xbdk/tree/master/pkgbuilds/jitterentropy)
for packaged OpenSSL. If its runtime health checks reject the timer, OpenSSL
fails to seed or reseed. Original Xbox hardware needs separate entropy validation.

### CLion on Windows

Enable the **Xbox Release (UCRT64)** CMake profile, then select **Xbox - Build and Run in xemu**
from the run configuration menu. **Run** builds `sunshine_xbox` and opens the resulting
`cmake-build-xbox-release-ucrt64/Sunshine.iso` in xemu. To package the ISO on its own, build the
`sunshine_xbox` target. The `sunshine_xbox_executable` target builds the intermediate binary.

Use **Xbox Release with Documentation (UCRT64)** when you also need the documentation.
That profile builds the Xbox client in a child directory and puts the ISO at
`cmake-build-release-ucrt64/xbox/Sunshine.iso`.

For the first xemu launch, you can either run the shared `Setup portable xemu` configuration or run the Windows wrapper manually:

```bat
scripts\setup-xemu.cmd
```

The shared Xbox run configuration builds the ISO before invoking `scripts\run-xemu.cmd` with
the selected CMake build directory. A local run configuration can also set its working directory
to the build output. The launcher uses that directory when no explicit target or `SUNSHINE_XEMU_*`
path override is provided.

The setup script downloads xemu and the emulator support files into `.local/xemu`, then refreshes launcher manifests used by `scripts/run-xemu.sh`. Existing files under `.local/xemu` are preserved by default so a local xemu install or support bundle is not overwritten unless you pass `--force`. The launcher accepts `SUNSHINE_XEMU_BUILD_DIR`, `SUNSHINE_XEMU_ISO_PATH`, `--build-dir <cmake-build-dir>`, `--iso <iso-path>`, or a single positional path that can point at either a build directory or an ISO file. If you do not pass a path, it falls back across available `cmake-build-*` outputs and prefers the newest built ISO.

When xemu runs with its default user-mode network, multicast mDNS traffic is not forwarded reliably, so automatic host discovery may not find your PC. For reliable discovery, launch xemu with `--network tap --tap-ifname <adapter>` or add the host manually from the Xbox UI.

If you only want the emulator without the ROM/HDD support bundle, run:

```bat
scripts\setup-xemu.cmd --skip-support-files
```

> [!NOTE]
> To expose widescreen and HDTV modes in xemu, use
> [Xbox EEPROM Editor](https://github.com/Ernegien/XboxEepromEditor). 1080i streaming is demanding
> on the emulated CPU, especially when using software presentation.

### Guest tests and coverage in xemu

Build the instrumented test disc, set up xemu, and run the tests from the repository root.
On Windows, run these commands in UCRT64 and use `cmake-build-release-ucrt64/xbox` as the Xbox
build directory. Use the `llvm-cov` from the same LLVM installation as Clang.

```bash
bash build.sh --xbox-coverage
bash scripts/setup-xemu.sh
uv sync --locked
uv run --locked python scripts/run-xbox-coverage.py cmake-build-release/xbox
```

The build links XbFoundry's GoogleTest into `SunshineTests.iso` beside the release ISO. This disc
contains the regular unit tests from `tests/unit/` and the Xbox cases in `tests/xbox/guest/`.
Desktop-only cases use platform guards. xemu prints colored GoogleTest output, including a
`[ RUN ]` line as each test starts. The last start line identifies the test that was running
during a crash or hang. The runner collects counters
on the second serial port and pairs them with the coverage notes from the same build. It writes
JUnit, LCOV, and the captured data under `xbox/xemu-coverage/`. Each Xbox toolchain uploads its
reports as CI artifacts. The coverage workflow publishes them to Codecov under `Xbox-guest-xemu-<OS>`.

## Host-native unit tests

The Xbox executable cannot run directly on Windows, macOS, or Linux, so the top-level project builds `test_sunshine` natively while the Xbox binary is built by an internal child configure that uses the XBDK toolchain. Keep Xbox runtime code thin and move logic you want to test into platform-neutral sources that can be linked into `test_sunshine`.

### Windows via MSYS2 UCRT64

From `cmd.exe` in the project root, open a UCRT64 shell using the local MSYS2 installation:

```bat
call scripts\find-msys2.cmd && "%SUNSHINE_MSYS2_SHELL%" -defterm -here -no-start -ucrt64
```

Configure, build, and run the tests from the UCRT64 shell:

```bash
cmake -S . -B cmake-build-host-tests-ucrt64 -G "MinGW Makefiles" \
  -DCMAKE_TOOLCHAIN_FILE=cmake/host-ucrt64-clang.cmake \
  -DBUILD_DOCS=OFF -DBUILD_TESTS=ON -DBUILD_XBOX=OFF -DBUILD_NATIVE_CLIENT=OFF \
  -DCMAKE_BUILD_TYPE=Debug
cmake --build cmake-build-host-tests-ucrt64 --parallel
ctest --test-dir cmake-build-host-tests-ucrt64 --output-on-failure
```

### Linux or macOS

```bash
cmake -S . -B cmake-build-host-tests \
  -DBUILD_TESTS=ON -DBUILD_XBOX=OFF -DBUILD_NATIVE_CLIENT=OFF -DBUILD_DOCS=OFF
cmake --build cmake-build-host-tests --target test_sunshine
ctest --test-dir cmake-build-host-tests --output-on-failure
```

Coverage should come from this host-native test build instead of the cross-compiled Xbox build.

## 📋 Todo

- [ ] Debugger, see https://github.com/abaire/xbdm_gdb_bridge
- [ ] Dolby Digital 5.1 audio output over optical S/PDIF
