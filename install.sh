#!/usr/bin/env bash
# Per-user Vein installer. Define everything before the final call so that
# an interrupted curl | bash cannot run a partially downloaded function.
set -euo pipefail

fail() {
    printf 'vein: %s\n' "$*" >&2
    exit 1
}

download() {
    curl -qfsSL --proto '=https' --proto-redir '=https' --retry 3 --connect-timeout 20 \
        --max-time 180 "$1" -o "$2" || fail "Download failed for $1. Check the release tag and network."
}

fetch_release() {
    local tag=$1 asset=vein-linux-x86_64
    local base=https://github.com/ll931217/vein/releases
    if [[ -n $tag ]]; then
        base="$base/download/$tag"
    else
        base="$base/latest/download"
    fi
    command -v curl >/dev/null || fail 'Install curl to download a release.'
    command -v sha256sum >/dev/null || fail 'Install GNU coreutils for SHA-256 verification.'
    printf 'Downloading Vein %s for Linux x86-64...\n' "${tag:-latest}"
    download "$base/$asset.sha256" "$stage/checksum"
    local -a records
    mapfile -t records < "$stage/checksum"
    [[ ${#records[@]} == 1 && ${records[0]} =~ ^[a-f0-9]{64}\ \ vein-linux-x86_64$ ]] ||
        fail 'Invalid checksum file. Expected one SHA-256 entry for vein-linux-x86_64.'
    download "$base/$asset" "$stage/vein"
    (cd "$stage" && printf '%s  vein\n' "${records[0]:0:64}" | sha256sum -c --quiet -) ||
        fail 'Checksum mismatch. The installed version was left untouched.'
}

runtime_help() {
    cat >&2 <<'HELP'
Vein could not start. Check the loader error above and your system libraries.
  Arch Linux:     sudo pacman -S --needed gtk3 libdbusmenu-gtk3 libpulse i3-wm
  Ubuntu 24.04:   sudo apt install libgtk-3-0t64 libdbusmenu-gtk3-4 libpulse-mainloop-glib0 i3-wm
For other distributions, install equivalent packages or build from source.
HELP
    exit 1
}

main() {
    local tag='' source_path='' version
    case ${1:-} in
        -h|--help)
            cat <<'HELP'
Usage: bash install.sh [--version v0.1.0 | --local PATH]
Install the latest Vein release into ~/.local/bin, without sudo or i3 edits.
  --version TAG    Download an exact release tag such as v0.1.0.
  --local PATH     Use a trusted local build instead of downloading a release.
  --help           Show this help.
HELP
            return ;;
        --version)
            [[ $# == 2 && ${2:-} =~ ^v[0-9]+\.[0-9]+\.[0-9]+$ ]] || fail 'Expected --version vX.Y.Z.'
            tag=$2 ;;
        --local)
            [[ $# == 2 && -f ${2:-} ]] || fail 'Expected --local PATH to a trusted Vein build.'
            source_path=$2 ;;
        *) (( $# == 0 )) || fail 'Unknown option. Run bash install.sh --help.' ;;
    esac

    [[ ${HOME:-} == /* ]] || fail 'Set HOME to an absolute path.'
    [[ $(uname -sm) == 'Linux x86_64' ]] || fail 'Vein requires x86-64 Linux.'
    local bin=$HOME/.local/bin panel=$HOME/.local/bin/vein-panel
    if [[ -L $bin/vein || ( -e $bin/vein && ! -f $bin/vein ) ]]; then
        fail "Move the existing $bin/vein aside before installing."
    fi
    if [[ -L $panel ]]; then
        [[ $(readlink -- "$panel") == vein ]] || fail "Move the existing $panel link aside before installing."
    elif [[ -e $panel && ! -f $panel ]]; then
        fail "Move the existing $panel aside before installing."
    fi

    # Keep staging on the same filesystem to publish with atomic renames.
    mkdir -p -- "$bin"
    stage=$(mktemp -d "$bin/.vein.XXXXXXXX")
    trap 'rm -rf -- "$stage"' EXIT
    if [[ -n $source_path ]]; then
        cp -- "$source_path" "$stage/vein"
    else
        fetch_release "$tag"
    fi
    chmod 755 "$stage/vein"
    version=$("$stage/vein" --version </dev/null) || runtime_help
    [[ $version =~ ^vein\ [0-9]+\.[0-9]+\.[0-9]+$ ]] || fail 'Unexpected Vein version response.'
    [[ -z $tag || $version == "vein ${tag#v}" ]] || fail "Expected $tag, received $version."

    # Existing i3 shortcuts may call the old standalone control center.
    ln -s vein "$stage/vein-panel"
    if [[ -f $panel && ! -L $panel ]]; then
        ln -T -- "$panel" "$panel.before-vein" ||
            fail "Cannot back up $panel. Move it aside and retry."
        printf 'Saved the existing panel at %s.before-vein\n' "$panel"
    fi
    mv -fT -- "$stage/vein" "$bin/vein"
    mv -fT -- "$stage/vein-panel" "$panel"

    printf 'Installed %s at %s/vein\n' "$version" "$bin"
    if ! command -v i3-msg >/dev/null; then
        printf 'Install i3 (i3-wm) to use Vein on X11.\n' >&2
    fi
    if ! command -v python3 >/dev/null; then
        printf 'Python 3 is optional for device, network and usage integrations.\n' >&2
    fi
    cat <<'HELP'
Start Vein in your i3 session with ~/.local/bin/vein.
For automatic startup and a panel shortcut, add these lines to ~/.config/i3/config
after removing conflicting bar or Super+B bindings:

  exec_always --no-startup-id $HOME/.local/bin/vein
  bindsym $mod+b exec --no-startup-id $HOME/.local/bin/vein panel

If Vein is already running, restart it to use the new build.
HELP
}

{ main "$@"; }
