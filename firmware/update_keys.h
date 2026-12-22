// Public keys for signed updates (fwupdate.cpp, logic/sig.h). The display
// installs an update only if update.json is signed by one of these.
//
// The private keys never touch the repository or GitHub: releases are signed
// offline (scripts/sign_update.sh). "current" signs every release. "next" is
// the spare: if "current" is lost or leaks, sign with "next" and ship a
// release with a new spare in its place (displays that skip that release
// still trust "next"). Losing both means a USB flash for every display.
//
// The comments give the first 16 hex digits of the SHA-256 of each key in DER
// form, to compare with:
//   openssl pkey -pubin -in update-current.pub -outform DER | sha256sum
// A fork that publishes its own releases puts its own keys here.
#pragma once
#include <stddef.h>

static const char UPDATE_KEY_CURRENT[] =      // bd24ef73202f29fc
  "-----BEGIN PUBLIC KEY-----\n"
  "MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEdt+inmi7wdGsHOnByVoCCCPMTick\n"
  "4bwWaTRwKcaBAN3ZOdzcH9VOym6+KAvASY/h3rja4uEHLsd344od/fpYyA==\n"
  "-----END PUBLIC KEY-----\n";

static const char UPDATE_KEY_NEXT[] =         // 284e7ef980039fa1
  "-----BEGIN PUBLIC KEY-----\n"
  "MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEjipVFGLCuFA6L7iOK5qISX7NFL/u\n"
  "kVj5vFLl2jShjIecMA9T7xYbqLnryfF8uU5EIJ1mIlWSaGWQILiCGLQTXw==\n"
  "-----END PUBLIC KEY-----\n";

static const char* const UPDATE_KEYS[] = {UPDATE_KEY_CURRENT, UPDATE_KEY_NEXT};
static const size_t UPDATE_KEY_COUNT = sizeof(UPDATE_KEYS) / sizeof(UPDATE_KEYS[0]);
