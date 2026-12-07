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
- Rate conversion: the phone's music comes at 44.1 kHz and the head unit's inputs take 48 kHz. `daemon/ares.h` converts with a 64-tap windowed-sinc polyphase filter that keeps its state across packets (flat to 20 kHz, about 89 dB clean in `ares_test`); equal rates pass through untouched. The earlier linear interpolation lost 1.5 dB at 10 kHz and 3.4 dB at 15 kHz and left images 20 dB and 11 dB under the tone.
- `msound=1` / `msound=0` on the command line sends the adapter the setting `{"mediaSound":N}` (message 0x19: DVD or CD sound quality; key found in the adapter's `ARMadb-driver`). The adapter stores it and uses it after its next start. Without the option nothing is sent.
- Car microphone (`mic=car`): the adapter is told to use the head unit's microphone (command 7) and gets 16 kHz mono in 20 ms packets (audio message, decode type 5, audio type 3) from the adapter's Siri start (8) or call start (4) until the matching stop (9, 5). The daemon records the car's microphone bus as the valinet fork does: `liba2i_client.so`, input `/output_multich_0`, 22050 Hz, 4 channels; channels 0 and 1 are averaged, amplified (`micgain=`, default 4) and converted in `daemon/amic.h`. This is the raw microphone signal, without the car's echo and noise processing. The head unit's own `/opt/speech/bin/natp.cfg` opens the same bus the same way (`/output_multich_0`, 4 channels, 256 frames, 22050 Hz) and names its channels: 1 and 2 the two microphones, 3 a reference input that the NBT does not use, 4 the Bluetooth downlink. `natp` holds the bus only during voice control or a hands-free call; the router gives it to one client at a time. `mic=box` (15) and `mic=phone` (21) select the adapter's or the phone's microphone; without the option nothing is sent and the adapter keeps its setting.
- Echo canceller (`aec=0` turns it off): the car microphone also picks up the call from the speakers, so the caller heard themselves. `daemon/aec.h` takes the final mix that the audio thread writes to the speakers (48 kHz stereo converted to 16 kHz mono) as the reference and removes it from the microphone with the Speex echo canceller (2048 taps) and its residual echo suppression, both from speexdsp (BSD, vendored in `daemon/speexdsp/`). The delay between the two is not known, so it is found from the loudness envelopes of both signals (cross-correlation, up to 500 ms, a new value is accepted only after three agreeing results) and the filter restarts when it changes. The microphone path adds one 10 ms frame of delay. The canceller restarts every time the microphone opens.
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
- Parking view switched off with its button: the HMI stays on its inactive parking page and takes no plugin request there; only a controller key gets it off that page (same finding in the valinet Android Auto fork). When a return request is not taken for a second, the plugin creates `/dev/shmem/cpd-hmikey` and the daemon sends MENU to the HMI as the controller does: MOST FBlock 0xE5 instance 01, function 0xC20, status, data `01 1D counter state 00 00 01`, press then release, from the controller's address to the HMI's. Both addresses and the counter come from the controller's last key message, the addresses otherwise from its periodic `E5/0F C06`. The HMI (`CHmiCCSController::onCCSPushButton`) drops a message with counter `ff` and the first message after its start, so while no controller key has been seen one `ff` message goes first. The daemon ignores its own two messages when they come back and never sends MENU while CarPlay is on screen.
- What the head unit's MOST server (`/opt/sys/bin/most`, message dispatcher "MSS-MMD") does with a client's message, from its code: the source address is replaced by the client's own (subnet base 0x2000 + client number, so the controller's address we put in has no effect and the message comes back to observers with our address), and a destination inside the subnet (0x2xxx, the HMI) is delivered inside the head unit without going onto the MOST ring. The stock tool `/opt/car/bin/mtp2most` sends messages through the same service.
- Day and night: this HMI has no day/night car data property, so the headlights stand in. The plugin listens to `controls.headlights` (`{"headlights":N}`, 0 = off) and keeps `/dev/shmem/cpd-night` while they are on. The daemon tells the phone the theme (`/tmp/night_mode` at the start of a session, commands 16 / 17 on a change) and, with hardware video, sets the window brightness: 15 by day, 18 by night (`hwday=`, `hwnight=`). The decoder applies a changed `decoder.value` within 2 s while the picture is shown.
- State priority: the HMI refuses a state request whose activity has a lower priority than the page on screen ("Priority of the request state to low" in `HmiMain3D`). The parking and camera page has priority 101, or 104 when `REARVIEW_REGULATION` is coded; a plugin page has 0, so it cannot replace the parking page and the HMI cannot return to it by itself either. An RHMI popup event sets the priority of the whole plugin activity to 102 and it stays. The plugin therefore fires popup event 190 (empty popup page 50) once per session start and closes it at once. Not yet confirmed on the car.
- Adapter items on the entry page: adapter name, active phone (model, system version, address), saved phones (a row connects that phone), disconnect, pairing page, microphone choice, factory reset behind a question. The daemon publishes what the adapter reports in `/dev/shmem/cpd-adapter` (`name=`, `mic=`, `pair=1`, `pin=`, `active=model|os|address`, `dev=address|name|type`); the plugin reads it only while the entry or the pairing page has the focus and writes one word per press to `/dev/shmem/cpd.cmd` (`disconnect`, `connect=<address>`, `pair`, `pairstop`, `mic=box|phone|car`, `factory`).
- Page building blocks, each checked in this head unit's files: free text is an `raDataModel` set with `PluginApp::updateModel(id, BasicString<unsigned short>)` (the stock `SecurityMenu.xml` binds a label to one; `CAbstractButton` and `CAbstractLabel` apply a model value the same way); rows are shown and hidden with property 3; buttons that act at once are `raAction`s with `PluginApp::addHandler(action, delegate)`; the microphone rows are radiobuttons on `raBoolModel`s set by the plugin; the waiting sign is label property 8 (`CAbstractLabel::setProperty` in `HmiMain3D`). Saved phones are eight fixed rows, the stock XML on this head unit has no list component to copy.
- Pairing starts only when the pairing page is opened from the entry page and stops when that page is left or the entry page gets the focus again. The factory reset follows the restart item: question page first, the action runs on the focus of the page behind "Reset".
- The "Car" microphone row is shown only while the file `miccar` exists in the plugin's data folder.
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
| `cpd-adapter` | daemon | Adapter name, microphone, pairing state, active and saved phones |
| `cpd.cmd` | plugin | One command word for the daemon, removed when read |

## Tests

`./build.sh test` runs the mixer checks (`daemon/test/amix_test.cpp`), then builds the plugin for the host against a fake framework (`plugin/test/harness.cpp`) and plays focus, key, camera and parking scenarios in real time.
