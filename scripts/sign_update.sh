#!/usr/bin/env bash
# Signs a release for the displays' update check (firmware 1.11.0 and later;
# see firmware/logic/sig.h and docs/BUILDING.md, "Making a release").
#
# After a v* tag, the Release workflow builds the firmware but publishes
# nothing. Download its artifact (the run's page, "Artifacts"), unzip it and
# sign the firmware with your private key, on your own computer:
#
#   bash scripts/sign_update.sh sign release/homelab-display-1.11.0-firmware.bin ~/update-keys/update-current.key
#
# It asks for the key's passphrase, checks the signature against
# firmware/update_keys.h and prints it. Start Actions -> Publish release ->
# Run workflow on the tag and paste the signature there. The key never leaves
# this computer, and the publish workflow checks the signature again.
#
# Two more commands, for the workflows and tests:
#   verify <firmware.bin> <version> <sig>   0 if sig is valid for one of the keys
#   text <version> <file> <size> <sha256>   the text that gets signed
#
# Needs bash and openssl (Git Bash on Windows has both).
set -euo pipefail
export LC_ALL=C

here=$(cd "$(dirname "$0")" && pwd)
keys_h="$here/../firmware/update_keys.h"
FILE=firmware.bin      # the name next to update.json on the update page

die() { echo "sign_update: $*" >&2; exit 1; }

# Same rules as logic::signedText(): printable ASCII without spaces and '|'.
text() {
  local version=$1 file=$2 size=$3 sha=$4
  [[ $version =~ ^[[:graph:]]+$ && $version != *'|'* ]] || die "bad version: $version"
  [[ $file =~ ^[[:graph:]]+$ && $file != *'|'* ]] || die "bad file name: $file"
  [[ $size =~ ^[0-9]+$ ]] || die "bad size: $size"
  [[ $sha =~ ^[0-9a-f]{64}$ ]] || die "bad sha256: $sha"
  printf 'homelab-display|%s|%s|%s|%s' "$version" "$file" "$size" "$sha"
}

# The public keys of update_keys.h as PEM files in $1: current.pub, next.pub
extract_keys() {
  awk -v dir="$1" '
    { sub(/\r$/, "") }
    /^static const char UPDATE_KEY_[A-Z]+\[\] =/ {
      match($0, /UPDATE_KEY_[A-Z]+/)
      out = dir "/" tolower(substr($0, RSTART + 11, RLENGTH - 11)) ".pub"
      next
    }
    out != "" && /"/ {
      line = $0
      sub(/^[^"]*"/, "", line)
      sub(/\\n".*$/, "", line)
      print line > out
      if ($0 ~ /;[[:space:]]*$/) { close(out); out = "" }
    }' "$keys_h"
  compgen -G "$1/*.pub" >/dev/null || die "no keys found in $keys_h"
}

# Prints the name of the key that made sig (base64) over text, or fails
check_sig() {
  local t=$1 sig=$2 dir=$3 k
  printf '%s' "$t" > "$dir/text"
  printf '%s' "$sig" | openssl base64 -d -A > "$dir/sig.der" 2>/dev/null || return 1
  [ -s "$dir/sig.der" ] || return 1
  for k in "$dir"/*.pub; do
    if openssl dgst -sha256 -verify "$k" -signature "$dir/sig.der" "$dir/text" >/dev/null 2>&1; then
      basename "$k" .pub
      return 0
    fi
  done
  return 1
}

file_size() { wc -c < "$1" | tr -d ' '; }
file_sha() { sha256sum < "$1" | cut -c1-64; }   # stdin: a name with \ (Windows) would prefix the line with \

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cmd=${1:-}
case "$cmd" in
  text)
    [ $# -eq 5 ] || die "usage: text <version> <file> <size> <sha256>"
    text "$2" "$3" "$4" "$5"
    ;;

  verify)
    [ $# -eq 4 ] || die "usage: verify <firmware.bin> <version> <sig>"
    [ -f "$2" ] || die "no such file: $2"
    t=$(text "$3" "$FILE" "$(file_size "$2")" "$(file_sha "$2")")
    extract_keys "$tmp"
    key=$(check_sig "$t" "$4" "$tmp") || die "signature does not match $3 / $2 with any key in update_keys.h"
    echo "signature good ($key key): $t"
    ;;

  sign)
    [ $# -eq 3 ] || [ $# -eq 4 ] || die "usage: sign <homelab-display-VERSION-firmware.bin> <private key> [version]"
    bin=$2 key=$3
    [ -f "$bin" ] || die "no such file: $bin"
    [ -f "$key" ] || die "no such file: $key"
    version=${4:-}
    if [ -z "$version" ]; then
      [[ $(basename "$bin") =~ ^homelab-display-(.+)-firmware\.bin$ ]] || die "can't tell the version from the file name, give it as the 4th argument"
      version=${BASH_REMATCH[1]}
    fi
    size=$(file_size "$bin")
    sha=$(file_sha "$bin")
    t=$(text "$version" "$FILE" "$size" "$sha")
    printf '%s' "$t" > "$tmp/text"

    echo "Version  $version"
    echo "Size     $size bytes"
    echo "SHA-256  $sha"
    echo "         (compare with the Release run's summary)"
    read -rsp "Passphrase for $(basename "$key"): " pass
    echo
    printf '%s\n' "$pass" | openssl dgst -sha256 -sign "$key" -passin stdin -out "$tmp/sig.der" "$tmp/text" ||
      die "openssl could not sign (wrong passphrase?)"
    unset pass
    sig=$(openssl base64 -A -in "$tmp/sig.der")

    extract_keys "$tmp"
    which=$(check_sig "$t" "$sig" "$tmp") || die "this key is not in firmware/update_keys.h, nothing to publish"
    echo "Signed with the \"$which\" key. Paste this into Publish release:"
    echo
    echo "$sig"
    ;;

  *)
    sed -n '2,20p' "$0" | sed 's/^# \{0,1\}//'
    exit 1
    ;;
esac
