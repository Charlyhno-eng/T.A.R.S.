#!/bin/sh
set -eu

bundle=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
data=${XDG_DATA_HOME:-"$HOME/.local/share"}
config=${XDG_CONFIG_HOME:-"$HOME/.config"}
app="$data/tars"
launcher="$data/applications/tars.desktop"
autostart="$config/autostart/tars.desktop"

# Exec has its own quoting rules on top of the desktop file's string escaping.
executable=$(printf '%s' "$app/tars" | sed -e 's/\\/\\\\\\\\/g' -e 's/["`$]/\\\\&/g' -e 's/%/%%/g')

if [ "$#" -eq 1 ] && [ "$1" = "--uninstall" ]; then
    if [ -f "$autostart" ] && grep -Fxq "Exec=\"$executable\" --background" "$autostart"; then
        rm -- "$autostart"
    fi
    rm -f -- "$launcher" "$app/tars" "$app/bin/llama-server" "$app/tars-mascot.png" "$app/tray-icon.argb" \
        "$app/LICENSE" "$app/LICENSE.llama.cpp" "$app/LICENSE.cpp-httplib" "$app/install.sh" "$app/bin/tars-window"
    rmdir -- "$app/bin" "$app" 2>/dev/null || true
    printf 'T.A.R.S. has been uninstalled. Downloaded models are kept.\n'
    exit 0
fi

if [ "$#" -gt 1 ] || { [ "$#" -eq 1 ] && [ ! -d "$1" ]; }; then
    printf 'Usage: %s [models-directory | --uninstall]\n' "$0" >&2
    exit 1
fi

if [ "$#" -eq 1 ]; then
    models=$(CDPATH= cd -- "$1" && pwd -P)
    if [ -e "$app/models" ] || [ -L "$app/models" ]; then
        if [ "$(realpath -- "$app/models")" != "$models" ]; then
            printf 'T.A.R.S. already uses %s.\n' "$app/models" >&2
            exit 1
        fi
    else
        mkdir -p -- "$app"
        ln -s -- "$models" "$app/models"
    fi
fi

install -Dm755 -- "$bundle/tars" "$app/tars"
install -Dm755 -- "$bundle/bin/llama-server" "$app/bin/llama-server"
install -Dm755 -- "$bundle/bin/tars-window" "$app/bin/tars-window"
install -Dm644 -- "$bundle/tars-mascot.png" "$app/tars-mascot.png"
install -Dm644 -- "$bundle/tray-icon.argb" "$app/tray-icon.argb"
install -Dm644 -- "$bundle/LICENSE" "$app/LICENSE"
install -Dm644 -- "$bundle/LICENSE.llama.cpp" "$app/LICENSE.llama.cpp"
install -Dm644 -- "$bundle/LICENSE.cpp-httplib" "$app/LICENSE.cpp-httplib"
install -Dm755 -- "$bundle/install.sh" "$app/install.sh"
mkdir -p -- "$data/applications"
mkdir -p -- "$config/autostart"

icon=$(printf '%s' "$app/tars-mascot.png" | sed 's/\\/\\\\/g')
cat > "$launcher" <<DESKTOP
[Desktop Entry]
Type=Application
Name=T.A.R.S.
Comment=Assistant vocal local en français
Exec="$executable" --tray
Icon=$icon
Terminal=false
Categories=Utility;
Keywords=TARS;assistant;voix;
StartupWMClass=tars
DESKTOP

if [ ! -e "$autostart" ]; then
    cat > "$autostart" <<DESKTOP
[Desktop Entry]
Type=Application
Name=T.A.R.S.
Comment=Assistant vocal local en arrière-plan
Exec="$executable" --background
Icon=$icon
Terminal=false
DESKTOP
fi

printf 'T.A.R.S. est installé. Lancez-le depuis le menu des applications.\n'
