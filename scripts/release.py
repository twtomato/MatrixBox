"""Build release images into dist/.

Run with PlatformIO's Python (it has esptool):
  ~/.platformio/penv/Scripts/python scripts/release.py      (Windows)
  ~/.platformio/penv/bin/python scripts/release.py          (macOS / Linux)

For each board this writes
  matrixbox-<ver>-<env>-full.bin          first install over USB, flash at 0x0 (erases settings)
  matrixbox-<ver>-<env>-ota-firmware.bin  web update, "firmware"
  matrixbox-<ver>-<env>-ota-littlefs.bin  web update, web app files (keeps settings; the web page needs "littlefs" in the name)
and SHA256SUMS.txt.
"""
import hashlib
import os
import re
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DIST = os.path.join(ROOT, "dist")
BUILD = os.path.join(ROOT, ".pio", "build")
HOME_PIO = os.path.join(os.path.expanduser("~"), ".platformio")
PIO = shutil.which("pio") or os.path.join(os.path.dirname(sys.executable), "pio")

# offsets: ESP8266 eagle.flash.4m2m.ld (_FS_start 0x200000); ESP32 min_spiffs.csv
LAYOUT = {
    "esp8266": ("esp8266", [(0x0, "firmware.bin"), (0x200000, "littlefs.bin")]),
    "esp32": ("esp32", [(0x1000, "bootloader.bin"), (0x8000, "partitions.bin"), (0xE000, "boot_app0"),
                        (0x10000, "firmware.bin"), (0x3D0000, "littlefs.bin")]),
    "esp32c3": ("esp32c3", [(0x0, "bootloader.bin"), (0x8000, "partitions.bin"), (0xE000, "boot_app0"),
                            (0x10000, "firmware.bin"), (0x3D0000, "littlefs.bin")]),
}


def version():
    ini = open(os.path.join(ROOT, "platformio.ini"), encoding="utf-8").read()
    return re.search(r'-DMB_VERSION=\\"([^"\\]+)\\"', ini).group(1)


def run(*args):
    print("+", " ".join(args))
    subprocess.check_call(args, cwd=ROOT)


def main():
    ver = version()
    boot_app0 = os.path.join(HOME_PIO, "packages", "framework-arduinoespressif32",
                             "tools", "partitions", "boot_app0.bin")
    os.makedirs(DIST, exist_ok=True)
    for env, (chip, parts) in LAYOUT.items():
        run(PIO, "run", "-e", env)
        run(PIO, "run", "-e", env, "-t", "buildfs")
        b = os.path.join(BUILD, env)
        args = [sys.executable, os.path.join(HOME_PIO, "packages", "tool-esptoolpy", "esptool.py"), "--chip", chip, "merge_bin",
                "-o", os.path.join(DIST, f"matrixbox-{ver}-{env}-full.bin"), "--flash_size", "4MB"]
        for off, name in parts:
            args += [hex(off), boot_app0 if name == "boot_app0" else os.path.join(b, name)]
        run(*args)
        shutil.copy(os.path.join(b, "firmware.bin"), os.path.join(DIST, f"matrixbox-{ver}-{env}-ota-firmware.bin"))
        shutil.copy(os.path.join(b, "littlefs.bin"), os.path.join(DIST, f"matrixbox-{ver}-{env}-ota-littlefs.bin"))

    names = sorted(n for n in os.listdir(DIST) if n.startswith(f"matrixbox-{ver}-") and n.endswith(".bin"))
    with open(os.path.join(DIST, "SHA256SUMS.txt"), "w", newline="\n") as f:
        for n in names:
            h = hashlib.sha256(open(os.path.join(DIST, n), "rb").read()).hexdigest()
            f.write(f"{h}  {n}\n")
    print("\n".join(names))


if __name__ == "__main__":
    main()
