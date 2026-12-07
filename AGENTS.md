# T.A.R.S.

Assistant vocal local pour Linux X11, écrit en C++17 avec Qt Widgets, en français par défaut et disponible en anglais. Maintenir Ctrl+Tab enregistre le micro et relâcher le raccourci lance la transcription et joue une phrase d’attente. La fenêtre fournit le téléchargement, les paramètres et l’état de l’assistant.

- `src/main.cpp` relie l’interface à la zone de notification, à PulseAudio pour la capture et la lecture, et à llama.cpp sur la boucle locale. LFM3-Omni-2B transcrit la question, formule la réponse et la lit avec la voix `male`. Chaque segment audio est mis en mémoire avant sa lecture, qui peut se dérouler en parallèle de la synthèse du segment suivant. Les fichiers `assets/waiting-*.f32le` contiennent les phrases d’attente par défaut préenregistrées avec cette voix. Les phrases personnalisées sont synthétisées hors conversation et mises en cache localement.
- `src/interface.cpp` compose la fenêtre Qt autour du robot `assets/tars-mascot.png`, affiche les états de l’assistant et enregistre la langue et la phrase d’attente avec QSettings. `assets/tars-banner.png` illustre le README.
- `src/shortcut.cpp` implémente le raccourci global X11. `src/model.cpp` télécharge et vérifie les deux GGUF officiels de LFM3-Omni-2B sous `models/`. Git ignore les modèles.
- Compiler via `cmake -S . -B build -DCMAKE_BUILD_TYPE=Release`, puis `cmake --build build --target tars --parallel 4`. Lancer `./build/tars`.
- Exporter via `cpack --config build/CPackConfig.cmake -B build`. Le script `packaging/install.sh` installe ou désinstalle le lanceur utilisateur. La zone de notification s’active au lancement avec `--tray`.
- Conserver les visuels dans `assets/` et mettre à jour ce fichier lorsque l’architecture ou les capacités changent.
