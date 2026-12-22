# PlatformIO post-build step, after firmware.bin:
#
# 1. factory.bin: bootloader, partition table, boot_app0 and the app merged into
#    one image, to flash at offset 0x0 with any tool (esptool, Espressif's
#    Flash Download Tool). It is one continuous image, so it also blanks the
#    settings (NVS) that sit between the partition table and the app: use it
#    for a fresh install, not for updates.
# 2. flasher/: the same parts as separate files plus manifest.json, for the
#    browser installer (ESP Web Tools, web/index.html). It writes each part at
#    its own offset, so an update keeps the settings; a fresh install can
#    still erase everything (the installer asks).
#    Also update.json: version, size, MD5 and SHA-256 of firmware.bin, which
#    the display reads to update itself from the settings page (fwupdate.cpp).
#    Displays from 1.11.0 on also want "sig", which only the release adds
#    (scripts/sign_update.sh): an unsigned update.json is refused.
#
# firmware.bin stays the file for OTA updates.
import hashlib
import json
import os
import re
import shutil

Import("env")  # noqa: F821  (provided by PlatformIO)


def fw_version(env):
    with open(os.path.join(env.subst("$PROJECT_SRC_DIR"), "settings.h"), encoding="utf-8") as f:
        m = re.search(r'#define\s+FW_VERSION\s+"([^"]+)"', f.read())
    return m.group(1) if m else "dev"


def write_flasher(env, images, build_dir):
    out_dir = os.path.join(build_dir, "flasher")
    shutil.rmtree(out_dir, ignore_errors=True)
    os.makedirs(out_dir)
    parts = []
    for offset, path in images:
        name = os.path.basename(path)
        shutil.copyfile(path, os.path.join(out_dir, name))
        parts.append({"path": name, "offset": int(offset, 0)})
    manifest = {
        "name": "Homelab Display",
        "version": fw_version(env),
        "new_install_prompt_erase": True,
        # After installing, ESP Web Tools asks the firmware for Improv (Wi-Fi
        # setup over USB). Give the restart and the USB port a little longer
        # than the default 10 s.
        "new_install_improv_wait_time": 15,
        "builds": [{"chipFamily": "ESP32-S3", "parts": parts}],
    }
    with open(os.path.join(out_dir, "manifest.json"), "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=2)
        f.write("\n")

    app = images[-1][1]
    with open(app, "rb") as f:
        data = f.read()
    update = {
        "version": fw_version(env),
        "file": os.path.basename(app),
        "size": len(data),
        "md5": hashlib.md5(data).hexdigest(),         # displays before 1.11.0
        "sha256": hashlib.sha256(data).hexdigest(),
    }
    with open(os.path.join(out_dir, "update.json"), "w", encoding="utf-8") as f:
        json.dump(update, f, indent=2)
        f.write("\n")


def merge_bin(source, target, env):
    build_dir = env.subst("$BUILD_DIR")
    app = os.path.join(build_dir, env.subst("${PROGNAME}.bin"))
    out = os.path.join(build_dir, "factory.bin")

    images = []  # (offset, path): bootloader, partitions, boot_app0, app
    for offset, path in env.get("FLASH_EXTRA_IMAGES", []):
        images.append((env.subst(offset), env.subst(path)))
    images.append((env.subst("$ESP32_APP_OFFSET"), app))

    esptool = os.path.join(env.PioPlatform().get_package_dir("tool-esptoolpy"), "esptool.py")
    cmd = ['"$PYTHONEXE"', f'"{esptool}"', "--chip", env.subst("$BOARD_MCU"), "merge_bin",
           "-o", f'"{out}"', "--flash_size", env.BoardConfig().get("upload.flash_size", "keep")]
    for offset, path in images:
        cmd += [offset, f'"{path}"']
    env.Execute(" ".join(cmd))

    write_flasher(env, images, build_dir)


env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", merge_bin)  # noqa: F821
