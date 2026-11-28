#!/usr/bin/env bash
set -euo pipefail
APP_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
INSTALL_USER="${SUDO_USER:-$(id -un)}"
if [[ "$INSTALL_USER" == root || ! "$INSTALL_USER" =~ ^[a-zA-Z_][a-zA-Z0-9_-]*\$?$ ]]; then
    echo 'Execute como utilizador normal (com acesso a sudo), não como root.' >&2
    exit 1
fi
USER_HOME="$(getent passwd "$INSTALL_USER" | cut -d: -f6)"
as_user() {
    if [[ $(id -u) == 0 ]]; then
        sudo -H -u "$INSTALL_USER" "$@"
    else
        "$@"
    fi
}
sudo -n true 2>/dev/null || sudo -v
# A session must not lose its monitor or change helper halfway.
if grep -Eqs '"current"[[:space:]]*:[[:space:]]*\{' "$APP_DIR/cp-coach-blocker.json"; then
    echo 'Há uma sessão em curso. Termine-a e feche o CP Coach antes de instalar.' >&2
    exit 1
fi
if command -v apt-get >/dev/null; then
    if sudo apt-get update; then
        missing() {
            local package
            MISSING=()
            for package in "$@"; do
                if [[ "$(dpkg-query -W -f='${Status}' "$package" 2>/dev/null || true)" != 'install ok installed' ]]; then
                    MISSING+=("$package")
                fi
            done
            ((${#MISSING[@]}))
        }
        # python3 is only for uninstall.sh's recovery steps.
        if missing cmake ninja-build g++ nlohmann-json3-dev libsqlite3-dev libssl-dev libcpp-httplib-dev nftables wmctrl python3; then
            sudo apt-get install -y --no-install-recommends "${MISSING[@]}" || echo 'Nem todos os pacotes foram instalados; a continuar.' >&2
        fi
        # Apart, so that a release without these still gets the rest and opens in the browser.
        if missing qt6-base-dev qt6-webengine-dev qt6-webengine-dev-tools libqt6webenginecore6-bin libgl1-mesa-dev; then
            sudo apt-get install -y --no-install-recommends "${MISSING[@]}" || echo 'Qt WebEngine não foi instalado; o CP Coach abrirá no navegador.' >&2
        fi
    else
        echo 'Não foi possível atualizar o apt; a continuar com as dependências existentes.' >&2
    fi
fi
BUILD_DIR="$APP_DIR/build-release"
if ! as_user cmake -S "$APP_DIR" -B "$BUILD_DIR" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF ||
    ! as_user cmake --build "$BUILD_DIR"; then
    echo 'Falha ao compilar o CP Coach; nada foi instalado. Veja os erros acima.' >&2
    exit 1
fi
# Stop this folder's idle program so that the next launch starts the new one: the Python version
# before this one (by its working folder or script path) and any build in this folder (by its executable).
for pid in $(pgrep -u "$INSTALL_USER" -f '^[^ ]*python[0-9.]*( -[^ ]+)* [^ ]*cp-coach\.py( |$)' || true); do
    if [[ "$(readlink "/proc/$pid/cwd" 2>/dev/null)" == "$APP_DIR" ]] || tr '\0' '\n' <"/proc/$pid/cmdline" 2>/dev/null | grep -Fxq "$APP_DIR/cp-coach.py"; then
        kill "$pid" 2>/dev/null || true
    fi
done
for pid in $(pgrep -u "$INSTALL_USER" -x 'cp-coach|cp-coach-monito' || true); do
    if [[ "$(readlink "/proc/$pid/exe" 2>/dev/null)" == "$APP_DIR"/* ]]; then
        kill "$pid" 2>/dev/null || true
        # The monitor takes a moment to leave; a launch must not find it still there.
        for _ in {1..50}; do
            [[ -e "/proc/$pid" ]] || break
            sleep 0.1
        done
    fi
done
if ! command -v visudo >/dev/null; then
    echo 'visudo não encontrado. Instale sudo antes de configurar o bloqueador.' >&2
    exit 1
fi
sudo install -d -o root -g root -m 755 /usr/local/lib/cp-coach
sudo install -d -o root -g root -m 755 /var/lib/cp-coach
sudo install -o root -g root -m 755 "$BUILD_DIR/cp-coach-hosts-helper" /usr/local/lib/cp-coach/cp-coach-hosts-helper
RULE="$(mktemp)"
trap 'rm -f -- "$RULE"' EXIT
printf '%s ALL=(root) NOPASSWD: /usr/local/lib/cp-coach/cp-coach-hosts-helper apply, /usr/local/lib/cp-coach/cp-coach-hosts-helper apply-strict, /usr/local/lib/cp-coach/cp-coach-hosts-helper refresh, /usr/local/lib/cp-coach/cp-coach-hosts-helper remove, /usr/local/lib/cp-coach/cp-coach-hosts-helper finish, /usr/local/lib/cp-coach/cp-coach-hosts-helper interrupt, /usr/local/lib/cp-coach/cp-coach-hosts-helper journal, /usr/local/lib/cp-coach/cp-coach-hosts-helper watch, /usr/local/lib/cp-coach/cp-coach-hosts-helper status, /usr/local/lib/cp-coach/cp-coach-hosts-helper strict-status\n' "$INSTALL_USER" > "$RULE"
if ! sudo visudo -qcf "$RULE"; then
    echo 'Falha: regra sudo inválida; não foi instalada.' >&2
    exit 1
fi
sudo install -o root -g root -m 440 "$RULE" /etc/sudoers.d/cp-coach
if ! sudo visudo -qcf /etc/sudoers.d/cp-coach; then
    echo 'Falha: a regra sudo instalada não passou a validação. Verifique /etc/sudoers.d/cp-coach.' >&2
    exit 1
fi
# A path as one argument of a desktop entry's Exec line.
exec_quoted() {
    local value="$1"
    value="${value//\\/\\\\}"
    value="${value//\"/\\\"}"
    value="${value//\`/\\\`}"
    value="${value//\$/\\\$}"
    value="${value//%/%%}"
    printf '"%s"' "$value"
}
LAUNCHER="$(exec_quoted "$BUILD_DIR/cp-coach")"
as_user install -d "$USER_HOME/.local/share/applications" "$USER_HOME/.config/autostart"
as_user tee "$USER_HOME/.local/share/applications/cp-coach.desktop" >/dev/null <<DESKTOP
[Desktop Entry]
Type=Application
Name=CP Coach
Comment=CP Tools e controlo local de IA
Exec=$LAUNCHER
Icon=cp-coach
StartupWMClass=cp-coach
Terminal=false
Categories=Education;Development;
DESKTOP
as_user tee "$USER_HOME/.config/autostart/cp-coach-monitor.desktop" >/dev/null <<DESKTOP
[Desktop Entry]
Type=Application
Name=CP Coach — retomar monitorização
Exec=$LAUNCHER --resume-only
Icon=cp-coach
Terminal=false
X-GNOME-Autostart-enabled=true
DESKTOP
as_user chmod 644 "$USER_HOME/.local/share/applications/cp-coach.desktop" "$USER_HOME/.config/autostart/cp-coach-monitor.desktop"
as_user install -D -m 644 "$APP_DIR/cp-coach.svg" "$USER_HOME/.local/share/icons/hicolor/scalable/apps/cp-coach.svg"
as_user install -D -m 644 "$APP_DIR/cp-coach.png" "$USER_HOME/.local/share/icons/hicolor/256x256/apps/cp-coach.png"
if command -v gtk-update-icon-cache >/dev/null; then
    as_user gtk-update-icon-cache -f -t "$USER_HOME/.local/share/icons/hicolor" >/dev/null 2>&1 || true
fi
echo "Instalação concluída. Abra CP Coach no menu ou execute: \"$BUILD_DIR/cp-coach\""
