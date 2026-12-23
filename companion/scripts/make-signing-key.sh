#!/usr/bin/env bash
# Creates the private key that signs the ZeroLink APK and stores it as two GitHub Actions secrets,
# which .github/workflows/zerolink-apk.yml uses. Run once, on a computer you own (needs openssl and
# gh, signed in). The key also stays in ~/zerolink-signing: keep a copy of that folder somewhere
# safe. Without it no update can install over the app, and whoever has it can sign fake ones.
set -euo pipefail
REPO=${REPO:-Moo93egy/cardputer-zero-apps}
DIR=${ZEROLINK_SIGNING_DIR:-$HOME/zerolink-signing}
umask 077
gh api "repos/$REPO" --jq .full_name >/dev/null || { echo "Sign in first: gh auth login" >&2; exit 1; }
mkdir -p "$DIR"
if [ -s "$DIR/zerolink.p12" ]; then
  echo "Using the key that is already in $DIR"
else
  tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
  openssl rand -hex 24 | tr -d '\n' > "$DIR/password"
  openssl req -x509 -newkey rsa:4096 -sha256 -days 10950 -nodes -subj "/CN=ZeroLink" \
    -keyout "$tmp/key.pem" -out "$tmp/cert.pem" 2>/dev/null
  openssl pkcs12 -export -name zerolink -inkey "$tmp/key.pem" -in "$tmp/cert.pem" \
    -passout "file:$DIR/password" -out "$tmp/zerolink.p12"
  mv "$tmp/zerolink.p12" "$DIR/zerolink.p12"
fi
base64 -w0 "$DIR/zerolink.p12" | gh secret set ZEROLINK_KEYSTORE_B64 --repo "$REPO"
gh secret set ZEROLINK_KEYSTORE_PASSWORD --repo "$REPO" < "$DIR/password"
echo "Done. Key fingerprint (not secret):"
openssl pkcs12 -in "$DIR/zerolink.p12" -passin "file:$DIR/password" -nokeys 2>/dev/null |
  openssl x509 -noout -fingerprint -sha256
echo "Now copy the folder $DIR to a safe place, such as a USB stick or your password manager."
