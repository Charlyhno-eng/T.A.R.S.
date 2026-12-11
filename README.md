![T.A.R.S.](assets/tars-banner.png)

# T.A.R.S.

T.A.R.S. est un assistant vocal local pour Linux X11. Il utilise [LFM3-Omni-2B de Liquid AI](https://huggingface.co/LiquidAI/LFM3-Omni-2B-GGUF) pour transcrire vos questions, générer les réponses et les lire à voix haute. Maintenez **Ctrl+Tab** pour parler, puis relâchez pour envoyer. Le raccourci fonctionne même quand la fenêtre est fermée.

## Installation

Depuis la racine du dépôt, sur Linux Mint 22 ou Ubuntu 24.04 (AVX2 requis sur x86-64).

```sh
sudo apt install build-essential cmake qt6-base-dev libx11-dev libpulse-dev libglib2.0-dev libsoup-3.0-dev libjson-c-dev libpango1.0-dev pkg-config ca-certificates
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target tars --parallel 4
cpack --config build/CPackConfig.cmake -B build
package="TARS-Linux-$(uname -m)"
tar -xzf "build/$package.tar.gz" -C build
"build/$package/install.sh"
```

## Exécution

Lancez **T.A.R.S.** depuis le menu des applications ou dans un terminal.

```sh
"${XDG_DATA_HOME:-$HOME/.local/share}/tars/tars" --tray
```

Au premier lancement, cliquez sur **Télécharger le modèle** si nécessaire. Aux prochaines ouvertures de session, T.A.R.S. démarre dans la zone de notification du tableau de bord. Cliquez sur l’icône pour afficher la fenêtre ou maintenez **Ctrl+Tab** pour parler directement.
