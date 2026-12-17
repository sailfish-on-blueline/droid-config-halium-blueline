# Pixel 3 Sailfish device configuration

Device configuration and image patterns for Google Pixel 3, Sailfish OS 5.3.0.27 and Halium 12. Includes camera access and firmware handling, sensor mappings, vibrator and power settings, volume-key input, compositor configuration and the ConnMan WLAN blacklist.

The late oFono Binder configuration limits the modem's advertised technologies to `gsm,umts,lte`, so mobile-network settings do not offer unsupported 5G/NR modes. Subscriber-specific data roaming and IMS registration preferences are managed through oFono and are not forced by this device configuration. LTE data attachment alone does not verify IMS registration or voice service for an eSIM roaming plan.

Open **Settings → Connectivity → SIM cards** to select the physical SIM or the provisioned eSIM. The phone switches between the two slots on its single logical modem while oFono stays running. The selected card is saved after oFono reads it. The same selection is available at the terminal with `devel-su blueline-sim physical` or `devel-su blueline-sim esim`.

The China Mobile `460-07` physical SIM was verified with IMS voice on LTE using the commercial China Mobile modem profile. The optional tools extract the profile from an original OTA and provide explicit activation, status and restore commands. [China Mobile VoLTE setup](tools/cmcc-volte/README.md)

```sh
git clone --recurse-submodules https://github.com/sailfish-on-blueline/droid-config-halium-blueline.git
cd droid-config-halium-blueline
rpmbuild --build-in-place --nodeps --target aarch64 -bb rpm/droid-config-halium-blueline.spec
```

Build in the Sailfish Platform SDK with the Halium 12 repositories configured. `droid-configs-device` is a Git submodule pinned to the shared device-packaging implementation. Runtime symlinks under `sparse` are installed into the filesystem by the RPM.

`patches/gst-droid-codec-fix.patch` contains the AAC/H.264 repairs for gst-droid commit `7335ebcaff1f7a0207f30c3057b3ef8afad675a8` (`0.20261102.0`), and `patches/gst-droid-halium12-compat.patch` keeps the plugin compatible with the 40-byte `DroidMediaCodecMetaData` ABI in `halium-android-rootfs` 12.0 (`libdroidmedia.so`). `patches/fingerterm-popup-touch-fix.patch` applies to the QML shipped in FingerTerm 1.5.0. The image uses `gstreamer1.0-droid-0.20261102.0-1.12.2.blueline` and `fingerterm-1.5.0-1.18.2.blueline` rebuilt with these patches.

The PulseAudio card loads `sparse/etc/pulse/blueline-audio-policy.xml` with a 16-bit PCM input default. The policy adds the Pixel 3 HAL's negotiated PCM16 format at 48 kHz and resolves its vendor includes. The policy retains the AOSP Apache 2.0 notice, with the license included in the PulseAudio settings package.

`patches/pulseaudio-droid-input-pacing-fix.patch` applies to PulseAudio droid modules 14.2.110, commit `7ca34ded1109f15965a0bb059590bbbdf26185ae`. It schedules the next input buffer after a failed reopen or an empty or failed read. The configuration requires `pulseaudio-modules-droid-14.2.110-1.26.2.blueline`. Workspace builds use `scripts/build-pulseaudio-input-rpm.py` to rebuild this RPM from the matching Sailfish 5.3.0.27 package inputs.
