Import("env")

import os
from os.path import isfile, join


FILESYSTEM_OFFSET = "0x290000"


def merge_firmware(source, target, env):
    build_dir = env.subst("$BUILD_DIR")
    merged_image = join(build_dir, "firmware.merged.bin")
    package_dir = env.PioPlatform().get_package_dir("tool-esptool")
    esptool_name = "esptool.exe" if os.name == "nt" else "esptool"
    esptool = join(package_dir, esptool_name)

    filesystem_name = env.subst("$ESP32_FS_IMAGE_NAME")
    filesystem_image = join(build_dir, filesystem_name + ".bin")
    if not isfile(filesystem_image):
        raise RuntimeError("LittleFS image missing; run 'pio run -t buildfs' before building Wokwi firmware.")

    images = [
        (offset, env.subst(path))
        for offset, path in env.get("FLASH_EXTRA_IMAGES", [])
    ]
    images.append((env.subst("$ESP32_APP_OFFSET"), str(target[0])))
    images.append((FILESYSTEM_OFFSET, filesystem_image))

    board = env.BoardConfig()
    command = [
        '"{}"'.format(esptool),
        "--chip",
        board.get("build.mcu", "esp32"),
        "merge_bin",
        "-o",
        '"{}"'.format(merged_image),
        "--flash_mode",
        board.get("build.flash_mode", "dio"),
        "--flash_size",
        board.get("upload.flash_size", "4MB"),
    ]
    for offset, path in images:
        command.extend([
            offset if isinstance(offset, str) else hex(offset),
            '"{}"'.format(path),
        ])

    env.Execute(env.VerboseAction(
        " ".join(command),
        "Merging ESP32 images for Wokwi: {}".format(merged_image),
    ))


env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", merge_firmware)
