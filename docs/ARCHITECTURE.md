# Architecture

Two parts run on the head unit: the daemon `cpd` and the HMI plugin `libNbtCarPlay.so`. They talk through flag files in `/dev/shmem`.

## Daemon (`daemon/cpd.cpp`)

### Dongle

- Carlinkit CPC200-CCPA on USB (1314:1521), bulk endpoints 0x01 / 0x81, through `libusbdi`.
- Message: 16-byte header (magic `0x55aa55aa`, length, type, `~type`) plus body.
- Types used: 6 video (H.264 Annex-B after a 20-byte header), 7 audio (PCM after 12 bytes), 8 command (one `u32` code), 2 phone plugged, 4 phone unplugged, 170 heartbeat (every 2 s), 153 file.
- Command codes: 100 left, 101 right, 104 / 105 select down / up, 106 back, 113 up, 114 down, 200 home, 203 play/pause, 204 next, 205 previous, 5 Siri, 12 request a key frame.
- Auto connect: 1000 Wi-Fi on, 25 / 24 band 5 GHz / 2.4 GHz, 1002 connect, repeated until video arrives. These must be sent from inside the read loop: sent before it, they block the bulk-out pipe and the session hangs.

### Video

- H.264 is decoded on the CPU with ffmpeg and drawn with OpenGL ES 2 into the daemon's own WalServer window, id 1024, shown and hidden with `/opt/sys/bin/WalControl`.
- Window 1024 is the head unit's `EARLYVIDEO` window. At boot it belongs to the Early Video application inside `NBTCarHUOne` (boot logo, disclaimer, early camera) until the HMI is up and tells it to shut down.
- Two processes must never own one window: the second silently takes it over, the first later hangs in the driver and the head unit reboots. The lock file `/dev/shmem/wal1024.pid` prevents two daemons; it does not protect against Early Video.
- There is no GLSL compiler on the head unit. The daemon reuses the boot animation's precompiled textured-quad shader (`nvshaders.h`) and converts YUV to RGB with blending passes into an off-screen target.
- Texture upload costs about 17 ns per byte by any route, so frames stay YUV and as few bytes as possible are uploaded.
- Frames sent as WAL sprites crash the NVIDIA driver. Do not go back to sprites.
- The rear camera window is 1052 (`cam=1052`): while it is visible the CarPlay window is hidden.

### Audio

- The head unit has no `/dev/snd`. PCM goes through `liba2i_client.so` (A2I shared-memory packages).
- Default: 48 kHz stereo to `input_stereo_3`, the input of the head unit's "browser" audio source. The source is put on the speakers by asking the car's ConnectionMaster (MOST FBlock 0x03) to build connection 0xB8, and removed after 10 s of silence and on exit.
- Fallback (`/var/carplay_noasrc`): float PCM to `input_multich_0` while a silent track plays in the head unit's own player, with MME output 4 detached from zone 4 while the daemon runs.

### Controller

- A passive DSI client on `libsys_dsi_colibry.so.3`: interface `DSYSMOSTServer`, role `MOSTSubSystemIntel`, version 4.4. Nothing is sent to the controller; the HMI receives the same events.
- MOST message in the DSI payload (little endian): `[16]` FBlock, `[17]` instance, `[18..19]` function, `[20]` operation, `[28..31]` data length, `[32..]` data.
- iDrive controller: FBlock 0xE5, instance 1, operation 0xC.
  - Function 0xC10, rotation: `[3..4]` position, big endian, clockwise counts up.
  - Function 0xC20, buttons: `[3]` state (0 released, 1 pressed, 2 held), `[4]` tilt (1 up, 2 right, 4 down, 8 left), `[5]` group (0x00 keys, 0x1D tilt, 0x1E push), `[6]` key bit: 0x01 MENU, 0x02 BACK, 0x04 OPTION, 0x08 COM, 0x10 MEDIA, 0x20 NAV, 0x40 MAP.
- Steering wheel roller: FBlock 0x15, instance 2, function 0xC30, one byte. It is an endless encoder without a detent counter: 0x7e and below while turned down, 0x81 and above while turned up, 0x7f / 0x80 neutral. The daemon repeats the skip every 400 ms while it is held.

## Plugin (`plugin/`)

- An HMI plugin (`PluginApp` of the head unit's `libAppFramework.A.so`), described by `NbtCarPlay.xml`: a "CarPlay" entry under Multimedia, an entry page and an inert hold page.
- While iDrive sits on the hold page nothing in the BMW menus can react to turns, pushes and tilts. The plugin then keeps `/dev/shmem/cpd-hold`; the daemon shows the picture and forwards the controller only while that file exists.
- Hard keys cannot be blocked by a plugin: the HMI always handles them itself.
- The entry page has an "Open CarPlay" button whose action leads to the hold page; the HMI itself makes that move.
- Everywhere else the plugin moves iDrive to the hold page with RHMI focus events. The HMI performs each focus event of an app at most 11 times per start ("FocusEvent counter > 10" in `HmiMain3D`), so the page description holds a pool of 500 events and the plugin uses each one 10 times.
- BACK, OPTION, MEDIA, COM and tilt left / right belong to CarPlay, but the HMI still acts on them (BACK and tilt left go back in its history). The daemon stamps `cpd-rehold` with the time of the press; when the hold page loses the focus within 2 s of it, the plugin sends one focus event and keeps the picture on screen.
- With the hold page open and no session, the picture stays hidden and appears when the session starts.
- Parking view: the plugin listens to the car data property `sensors.PDCStatus` (1 = parking view on screen), hides CarPlay while it is on and brings it back afterwards.
- The plugin starts `cpd` itself about 12 s after the HMI loads it, earlier than `customer.sh`.
- Safety: three HMI runs in a row shorter than 45 s switch the plugin off (`boots` file).

### Flag files in `/dev/shmem`

| File | Writer | Meaning |
|---|---|---|
| `cpd-live` | daemon | A CarPlay session is delivering video |
| `cpd-hold` | plugin | The hold page has the focus: show the picture, take the controller |
| `cpd-leave` | daemon | A key that leaves CarPlay was pressed |
| `cpd-rehold` | daemon | Time stamp of the last key CarPlay keeps: return to the hold page if it is lost within 2 s |
| `cpd-show` | daemon | The camera is gone and CarPlay was on screen before it |
| `cpd-adapter` | daemon | What the dongle reports, one `key=value` per line: `name` (its Bluetooth name), `mic` (`box` or `phone`), `pair=1` and `pin=<digits>` while pairing mode is on, `active=model|os|address` while a phone is connected, one `dev=address|name|type` per remembered phone, the last connected first |
| `cpd.cmd` | plugin or a shell | Words for the daemon. Dongle management: `disconnect`, `connect=<address>`, `pair`, `pairstop`, `mic=box`, `mic=phone`, `factory` |

The dongle management words are not tested on the car yet. The 4-byte body of the factory reset message is not known and is sent as zero.

## Tests

`./build.sh test` builds the plugin for the host against a fake framework (`plugin/test/harness.cpp`) and plays focus, key, camera and parking scenarios in real time. It also runs the checks of the dongle state parser (`daemon/test/adapter_test.cpp`).
