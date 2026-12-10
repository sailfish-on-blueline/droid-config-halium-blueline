# China Mobile VoLTE on Pixel 3

This procedure was verified on the Pixel 3 (`blueline`) with Sailfish OS 5.2.0.22, Halium 12, the Android 12 vendor build `SP1A.210812.016.C1` and baseband `MPSS.AT.4.0.c2.17-00194-SDM845_GEN_PACK-2.427504.2`. It targets a VoLTE-provisioned China Mobile `460-07` physical SIM. The modem had selected `WildCard` automatically. It registered after activation of `Volte_OpenMkt-Commercial-CMCC`.

Run this procedure manually for the supported SIM and firmware combination. The tools live outside the device configuration RPM.

## Prepare the profile on a Linux host

Use Python 3, `7z`, Clang and LLD. Download the Xiaomi Mi 8 China recovery OTA `V12.5.2.0.QEACNXM` and pass its local path to `extract`. The program reads `firmware-update/modem.img`, extracts the commercial VoLTE software MBN and checks its SHA-256 before it writes the output. [Original Mi 8 OTA](https://cdnorg.d.miui.com/V12.5.2.0.QEACNXM/miui_MI8_V12.5.2.0.QEACNXM_f5ec813d1c_10.0.zip)

```sh
cd tools/cmcc-volte
python3 volte.py extract /path/to/miui_MI8_V12.5.2.0.QEACNXM_f5ec813d1c_10.0.zip cmcc.mbn
clang --target=aarch64-linux-android31 -shared -fPIC -ffreestanding \
    -fno-stack-protector -nostdlib -fuse-ld=lld -Oz -Wall -Wextra -Werror \
    -o cmcc-volte.so qmi.c
scp volte.py ims-setting.py cmcc-volte.so cmcc.mbn defaultuser@PHONE:
```

The extracted profile is 53,780 bytes with SHA-256 `16408c2080dc8a56ff4e5266f517743e3ff46097c3927877d606efc2c6a85852`. Keep the extracted file and compiled library as local deployment inputs.

## Activate and verify on the phone

Select the physical SIM under **Settings → Connectivity → SIM cards**. Close Settings and finish any calls before running the commands. Open a `devel-su` shell in the directory containing the copied files.

```sh
python3 volte.py status
dbus-send --system --print-reply --dest=org.ofono /ril_0 \
    org.ofono.IpMultimediaSystem.SetProperty string:Registration variant:string:auto
python3 volte.py enable-voice
```

Wait for oFono to bring the physical SIM back online, then activate the profile.

```sh
python3 volte.py activate cmcc.mbn
```

`enable-voice` briefly restarts oFono to read the Qualcomm IMS setting. It enables `VLT_SETTING_ENABLED` if it was off and verifies the setting before restoring oFono. `activate` verifies the board, carrier and prior profile, checks the supplied MBN, and uses the Android container's Qualcomm PDC service to load and select it. If the modem was configured for circuit-switched voice only, the tool sets packet-switched voice preferred for the current modem power cycle. This preference allows circuit-switched fallback.

Give the physical SIM time to attach on LTE, then run `python3 volte.py status` again. A successful result has `Volte_OpenMkt-Commercial-CMCC` active and `none` pending. Registration status `2` means fully registered. Voice service status `2` means available and technology `1` means WWAN. NAS LTE voice domain `1` confirms IMS voice on LTE. [QMI IMSA enums](https://github.com/linux-mobile-broadband/libqmi/blob/main/src/libqmi-glib/qmi-enums-imsa.h) [QMI NAS enums](https://github.com/linux-mobile-broadband/libqmi/blob/main/src/libqmi-glib/qmi-enums-nas.h)

The device returned these results in seven modem queries over 60 seconds. Actual calling and automatic registration after a full handset reboot remain untested.

## Restore the previous profile

```sh
python3 volte.py restore
python3 volte.py status
```

Confirm `WildCard` is active and `none` is pending. The restore command switches the modem's software profile. The LTE voice switch is a separate setting, and the temporary NAS preference expires with the modem's power cycle.
