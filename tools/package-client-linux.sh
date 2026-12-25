#!/usr/bin/env bash
# Builds the Linux client archive of a release (the native client for PengVIn) from built files:
#   tools/package-client-linux.sh <version> <vimp> <libvimp_mod.so> <vimp-linux-helper> <vimp-linux-nui> <mod.toml> <cs dir> <v8 dir|-> [out]
#   tools/package-client-linux.sh 0.3.5 target/release/vimp linux/vimp-mod/target/release/libvimp_mod.so \
#       build/linux/vimp-linux-helper build/linux/vimp-linux-nui linux/vimp-mod/mod.toml build/cs build/v8 dist
# <cs dir> holds the client C# API (dotnet build dotnet/CitizenFX.Core.Client -o <dir>) and vimp-linux-cs; <v8 dir> holds
# libvimp_js.so, V8's libraries and icudtl.dat (linux/js/build.sh), or `-` for an archive without JavaScript.
# Writes <out>/VI-MP-client-v<version>-linux-x64/ and its .tar.gz (the folder at its root). `vimp install` copies
# mod.toml, libvimp_mod.so, vimp-linux-helper and vimp-linux-nui into PengVIn's mods; v8 and cs stay beside vimp (the mod finds them
# through nui_host). client.sha256 lists the files client_digest.rs tracks, in its format.
# The name must not end with -windows-x64.zip: the launcher's updater (cli/src/update.rs) takes the first asset that does.
set -euo pipefail

if [ $# -lt 8 ]; then
    sed -n '2,13p' "$0" >&2
    exit 2
fi
version=$1 vimp=$2 mod=$3 helper=$4 nui=$5 toml=$6 cs=$7 v8=$8 out=${9:-dist}
root=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$out"
out=$(cd "$out" && pwd)
name="VI-MP-client-v$version-linux-x64"
dir="$out/$name"
rm -rf "$dir" "$dir.tar.gz"
mkdir -p "$dir/licenses"

need() { [ -e "$1" ] || { echo "missing: $1" >&2; exit 1; }; }

need "$vimp"; need "$mod"; need "$helper"; need "$nui"; need "$toml"
need "$cs/CitizenFX.Core.Client.dll"; need "$cs/vimp-linux-cs"
install -m 755 "$vimp" "$dir/vimp"
install -m 755 "$helper" "$dir/vimp-linux-helper"
install -m 755 "$nui" "$dir/vimp-linux-nui"
install -m 755 "$mod" "$dir/libvimp_mod.so"
install -m 644 "$toml" "$dir/mod.toml"
mkdir -p "$dir/cs"
cp -R "$cs"/. "$dir/cs/"
if [ "$v8" != "-" ]; then
    need "$v8/libvimp_js.so"
    need "$v8/icudtl.dat"
    mkdir -p "$dir/v8"
    cp -R "$v8"/. "$dir/v8/"
fi
cp "$root/LICENSE" "$root/THIRD_PARTY.md" "$dir/"
for f in "$root"/third_party/licenses/*; do cp "$f" "$dir/licenses/"; done
sed "s/@VERSION@/$version/g" "$root/packaging/README-CLIENT-LINUX.txt" > "$dir/README.txt"

{
    echo "# VI:MP: SHA-256 of client files beside vimp. Checked before Connect; do not edit."
    for key in mod.toml libvimp_mod.so vimp-linux-helper vimp-linux-nui v8/libvimp_js.so; do
        [ -f "$dir/$key" ] && printf '%s\t%s\n' "$(sha256sum "$dir/$key" | cut -d' ' -f1)" "$key"
    done
} > "$dir/client.sha256"

(cd "$out" && tar --owner=0 --group=0 --numeric-owner -czf "$name.tar.gz" "$name")
echo "$out/$name.tar.gz"
