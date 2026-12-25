# Roadmap

What is deferred, and why. Each item says what it is and the reason it waits, was kept as an idea or was dropped.

## Planned

Nothing is planned right now.

## Ideas

- **Linux targets**, reusing the native core with Linux renderers (mDNS through Avahi behind the same mDNS port):
  - a **desktop app** with its own window, for a Linux PC;
  - a **kiosk mode** on a small computer plugged into a TV (Raspberry Pi, mini PC), full screen on the local
    display;
  - a **Docker container** without any screen, with its own LAN IP (macvlan), mirroring shown in a web page over
    WebRTC (H.264 passed through, audio converted to Opus), with a web UI.
- **Windows desktop target**: the same receiver as a Windows app (.exe), cross-compiled from Docker with an LLVM
  MinGW toolchain; reuses the native core, with a Windows renderer (Media Foundation or FFmpeg decode, Direct3D 11
  display), mDNS through the Windows DnsServiceRegister API behind the same mDNS port, and the settings UI shared
  with the web target.
- **macOS target**: probably not needed, since Macs on macOS 12 and later receive AirPlay natively ("AirPlay
  Receiver"). To check before dropping it: whether that receiver is available for every user, in every region
  (the European Union included) and on older Macs.
- **The NTP stop guard in lib/**: raop.c checks the RTP object before stopping the NTP one; a local patch should
  check the NTP object itself. Not shown to be reachable, so it waits for the next patch round.
  Cheap and the only one of its kind that could touch stability: fold it into the next UxPlay patch.

## Dropped

- **Upstream: audio stream integrity**: forged audio packets sent from the local network can stop a stream's sound
  until a real packet arrives; it waits for the upstream AirPlay library, which does not authenticate those packets.
  Dropped 2026-12-23: it only guards against someone hostile on the home network; it brings no stability in normal use.
- **No stall at all when a session closes**: a stop still holds the HTTP thread for up to 300 ms while the timing
  thread sits in its receive, so a client that loops SETUP and close in Open mode could keep the receiver mostly
  unresponsive. Interrupting the timing socket before the join would remove it; it waits as it is a short stall.
  Dropped 2026-12-23: a 300 ms pause after a disconnect is not noticeable in normal use; the 3 s freeze is fixed.
- **A brake per device on PIN pairing**: one device trying PINs should not be able to block another device's
  pairing.
  Dropped 2026-12-23: on a home network, many devices trying PINs on the same screen at once does not happen.
- **Ask mode without a held receiver**: in Ask mode, a connection should get its answer without the receiver
  being held while the question is on screen, so other devices are not kept waiting meanwhile.
  Dropped 2026-12-23: not needed for the owner's use; the question is answered in a few seconds.
- **A stronger long-term brake on PIN tries**: repeated wrong PINs over a long time should slow down further, not
  only within one short window.
  Dropped 2026-12-23: not needed on a home network.
- **A fixed PIN**: a PIN chosen once and reused is weaker than a fresh one each time, and pairing is remembered.
- **HDMI-CEC control** (switching the TV on and to the right input): not reachable by a normal app on the target
  boxes.
- **AirPlay video** (videos sent from an app, HLS): code to maintain for little gain; screen mirroring covers it.
- **Protected video (DRM)**: FairPlay Streaming, the films of the Apple TV app and HDCP. Protected video may show
  black or be refused, depending on the source app or player: Apple's FairPlay playback in Safari, the Apple TV app
  and most iPhone and iPad streaming apps blank it on receivers Apple has not certified. Decrypting FairPlay
  Streaming needs Apple's licensing, and HDCP is enforced by the sender, not by the receiver.
