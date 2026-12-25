#!/usr/bin/env bash
# A hostile resource against the real C# box, with no game. Needs bwrap, g++ and the .NET SDK.
#   linux/cs/test.sh                  as released (.NET 10)
#   VIMP_NET=net11.0 linux/cs/test.sh with another SDK
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
# Under the home folder, as an installed game is: the box must not even show the way there.
work=$(mktemp -d "$HOME/.vimp-box-test.XXXXXX")
trap 'rm -rf "$work"' EXIT
net=${VIMP_NET:-net10.0}

mkdir -p "$work/src/dotnet" "$work/src/linux/cs" "$work/mod/cs"
cp -R "$root"/dotnet/{CitizenFX.Core.Client,Shared,Directory.Build.props} "$work/src/dotnet/"
cp -R "$root/linux/cs/test" "$work/src/linux/cs/"
find "$work/src" \( -name '*.csproj' -o -name '*.props' \) -exec sed -i "s/net10\.0/$net/g" {} +
dotnet build "$work/src/linux/cs/test" -c Release -nologo -v q -o "$work/test" >/dev/null
dotnet build "$work/src/dotnet/CitizenFX.Core.Client" -c Release -nologo -v q -o "$work/mod/cs" >/dev/null
printf 'secret\n' > "$work/mod/mod.toml"
g++ -std=c++17 -O2 "$root/linux/cs/cs_helper.cpp" -o "$work/mod/cs/vimp-linux-cs" -ldl
g++ -std=c++17 -O1 -DVIMP_CSHARP "$root/linux/cs/cs_box_test.cpp" "$root/linux/core/cs_linux.cpp" -o "$work/box-test"
"$work/box-test" "$work/mod" "$work/test/LinuxBoxTest.net.dll"
