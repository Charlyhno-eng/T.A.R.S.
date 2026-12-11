![T.A.R.S.](assets/tars-banner.png)

# T.A.R.S.

T.A.R.S. is a local voice assistant for Linux X11, with a C11 voice service and a Qt Widgets window in C++17. [LFM3-Omni-2B](https://huggingface.co/LiquidAI/LFM3-Omni-2B-GGUF) is the only model. It transcribes your speech, writes the answer, and reads it aloud. Hold **Ctrl+Tab** to speak, then release to get a response. In the window, **Speak** and **Send** provide the same controls. Use **Cancel** or press **Escape** in the window to stop a recording or response. The **Show last exchange** button below the mascot opens the latest transcript and answer as selectable text.

T.A.R.S. answers simple questions briefly and gives more detail for explanations or complex questions. Its instructions ask it to flag important uncertainty and ask for essential missing information. For longer replies, it starts reading the first sentence or phrase while the rest is still being written.

Open **Paramètres** to switch from French to English. The status card shows the text generation speed in tokens per second while the model writes, then keeps the latest reading visible.

## Requirements

On Ubuntu 24.04 or Linux Mint 22, install the build and audio dependencies. The x86-64 build requires AVX2.

```sh
sudo apt install build-essential cmake qt6-base-dev libx11-dev libpulse-dev libglib2.0-dev libsoup-3.0-dev libjson-c-dev libpango1.0-dev pkg-config ca-certificates
```

## Try it locally

After cloning the repository, build and run T.A.R.S. from its root. CMake downloads the pinned llama.cpp source on the first configuration. The model weights are downloaded from the application.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target tars --parallel 4
./build/tars
```

For a build used on the same machine, add `-DGGML_NATIVE=ON` to the CMake configuration command to enable instructions specific to your CPU. Use `-DGGML_NATIVE=OFF` when building an archive for distribution.

If either model file is missing, click **Télécharger le modèle** (**Download the model** in English). T.A.R.S. downloads the weights and audio projector from Liquid AI’s Hugging Face repository over HTTPS, verifies their SHA-256 checksums, and saves them in the project’s Git-ignored `models/` directory. The two files total about 1.39 GB. If the download is interrupted, finished files are reused when you retry.

Once downloaded, the assistant works offline. The engine maps the model weights directly and starts encoding your speech while the microphone is open. Releasing the key finalizes the stream. If the stream fails, T.A.R.S. transcribes the buffered recording. The engine shuts down after one minute of inactivity, releases audio and network resources and starts again as soon as you open the microphone.

## Install on your desktop

After building, create the Linux archive and install it for your user account. Passing the project’s model directory reuses the download. If you run `install.sh` without it, the same button downloads the model to `${XDG_DATA_HOME:-$HOME/.local/share}/tars/models/`.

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
