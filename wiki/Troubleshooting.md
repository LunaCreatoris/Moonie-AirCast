# Troubleshooting

[[Version française|Depannage]]

Each problem below gives the symptom, the cause and the solution. To report a problem, open **Settings**, **System**,
**Diagnostics** in the app. This screen shows the box, its decoders and the recent logs.

## The TV is missing from Screen Mirroring

- **Cause**: your device and the box are not on the same local network, or the app is not running.
- **Solution**: connect both to the same Wi-Fi or the same router. A guest Wi-Fi kept apart from the main one will not
  work, nor will mobile data. Open Moonie AirCast: the home screen must show **Ready to receive**. In **Diagnostics**,
  the **Discovery** line must say **Announced on the network**.

## The app does not come to the front when a device connects

- **Cause**: the app is not allowed to appear over other apps, or **Show on connect** is off.
- **Solution**: allow the overlay, as shown in [[Installation|Installation]]. Then turn on **Show on connect** under
  **Receiver**.

## A protected video is black, or the app refuses to play it

- **Cause**: streaming apps such as Netflix, Disney+ or the Apple TV app protect their films and shows. Your device
  hides them before they reach the TV, because Moonie AirCast is not certified by Apple. The app cannot change this.
- **Solution**: use the service's own app on the TV box. If the service supports it, cast from your phone to that app.

## A video is black in a Chromium-based browser on a Mac

- **Cause**: this seems to come from the way the browser draws video, not from Moonie AirCast or video protection.
- **Solution**: try playing the video in another browser, such as Safari.

## The TV shows No picture yet

- **Cause**: a device is connected, but no picture has come through.
- **Solution**: select **Restart**. Your device reconnects and sends a fresh picture.

## A second device cannot connect

- **Cause**: another device is mirroring. By default, a new device waits until the current one stops.
- **Solution**: stop mirroring on the first device, or turn on **New connection takes over** under **Receiver**.

## The edges of the picture are cut off

- **Cause**: the TV crops the edges of the picture.
- **Solution**: raise **Screen border**, under **Video & audio**, until the thin line shows on all four sides.

## Sound and picture are out of sync

- **Cause**: sound and picture can take different times to play, depending on the TV and the box.
- **Solution**: adjust **A/V** in the quick menu, or **A/V sync** under **Video & audio**. A value above zero delays the
  sound. A value below zero delays the picture.

## Android refuses to install the update

- **Cause**: the installed app and the new APK are not signed with the same key. This happens, for example, with an APK
  you built yourself.
- **Solution**: uninstall the app first, then install the new APK. Uninstalling erases its settings and paired devices.
