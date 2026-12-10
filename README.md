![T.A.R.S.](assets/tars-banner.png)

# T.A.R.S.

T.A.R.S. is a local voice assistant for Linux X11, built in C++ with Qt. [LFM3-Omni-2B](https://huggingface.co/LiquidAI/LFM3-Omni-2B-GGUF) is the only model. It transcribes your speech, writes the answer, and reads it aloud. Hold **Ctrl+Tab** to speak, then release to get a response. In the window, **Speak** and **Send** provide the same controls. Use **Cancel** or press **Escape** in the window to stop a recording or response. **Show last exchange** opens the latest transcript and answer as selectable text.

T.A.R.S. answers simple questions briefly and gives more detail for explanations or complex questions. For longer replies, it starts reading the first sentence or phrase while the rest is still being written.

Open **Paramètres** to switch from French to English or edit the waiting phrase for either language. T.A.R.S. plays that phrase about 1.1 seconds after you send a question if the spoken answer is still being prepared. The default recordings last under a second and use the same local voice as the answers. Custom recordings are generated in advance and cached locally. The default phrase plays while a custom recording is being prepared.

## Requirements

On Ubuntu 24.04 or Linux Mint 22, install the build and audio dependencies. The x86-64 build requires AVX2.

```sh
sudo apt install build-essential cmake qt6-base-dev libx11-dev libpulse-dev pkg-config ca-certificates
```

## Try it locally

From the repository root, build and run T.A.R.S. Click **Télécharger le modèle** on first launch. The download uses about 1.39 GB in the project's `models/` directory, which Git ignores. Once downloaded, the assistant works offline. The engine maps the model weights directly and starts encoding your speech while the microphone is open. If the stream fails, T.A.R.S. transcribes the buffered recording after release. The engine shuts down after one minute of inactivity and starts again as soon as you open the microphone.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target tars --parallel 4
./build/tars
```

## Install on your desktop

After building, create the Linux archive and install it for your user account. Passing the project’s model directory reuses the download.

```sh
package="TARS-Linux-$(uname -m)"
cpack --config build/CPackConfig.cmake -B build
tar -xzf "build/$package.tar.gz" -C build
"build/$package/install.sh" "$PWD/models"
```

Launch **T.A.R.S.** from your application menu when you want it running. The installed launcher enables the tray icon so **Ctrl+Tab** still works after you close the window. On desktops with a StatusNotifier tray, closing the window releases the graphical interface while the shortcut and tray icon stay available. Click the tray icon or launch T.A.R.S. again to reopen the window. To keep it in your dock, pin it yourself. To take it out, unpin it and use **Quitter** in the tray menu.

To uninstall, quit T.A.R.S. and run the following command. Downloaded models are kept.

```sh
"${XDG_DATA_HOME:-$HOME/.local/share}/tars/install.sh" --uninstall
```
