![T.A.R.S.](assets/tars-banner.png)

# T.A.R.S.

T.A.R.S. is a local voice assistant for Linux X11. It uses [Liquid AI’s LFM3-Omni-2B](https://huggingface.co/LiquidAI/LFM3-Omni-2B-GGUF) to transcribe your questions, generate answers, and read them aloud. Hold **Ctrl+Tab** to speak, then release it to send. Press it again to interrupt the response. The shortcut works even when the window is closed.

Ask follow-up questions during the same app session. T.A.R.S. keeps recent completed exchanges in memory and drops the oldest ones as the model’s context fills. After two minutes of inactivity, it unloads the model. Your next question reloads the model and can still use those exchanges. Quitting the app clears the conversation.

## 1. Install the prerequisites

Run these commands from the repository root on Linux Mint 22 or Ubuntu 24.04. AVX2 is required on x86-64.

```sh
sudo apt update
sudo apt install build-essential cmake qt6-base-dev libx11-dev libpulse-dev libglib2.0-dev libsoup-3.0-dev libjson-c-dev libpango1.0-dev pkg-config ca-certificates
```

## 2. Build and run locally

Build T.A.R.S. from the repository root.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target tars --parallel 4
```

Run the local build.

```sh
./build/tars
```

On first launch, click **Télécharger le modèle** (**Download the model**) to download about 1.4 GB into `models/`. The interface defaults to French. Use the gear icon to change the language or global shortcut in the main window.

## 3. Install T.A.R.S. in the application menu

After building, stop the local copy with **Ctrl+C** if it is still running. If T.A.R.S. is already running from the application menu, choose **Quit** in the tray before updating it. Run the same command for an initial install or an update. The installed app uses the model files in this checkout’s `models/` directory.

```sh
cmake --install build --prefix "$PWD/build/desktop" && ./build/desktop/install.sh "$PWD/models"
```

Open **T.A.R.S.** from the application menu. On subsequent logins, T.A.R.S. starts in the system tray. Click the tray icon to open the window, or hold your global shortcut to speak.
