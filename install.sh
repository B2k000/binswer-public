#!/bin/sh
set -eu

if [ "$#" -gt 1 ] || { [ "$#" -eq 1 ] && [ "$1" != "--build-only" ]; }; then
    printf 'Usage: %s [--build-only]\n' "$0" >&2
    exit 2
fi

project=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
build="$project/build"
app_id=de.binswer.Browser

if ! pkg-config --exists 'gtk4 >= 4.22' webkitgtk-6.0; then
    printf 'GTK 4.22+ and WebKitGTK 6.0 are required. See README.md.\n' >&2
    exit 1
fi

mkdir -p "$build"
temporary=$(mktemp -d "$build/.build.XXXXXX")
trap 'rm -rf -- "$temporary"' EXIT
trap 'exit 1' HUP INT TERM
glib-compile-resources "$project/assets/binswer.gresource.xml" --sourcedir="$project/assets" \
    --generate-source --target="$temporary/resources.c"
# pkg-config returns compiler and linker flags as separate words.
# shellcheck disable=SC2046
"${CC:-cc}" -std=c17 -O2 -s -Wall -Wextra -ffile-prefix-map="$project=." "$project/src/binswer.c" "$temporary/resources.c" \
    -o "$temporary/binswer" $(pkg-config --cflags --libs gtk4 webkitgtk-6.0)
mv -f -- "$temporary/binswer" "$build/binswer"
if [ "$#" -eq 1 ]; then
    printf '%s\n' "$build/binswer"
    exit 0
fi

bin_dir=${BINSWER_BIN_DIR:-"$HOME/.local/bin"}
data_dir=${XDG_DATA_HOME:-"$HOME/.local/share"}
case $bin_dir in
    /*) ;;
    *) printf 'BINSWER_BIN_DIR must be an absolute path.\n' >&2; exit 2 ;;
esac
case $bin_dir in
    *'
'*) printf 'BINSWER_BIN_DIR must not contain a line break.\n' >&2; exit 2 ;;
esac

applications="$data_dir/applications"
icons="$data_dir/icons/hicolor/scalable/apps"
install -d -- "$bin_dir" "$applications" "$icons"
executable="$bin_dir/binswer"
escaped=$(printf '%s' "$executable" | sed -e 's/\\/\\\\\\\\/g' -e 's/["`$]/\\\\&/g' -e 's/%/%%/g')
while IFS= read -r line; do
    case $line in
        Exec=*) printf 'Exec="%s"\n' "$escaped" ;;
        *) printf '%s\n' "$line" ;;
    esac
done < "$project/$app_id.desktop" > "$temporary/$app_id.desktop"

if command -v desktop-file-validate >/dev/null 2>&1; then
    desktop-file-validate "$temporary/$app_id.desktop"
fi
install -m 0755 -- "$build/binswer" "$executable"
install -m 0644 -- "$project/assets/duck.svg" "$icons/$app_id.svg"
install -m 0644 -- "$temporary/$app_id.desktop" "$applications/$app_id.desktop"
if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database "$applications"
fi
printf 'Installed binswer at %s\n' "$executable"
