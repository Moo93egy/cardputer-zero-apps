#!/bin/sh
# Builds device/web/crypto.js. Browsers offer their own cryptography only on https pages, and the
# device's page is plain http, so the page brings its own. Needs Node.js; the result is committed.
set -eu
cd "$(dirname "$0")"
npm ci --no-audit --no-fund
{ echo "// noble-curves, noble-hashes and noble-ciphers (MIT, Paul Miller), built by tools/webcrypto/build.sh"
  npx esbuild entry.js --bundle --format=esm --minify --target=safari15 --legal-comments=none; } > ../../device/web/crypto.js
