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
- The audio header is `decodeType u32`, `volume float`, `audioType u32`. A 1-byte payload is a command, a 4-byte payload is a volume command (`volume` to reach over `volumeDuration` seconds for that `audioType`), anything longer is PCM.
- Two streams are mixed: `audioType` 1 (media) and everything else (notifications, navigation, Siri) each have their own buffer and gain. The dongle's volume commands ramp the gain, so media is lowered while the other stream plays. Gains go back to 1 when a phone connects. The mixing maths is in `daemon/amix.h`.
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
- State priority: `CHmiStateManager::requestState` refuses a state when the page on screen has a higher priority ("Priority of the request state to low"). The parking and camera page (`CParkingActivity`) has priority 101, or 104 when `REARVIEW_REGULATION` is coded; other pages have 0. The HMI itself leaves that page only with forced requests (`forceState`), and its own return after the parking view does not reach a plugin page: the parking page stays on screen, inactive, and focus events are ignored until MENU is pressed.
- Forced return: the plugin runs inside `HmiMain3D`, so after the parking view it calls the HMI's own `forceState` for the hold page (`hmi` namespace in the plugin source). It learns the state numbers at run time with `getFocusStateID`: the hold page while it has the focus, the parking page while `PDCStatus` is 1. It forces only when the focus is still on that parking page, the state manager is idle and the call runs on the HMI thread; never from the sensor callback. Otherwise it falls back to focus events.
- The addresses are those of the `HmiMain3D` of this head unit (unpacked md5 `eeb79381fe9fff0963cb7d35f8edd84f`). Before the first use the plugin reads its own process through `/proc/self/as`, compares 24 code bytes of every function and the vtable slots, and switches the forced return off when anything differs (`force: off, HMI check N` in the log; negative N is final, positive N means not initialised yet).
- A `force` file is written to the plugin folder before the forced request and removed after it. If it is still there at the next start, the forced return stays off. A `noforce` file switches it off by hand. At most three forced requests a minute.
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

### HMI functions used by the forced return

| What | Address |
|---|---|
| `CHmiStateManager` vtable (`requestState` in slot 0x2c, `forceState` in slot 0x34) | 0x9619228 |
| `CHmiStateManager::forceState(state)` | 0x8984888 |
| `CHmiStateManager::requestState(state, history)` | 0x8989ab8 |
| `CHmiStateTree::getFocusStateID(root)`, tree at state manager + 0x6c, root -0x400 | 0x898d916 |
| Request in progress / queued request in progress, bytes of the state manager | +0x2f, +0x30 |
| `LegacyFW` singleton guard, its `IHmiContext*` (service 10 is the state manager) | 0x98c0f50, 0x98c101c |
| `IHmiIntegrator` instance pointer, `CHmiIntegrator` vtable, "called from another thread" (slot 0x7c) | 0x99a17cc, 0x960bd00, 0x891acfe |

## Tests

`./build.sh test` runs the mixer checks (`daemon/test/amix_test.cpp`), then builds the plugin for the host against a fake framework (`plugin/test/harness.cpp`) and plays focus, key, camera and parking scenarios in real time. With the unpacked `HmiMain3D` at hand (`NBT_HMI_BIN`, default `../hmix/HmiMain3D.bin`) it also maps that binary into a 32-bit host process and runs the plugin's HMI calls against the real machine code with fake objects (`plugin/test/hmi_calls.cpp`).
