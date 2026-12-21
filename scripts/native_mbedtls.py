# pio test -e native: mbedtls for firmware/logic/sig.cpp.
#
# On the display mbedtls comes with the Arduino core (2.0.14 = ESP-IDF 4.4 =
# mbedtls 2.28.4). The unit tests build that same version from source, so the
# signature check is tested against the library it runs with. Downloaded once
# into .pio/native-libs/mbedtls (only include/, library/ and the licence) and
# checked against the SHA-256 published in the mbedtls 2.28.4 release notes.
# PlatformIO then builds it like any library (lib_extra_dirs in platformio.ini).
import hashlib
import io
import json
import os
import shutil
import tarfile
import urllib.request

Import("env")  # noqa: F821  (provided by PlatformIO)

VERSION = "2.28.4"
URL = "https://github.com/Mbed-TLS/mbedtls/archive/refs/tags/v%s.tar.gz" % VERSION
SHA256 = "578c4dcd15bbff3f5cd56aa07cd4f850fc733634e3d5947be4f7157d5bfd81ac"

dest = os.path.join(env.subst("$PROJECT_DIR"), ".pio", "native-libs", "mbedtls")  # noqa: F821
manifest = os.path.join(dest, "library.json")


def installed():
    try:
        with open(manifest, encoding="utf-8") as f:
            return json.load(f).get("version") == VERSION
    except (OSError, ValueError):
        return False


def install():
    print("Downloading mbedtls %s for the unit tests" % VERSION)
    with urllib.request.urlopen(URL, timeout=120) as r:
        data = r.read()
    got = hashlib.sha256(data).hexdigest()
    if got != SHA256:
        raise SystemExit("mbedtls %s: SHA-256 is %s, expected %s" % (VERSION, got, SHA256))

    shutil.rmtree(dest, ignore_errors=True)
    top = "mbedtls-%s/" % VERSION
    with tarfile.open(fileobj=io.BytesIO(data), mode="r:gz") as t:
        members = []
        for m in t.getmembers():
            if not m.name.startswith(top) or not (m.isfile() or m.isdir()):
                continue
            rel = m.name[len(top):]
            if rel.startswith(("include/", "library/")) or rel == "LICENSE":
                m.name = rel
                members.append(m)
        t.extractall(dest, members=members, filter="data")

    # written last: a cut-off download is fetched again next time
    with open(manifest, "w", encoding="utf-8") as f:
        json.dump({
            "name": "mbedtls",
            "version": VERSION,
            "license": "Apache-2.0",
            "build": {"srcDir": "library", "includeDir": "include", "flags": ["-w"]},
        }, f, indent=2)


if not installed():
    install()
