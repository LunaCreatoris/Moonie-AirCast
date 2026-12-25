# Installation

[[Version française|Installation-FR]]

## Get the APK

Each release on the [releases page](https://github.com/LunaCreatoris/Moonie-AirCast/releases) has one APK for every
supported box, `moonie-aircast-X.Y.Z.apk`. Its SHA-256 checksum is in `moonie-aircast-X.Y.Z.apk.sha256`. To check the
download, run `sha256sum --check moonie-aircast-X.Y.Z.apk.sha256`. On macOS, run `shasum -a 256 --check` on the same
file. The result must end with `OK`. If it does not, do not install the APK.

## Install with adb

You need a computer on the same network, with [adb](https://developer.android.com/tools/adb) installed. Menu names can
differ slightly from one box to another.

1. On the box, open **Settings**, **Device Preferences**, **About**. Select **Build** seven times to unlock the
   developer options.
2. Go back to **Device Preferences**, open **Developer options** and turn on **Network debugging**. On some boxes with
   Android 11 or later, it is called **Wireless debugging**. Note the address it shows, for example `192.0.2.50`.
3. With **Wireless debugging** only: select **Pair device with pairing code**. On the computer, run `adb pair` with the
   address and port shown, then type the code. Then use the port shown on the **Wireless debugging** screen instead of
   5555 below.
4. Install the app and allow it to appear over other apps:

```sh
adb connect 192.0.2.50:5555
adb install -r moonie-aircast-X.Y.Z.apk
adb shell appops set fr.lunacreatoris.moonie.aircast SYSTEM_ALERT_WINDOW allow
```

If the box asks whether to allow debugging from this computer, choose **Always allow from this computer** and confirm.

## Install without adb

Copy the APK to a USB stick, or download it on the box with a browser. Open it with a file manager app on the box.
Android asks you to let that app install unknown apps. Allow it, then install. Not yet tested on a real box.

## Allow the overlay

The app needs permission to appear over other apps. Without it, the app cannot come to the front when a device starts
mirroring, and you have to open it yourself. The adb command above grants this permission. Without adb, look in the
box's **Settings** for **Apps**, **Special app access**, **Display over other apps**, and turn it on for Moonie AirCast.
The path may differ on your box, and some boxes do not have this screen at all. Then use adb. To check, open
**Settings**, **System**, **Diagnostics** in the app. The **Overlay** line must say **Granted**.

## Mirror for the first time

1. Open Moonie AirCast from the TV's home screen. It shows **Ready to receive**.
2. On your iPhone, iPad or Mac, open **Screen Mirroring** and pick the TV.
3. The TV shows **A device wants to connect** and a code. Enter the code on your device.

Your screen appears on the TV. Your device is now paired, so next time it connects without a code.

## Install an update

When the update check is on and a new version is out, the home screen shows **Version X.Y.Z is available**. In the
app, open **Settings**, **About**, then **New version**. It shows a QR code to the release page. Download the new APK
and install it the same way as the first one. The app keeps its settings and paired devices. If Android refuses the
update, see [[Troubleshooting|Troubleshooting]].
