#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR/../.."

mkdir -p third_party/_dl

fetch() {
    if [ -s "$2" ]; then
        echo "cached: $2"
        return 0
    fi
    echo "fetch: $1"
    if ! curl -fsSL --http1.1 --retry 5 --retry-all-errors --retry-delay 2 --max-time 300 -o "$2" "$1"; then
        rm -f "$2"
        return 1
    fi
}

fetch_gh() {
    fetch "https://github.com/$1/archive/refs/tags/$2.tar.gz" "$3" \
        || fetch "https://codeload.github.com/$1/tar.gz/refs/tags/$2" "$3"
}

mkdir -p third_party/libwebp
fetch_gh "webmproject/libwebp" "v1.6.0" "third_party/_dl/libwebp-1.6.0.tar.gz"
tar xzf "third_party/_dl/libwebp-1.6.0.tar.gz" -C third_party/libwebp --strip-components=1

mkdir -p third_party/optipng
tar xzf .github/deps/optipng-0.7.8.tar.gz -C third_party/

mkdir -p third_party/liblqr third_party/_lqr
fetch_gh "carlobaldassi/liblqr" "v0.4.0" "third_party/_dl/liblqr-0.4.0.tar.gz"
tar xzf "third_party/_dl/liblqr-0.4.0.tar.gz" -C third_party/_lqr --strip-components=1
cp -r third_party/_lqr/lqr third_party/liblqr/lqr
cp .github/deps/liblqr/lqr/* third_party/liblqr/lqr/
rm -rf third_party/_lqr

mkdir -p third_party/delaunator-cpp-src/include
cp .github/deps/delaunator/include/* third_party/delaunator-cpp-src/include/

mkdir -p third_party/onnxruntime/include third_party/onnxruntime/bin
fetch "https://api.nuget.org/v3-flatcontainer/microsoft.ml.onnxruntime.directml/1.24.4/microsoft.ml.onnxruntime.directml.1.24.4.nupkg" \
      "third_party/_dl/onnxruntime-directml.nupkg"
fetch "https://api.nuget.org/v3-flatcontainer/microsoft.ai.directml/1.15.4/microsoft.ai.directml.1.15.4.nupkg" \
      "third_party/_dl/directml.nupkg"

python - third_party/_dl/onnxruntime-directml.nupkg \
         third_party/onnxruntime/include third_party/onnxruntime/bin <<'PY'
import pathlib
import sys
import zipfile

nupkg, include_dir, bin_dir = sys.argv[1:]
include_dir = pathlib.Path(include_dir)
bin_dir = pathlib.Path(bin_dir)
with zipfile.ZipFile(nupkg) as z:
    for name in z.namelist():
        if name.startswith("build/native/include/") and not name.endswith("/"):
            (include_dir / name.rsplit("/", 1)[-1]).write_bytes(z.read(name))
    (bin_dir / "onnxruntime.dll").write_bytes(
        z.read("runtimes/win-x64/native/onnxruntime.dll"))
PY

python - third_party/_dl/directml.nupkg third_party/onnxruntime/bin <<'PY'
import pathlib
import sys
import zipfile

with zipfile.ZipFile(sys.argv[1]) as z:
    (pathlib.Path(sys.argv[2]) / "DirectML.dll").write_bytes(
        z.read("bin/x64-win/DirectML.dll"))
PY

bash .github/scripts/build-heif.sh

echo "third_party ready"
