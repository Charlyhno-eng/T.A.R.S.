![T.A.R.S.](assets/tars-banner.png)

# T.A.R.S.

T.A.R.S. is a local voice assistant for Linux X11. It uses [Liquid AI’s LFM3-Omni-2B](https://huggingface.co/LiquidAI/LFM3-Omni-2B-GGUF) to transcribe your questions, generate answers, and read them aloud. Hold **Ctrl+Tab** to speak, then release it to send. Press it again to interrupt the response. The shortcut works even when the window is closed.

## Installation

Run these commands from the repository root on Linux Mint 22 or Ubuntu 24.04. AVX2 is required on x86-64.

```sh
sudo apt install build-essential cmake qt6-base-dev libx11-dev libpulse-dev libglib2.0-dev libsoup-3.0-dev libjson-c-dev libpango1.0-dev pkg-config ca-certificates
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target tars --parallel 4
cpack --config build/CPackConfig.cmake -B build
package="TARS-Linux-$(uname -m)"
tar -xzf "build/$package.tar.gz" -C build
"build/$package/install.sh"
```

## Running T.A.R.S.

Launch **T.A.R.S.** from the application menu or from a terminal.

```sh
"${XDG_DATA_HOME:-$HOME/.local/share}/tars/tars" --tray
```

On first launch, use the download button if the model is missing. The interface defaults to French. Use the gear icon to open the settings in the main window. To change the global shortcut, click the shortcut field, press the new combination, then save.

On subsequent logins, T.A.R.S. starts in the system tray. Click the tray icon to open the window, or hold your global shortcut to speak.
