#!/usr/bin/python3
"""Extract and apply the tested China Mobile carrier profile."""

import argparse
import fcntl
import hashlib
import os
from pathlib import Path
import shlex
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile


HERE = Path(__file__).resolve().parent
ANDROID = ["lxc-attach", "-n", "android", "--"]
FINGERPRINT = "google/blueline/blueline:12/SP1A.210812.016.C1/8029091:user/release-keys"
ACTIVE_SLOT = Path("/run/blueline-sim/active")
SIM_LOCK = Path("/var/lib/blueline-sim/lock")
PROFILE_PATH = "image/modem_pr/mcfg/configs/mcfg_sw/generic/china/cmcc/commerci/volte_op/mcfg_sw.mbn"
PROFILE_SIZE = 53780
PROFILE_SHA256 = "16408c2080dc8a56ff4e5266f517743e3ff46097c3927877d606efc2c6a85852"


def checked_profile(data):
    if len(data) != PROFILE_SIZE or hashlib.sha256(data).hexdigest() != PROFILE_SHA256:
        raise RuntimeError("The MBN does not match the tested China Mobile profile")
    return data


def extract_profile(ota, destination):
    with tempfile.TemporaryDirectory(prefix="blueline-cmcc-") as directory:
        image = Path(directory) / "modem.img"
        with zipfile.ZipFile(ota) as archive:
            info = archive.getinfo("firmware-update/modem.img")
            if not 512 <= info.file_size <= 256 * 1024 * 1024:
                raise RuntimeError("Unexpected modem image size")
            with archive.open(info) as member, image.open("wb") as output:
                shutil.copyfileobj(member, output)

        # The OTA FAT image omits unused space at the end of the volume.
        with image.open("r+b") as stream:
            header = stream.read(512)
            if header[510:512] != b"\x55\xaa":
                raise RuntimeError("The modem image has no FAT boot sector")
            sector_size = struct.unpack_from("<H", header, 11)[0]
            sectors = (struct.unpack_from("<H", header, 19)[0]
                       or struct.unpack_from("<I", header, 32)[0])
            size = sector_size * sectors
            if (sector_size not in (512, 1024, 2048, 4096)
                    or not info.file_size <= size <= 256 * 1024 * 1024):
                raise RuntimeError("Unexpected modem FAT volume size")
            stream.truncate(size)

        data = subprocess.check_output(["7z", "x", "-so", str(image), PROFILE_PATH], timeout=30)
        destination.write_bytes(checked_profile(data))
    print(f"Extracted the verified China Mobile profile to {destination}")


def verify_vendor():
    fingerprint = subprocess.check_output(
        ANDROID + ["/system/bin/getprop", "ro.vendor.build.fingerprint"],
        text=True, timeout=12,
    ).strip()
    if fingerprint != FINGERPRINT:
        raise RuntimeError("This Android vendor build differs from the tested Pixel 3 build")


def verify_idle_modem(require_cmcc):
    import dbus

    try:
        modem = dbus.SystemBus().get_object("org.ofono", "/ril_0")
        voice = dbus.Interface(modem, "org.ofono.VoiceCallManager")
        if voice.GetCalls(timeout=5):
            raise RuntimeError("End the current call before changing the modem")
        if require_cmcc:
            sim = dbus.Interface(modem, "org.ofono.SimManager").GetProperties(timeout=5)
    except dbus.DBusException as error:
        raise RuntimeError(f"Could not check the modem in oFono ({error.get_dbus_name()})") from error
    if require_cmcc:
        if ACTIVE_SLOT.read_text().strip() != "physical" or (
            sim.get("MobileCountryCode"), sim.get("MobileNetworkCode")
        ) != ("460", "07"):
            raise RuntimeError("Select the China Mobile 460-07 physical SIM first")


def run_qmi(action, profile=None):
    library = HERE / "cmcc-volte.so"
    container_pid = int(subprocess.check_output(["lxc-info", "-n", "android", "-pH"], timeout=10))
    android_tmp = Path(f"/proc/{container_pid}/root/data/local/tmp")
    with tempfile.TemporaryDirectory(prefix="blueline-cmcc-", dir=android_tmp) as directory:
        staging = Path(directory)
        target = f"/data/local/tmp/{staging.name}"
        shutil.copyfile(library, staging / library.name)
        if profile is not None:
            (staging / "cmcc.mbn").write_bytes(profile)
        subprocess.run(
            ANDROID + ["/system/bin/toybox", "timeout", "80", "/system/bin/env",
                       "LD_LIBRARY_PATH=/vendor/lib64", f"LD_PRELOAD={target}/{library.name}",
                       f"BLUELINE_CMCC_ACTION={action}", f"BLUELINE_CMCC_MBN={target}/cmcc.mbn",
                       "/system/bin/toybox", "true"],
            check=True, stdin=subprocess.DEVNULL, timeout=90,
        )


def enable_voice():
    if subprocess.run(["pgrep", "-x", "jolla-settings"], stdout=subprocess.DEVNULL).returncode == 0:
        raise RuntimeError("Close Settings before restarting oFono")
    with tempfile.TemporaryDirectory(prefix="blueline-ims-", dir="/run") as directory:
        staging = Path(directory)
        staging.chmod(0o755)
        helper = staging / "ims-setting.py"
        shutil.copyfile(HERE / helper.name, helper)
        helper.chmod(0o644)
        try:
            subprocess.run(["systemctl", "stop", "ofono.service"], check=True, timeout=20)
            command = f"python3 {shlex.quote(str(helper))}"
            subprocess.run(["su", "-s", "/bin/sh", "radio", "-c", command],
                           check=True, timeout=25)
        finally:
            subprocess.run(["systemctl", "start", "ofono.service"], check=True, timeout=25)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="action", required=True)
    extract = commands.add_parser("extract", help="extract the MBN from the stock Mi 8 OTA")
    extract.add_argument("ota", type=Path)
    extract.add_argument("output", type=Path)
    activate = commands.add_parser("activate", help="load and activate the China Mobile profile")
    activate.add_argument("profile", type=Path)
    commands.add_parser("status", help="read the active profile, IMS status and voice service")
    commands.add_parser("enable-voice", help="read and enable the Qualcomm LTE voice setting")
    commands.add_parser("restore", help="select and activate the original WildCard profile")
    args = parser.parse_args()

    try:
        if args.action == "extract":
            extract_profile(args.ota, args.output)
            return 0
        if os.geteuid() != 0:
            raise RuntimeError("Run the phone commands in a devel-su shell")
        verify_vendor()
        if args.action == "status":
            run_qmi("status")
            return 0

        profile = None
        if args.action == "activate":
            with args.profile.open("rb") as file:
                profile = checked_profile(file.read(PROFILE_SIZE + 1))
        SIM_LOCK.parent.mkdir(exist_ok=True)
        with SIM_LOCK.open("a") as lock:
            fcntl.flock(lock, fcntl.LOCK_EX)
            verify_idle_modem(require_cmcc=args.action != "restore")
            if args.action == "enable-voice":
                enable_voice()
            else:
                run_qmi(args.action, profile)
        return 0
    except (KeyError, OSError, RuntimeError, ValueError, zipfile.BadZipFile,
            subprocess.SubprocessError) as error:
        print(error, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
