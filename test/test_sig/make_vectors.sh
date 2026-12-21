#!/usr/bin/env bash
# Writes vectors.h for test_main.cpp: public keys and signatures made with
# openssl, the tool that signs real updates. Run it again only to change the
# vectors (Git Bash on Windows works):
#
#   bash test/test_sig/make_vectors.sh > test/test_sig/vectors.h
#
# The keys are thrown away afterwards: only public keys and signatures go
# into the file, never a private key.
set -euo pipefail

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"

# The text a release signature covers (see logic::signedText)
text='homelab-display|1.11.0|homelab-display-1.11.0-firmware.bin|1234567|ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad'
printf '%s' "$text" > text

for k in current next unknown; do
  openssl ecparam -name prime256v1 -genkey -noout -out "$k.key" 2>/dev/null
  openssl ec -in "$k.key" -pubout -out "$k.pub" 2>/dev/null
  openssl dgst -sha256 -sign "$k.key" -out "$k.sig" text
  openssl dgst -sha256 -verify "$k.pub" -signature "$k.sig" text >/dev/null
done
openssl ecparam -name secp384r1 -genkey -noout -out p384.key 2>/dev/null
openssl ec -in p384.key -pubout -out p384.pub 2>/dev/null
openssl dgst -sha256 -sign p384.key -out p384.sig text
openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:2048 -out rsa.key 2>/dev/null
openssl pkey -in rsa.key -pubout -out rsa.pub
openssl dgst -sha256 -sign rsa.key -out rsa.sig text

pem() {   # a PEM file as one C string
  printf 'static const char %s[] =\n' "$1"
  sed 's/.*/  "&\\n"/' "$2"
  printf '  ;\n'
}
b64() { printf 'static const char %s[] = "%s";\n' "$1" "$(openssl base64 -A -in "$2")"; }

cat <<EOF
// Made by make_vectors.sh with $(openssl version | cut -d' ' -f1-2). Don't edit by hand.
#pragma once

static const char TEXT[] = "$text";

EOF
pem KEY_CURRENT current.pub
pem KEY_NEXT next.pub
pem KEY_UNKNOWN unknown.pub
pem KEY_P384 p384.pub
pem KEY_RSA rsa.pub
echo
b64 SIG_CURRENT current.sig
b64 SIG_NEXT next.sig
b64 SIG_UNKNOWN unknown.sig
b64 SIG_P384 p384.sig
b64 SIG_RSA rsa.sig
