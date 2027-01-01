#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Builds the plug-in as it's published, into dist/: its driver, the licenses and plugin.json, which lists them.
set -euo pipefail
cd "$(dirname "$0")/.."
VERSION=$(sed -n 's/^project(xtreme360-controllers VERSION \([0-9.]*\) .*/\1/p' CMakeLists.txt)
tools/build.sh
rm -rf dist
mkdir dist
cp build-xbox/controllers.xex assets/{cover,background}.png dist/
{
	cat THIRD_PARTY_NOTICES.md
	for license in "Xtreme360 Controllers:LICENSE" "xsdk:third_party/xsdk/LICENSE"; do
		printf '\n\n======== %s ========\n\n' "${license%%:*}"
		cat "${license#*:}"
	done
} > dist/LICENSES.txt
python3 - "$VERSION" <<'PY'
import hashlib, json, pathlib, sys
about = json.loads(pathlib.Path("plugin.json").read_text().replace("@VERSION@", sys.argv[1]))
about["files"] = [{"name": f.name, "size": f.stat().st_size, "sha256": hashlib.sha256(f.read_bytes()).hexdigest()}
	for f in sorted(pathlib.Path("dist").iterdir())]
pathlib.Path("dist/plugin.json").write_text(json.dumps(about, ensure_ascii=False, indent="\t") + "\n")
PY
cat dist/plugin.json
