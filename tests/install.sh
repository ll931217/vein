#!/usr/bin/env bash
# Exercise the public install command without touching the network or real home.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
export HOME="$tmp/test user"
export FIXTURES="$tmp/release"
export PATH="$tmp/mock:$PATH"
asset=vein-linux-x86_64
bin=$HOME/.local/bin
mkdir -p "$tmp/mock" "$FIXTURES"
cat > "$tmp/mock/curl" <<'MOCK'
#!/usr/bin/env bash
set -eu
url='' dest=''
while (($#)); do
    case $1 in
        https://*) url=$1 ;;
        -o|--output) shift; dest=$1 ;;
    esac
    shift
done
echo "$url" >> "$FIXTURES/requests"
cp "$FIXTURES/${url##*/}" "$dest"
MOCK
chmod +x "$tmp/mock/curl"
cat > "$FIXTURES/$asset" <<'MOCK'
#!/usr/bin/env bash
set -eu
[[ $1 == --version ]]
printf 'vein 0.1.0\n'
MOCK
(cd "$FIXTURES" && sha256sum "$asset" > "$asset.sha256")

reject() {
    if bash install.sh "$@" >"$tmp/log" 2>&1; then
        printf 'Unexpected success with arguments %s\n' "$*" >&2
        exit 1
    fi
    cmp "$bin/vein" "$tmp/original"
    [[ $(readlink "$bin/vein-panel") == vein ]]
    ! compgen -G "$bin/.vein.*" >/dev/null || exit 1
}

bash install.sh --help >/dev/null
[[ ! -e $bin ]]
# A truncated script piped from curl must never start the install.
sed '$d' install.sh | bash
[[ ! -e $bin ]]
bash -s < install.sh > "$tmp/log"
grep -Fqx "https://github.com/ll931217/vein/releases/latest/download/$asset" "$FIXTURES/requests"
grep -Fqx "https://github.com/ll931217/vein/releases/latest/download/$asset.sha256" "$FIXTURES/requests"
[[ -x $bin/vein && $(readlink "$bin/vein-panel") == vein ]]
[[ $("$bin/vein" --version) == 'vein 0.1.0' ]]
cp "$bin/vein" "$tmp/original"
bash -s -- --version v0.1.0 < install.sh > "$tmp/log"
grep -Fqx "https://github.com/ll931217/vein/releases/download/v0.1.0/$asset" "$FIXTURES/requests"
reject --version v0.1.1
reject --version '../wrong'
reject --unknown
reject --local
reject --local "$tmp/no-file"
reject --local "$bin/vein" --version v0.1.0
# The compromised payload would leave a marker if run before verification.
printf 'touch %q\n' "$FIXTURES/executed" >> "$FIXTURES/$asset"
reject
[[ ! -e $FIXTURES/executed ]]
cp "$tmp/original" "$FIXTURES/$asset"
(cd "$FIXTURES" && sha256sum "$asset" "$asset" > "$asset.sha256")
reject
printf '%064d  ../bad\n' 0 > "$FIXTURES/$asset.sha256"
reject
rm "$FIXTURES/$asset.sha256"
reject
printf '#!/bin/bash\nexit 88\n' > "$tmp/mock/curl"
printf '#!/bin/bash\nexit 127\n' > "$tmp/broken"
reject --local "$tmp/broken"
sed 's/0\.1\.0/0.1.1/' "$tmp/original" > "$tmp/local build"
bash install.sh --local "$tmp/local build" > "$tmp/log"
[[ $("$bin/vein" --version) == 'vein 0.1.1' ]]
# Migrate the previous standalone control center without losing the original.
rm "$bin/vein-panel"
printf 'legacy binary\n' > "$bin/vein-panel"
bash install.sh --local "$tmp/original" > "$tmp/log"
grep -Fxq 'legacy binary' "$bin/vein-panel.before-vein"
[[ $(readlink "$bin/vein-panel") == vein ]]
rm "$bin/vein-panel"
ln -s "$tmp/original" "$bin/vein-panel"
if bash install.sh --local "$tmp/local build" > "$tmp/log" 2>&1; then
    echo 'Overwrote unrelated panel symlink' >&2
    exit 1
fi
[[ $(readlink "$bin/vein-panel") == "$tmp/original" ]]
cmp "$tmp/original" "$bin/vein"
[[ ! -e $HOME/.config ]]
echo 'Installer tests passed.'
