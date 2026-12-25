#!/usr/bin/env bash
# Copies the parts of CloudStream's library (GPL-3.0) that extensions are
# compiled against into runtime/library. Usage: vendor-library.sh <checkout>
#
# Left out on purpose: the ready-made extractors for file hosts, and the
# trackers that need CloudStream's own API keys. Only the extractors for the
# Internet Archive, Dailymotion and YouTube are kept.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
from=$(cd "$1" && pwd)
out="$here/library/src"
rm -rf "$out"
mkdir -p "$out"
for set in commonMain jvmCommonMain jvmMain; do
  cp -r "$from/library/src/$set" "$out/$set"
done
cp "$from/LICENSE" "$here/library/LICENSE"
git -C "$from" rev-parse HEAD > "$here/library/UPSTREAM_COMMIT"

base="$out/commonMain/kotlin/com/lagradost/cloudstream3"
rm -f "$base/metaproviders/MyDramaList.kt" "$base/metaproviders/TraktProvider.kt"
find "$base/extractors" -type f \
  ! -name InternetArchive.kt ! -name Dailymotion.kt ! -name YoutubeExtractor.kt -delete
find "$base/extractors" -type d -empty -delete
rm -f "$out/jvmMain/kotlin/com/lagradost/api/Log.kt"
python3 - "$base/utils/ExtractorApi.kt" "$out" <<'PY'
import re, sys, pathlib
path = pathlib.Path(sys.argv[1])
text = path.read_text()
keep = {"InternetArchive", "Dailymotion", "Geodailymotion",
        "YoutubeExtractor", "YoutubeShortLinkExtractor",
        "YoutubeMobileExtractor", "YoutubeNoCookieExtractor"}
text = re.sub(r"^import com\.lagradost\.cloudstream3\.extractors\.(\S+)\n",
              lambda m: m.group(0) if m.group(1) in keep else "", text, flags=re.M)
start = text.index("val extractorApis: AtomicMutableList<ExtractorApi> = atomicListOf(")
end = text.index("\n)\n", start)
names = [n for n in sorted(keep) if re.search(rf"^import .*\.{n}$", text, re.M)]
text = (text[:start]
        + "// CloudStream ZR: shortened, see runtime/vendor-library.sh\n"
        + "val extractorApis: AtomicMutableList<ExtractorApi> = atomicListOf(\n"
        + "".join(f"    {n}(),\n" for n in names).rstrip("\n") + text[end:])
path.write_text(text)
PY
# The program talks to the app on stdout, so the library's log goes to stderr.
mkdir -p "$out/jvmMain/kotlin/com/lagradost/api"
cat > "$out/jvmMain/kotlin/com/lagradost/api/Log.kt" <<'KT'
package com.lagradost.api

// CloudStream ZR: writes to stderr instead of stdout.
actual object Log {
    actual fun d(tag: String, message: String) = Unit
    actual fun i(tag: String, message: String) = System.err.println("I $tag: $message")
    actual fun w(tag: String, message: String) = System.err.println("W $tag: $message")
    actual fun e(tag: String, message: String) = System.err.println("E $tag: $message")
}
KT
