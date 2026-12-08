# nbt-next-carplay

Apple CarPlay on the factory BMW NBT head unit (the original NBT, not NBT Evo) through a Carlinkit CPC200-CCPA adapter. The picture is shown on the factory display, the sound plays through the car speakers, and the iDrive controller and the steering wheel control it.

Tested on one car: BMW F16 (X6), NBT-B069, QNX 6.5.0. Other head units and software levels are untested.

**Use at your own risk.** This is a home-made modification, not a BMW or Carlinkit product. A wrong step can reboot the head unit or leave it without a picture. Make a backup before you install anything and know how to roll back (see `docs/HEAD-UNIT.md`). The author gives no warranty and takes no responsibility for any damage.

## How it works

```
iPhone --Wi-Fi--> Carlinkit adapter --USB--> head unit: cpd (daemon) --> display, speakers
                                                         ^
                                              HMI plugin (menu entry, keys)
```

The phone talks to the adapter, never to the head unit's own Bluetooth. The adapter hands the daemon `cpd` the CarPlay video (H.264) and audio over USB and takes touch, key and microphone data back. `cpd` runs on the head unit and does the rest:

- decodes and draws the picture in its own window on the factory display (with the head unit's hardware H.264 decoder if `nbt_decoder` is installed, otherwise on the CPU);
- mixes the sound into the head unit's audio path;
- reads the iDrive controller, the buttons and the steering wheel roller from the car's MOST bus and sends them to the phone;
- hides CarPlay while the rear camera or the parking view is on screen and brings it back afterwards.

The HMI plugin adds the "CarPlay" entry to the Multimedia menu, keeps the BMW menus from reacting to the controller while CarPlay is on screen and starts `cpd`. The two parts talk through small flag files in `/dev/shmem`. Details: `docs/ARCHITECTURE.md`.

## Features

- CarPlay at 1280x480 and 30 frames per second on the factory display.
- Control with the iDrive controller (turn, push, tilt), the BACK, MEDIA, TEL and MENU keys and the steering wheel roller.
- Sound through the car speakers with the head unit volume (down to zero). Navigation prompts lower the music, phone notification sounds are mixed in.
- Day and night picture: the headlights decide, and the phone gets the theme when it connects.
- CarPlay yields to the rear camera and the parking view and returns by itself.
- Adapter page in the CarPlay menu: adapter name, the connected phone, saved phones (tap one to connect it), disconnect, pairing a new phone with a PIN, microphone choice (adapter, phone, car microphone), factory reset.
- "Restart NBT" item for a full restart after an update, without waiting for the car to sleep.
- Menu texts in ten languages.

## Controls in CarPlay

| Control | Action |
|---|---|
| Turn the controller | Previous / next element |
| Push the controller | Select |
| Tilt up, down | Up, down |
| Tilt right, left | Next, previous track |
| BACK | CarPlay home |
| OPTION, RADIO, NAV | Nothing; CarPlay stays on screen |
| MEDIA | Play / pause |
| TEL | Siri |
| MENU | Leave to the BMW menu (the only key that leaves) |
| Steering wheel roller | Next / previous track |

CarPlay is opened from Multimedia > CarPlay > Open CarPlay. It also comes up by itself when the phone connects, after the rear camera and after the parking view.

## Requirements

- BMW with the original NBT head unit (iDrive ID4, QNX 6.5.0, x86), root SSH access through ENET.
- Carlinkit CPC200-CCPA adapter in the head unit's USB port.
- Head unit coding (for example with BimmerCode), block HU_NBT: `A4A_REMOTE_APPS`, `REMOTE_HMI` and `CONNECTED_DRIVE` set to `aktiv`. Without it the HMI does not load plugins.
- For hardware video: `nbt_decoder` from the [nbt-android-auto](https://github.com/JayJay3071/nbt-android-auto) project (GPL-3.0). It is not part of this repository; without it the picture is drawn on the CPU.

## Install

Files and where they go on the head unit:

| File | Destination |
|---|---|
| `out/cpd` | `/fs/sda0/carplay/cpd` |
| `nbt_decoder` | `/fs/sda0/carplay/nbt_decoder` |
| the five files of `out/NbtCarPlay.tar` | `/var/opt/hmi/data/rw/Plugins/NbtCarPlay/` |
| empty file `carplay_f6` | `/var/` (selects the sound path that is tested) |

The commands, the order, the rules that keep the head unit from rebooting and the rollback are in `docs/HEAD-UNIT.md`. The HMI loads a new plugin only when it starts: use the "Restart NBT" item, or let the car sleep.

## Build

Needs the private `nbt-toolchain` repository next to this one (or its path in `NBT_TC`), plus `python3`, `clang`, `ld.lld` and `g++`.

```
./build.sh daemon    # out/cpd
./build.sh plugin    # out/NbtCarPlay.tar
./build.sh test      # daemon and plugin checks on the host
./build.sh all       # daemon and plugin
```

Run `./build.sh all` and `./build.sh test` before every pull request.

## Known limits

- The theme of CarPlay follows the headlights only when the phone connects; the phone ignores a change during a session.
- With the car microphone the other side of a call can hear their own voice.
- There is no installer yet; the files are copied by hand.

## Documentation

| File | Content |
|---|---|
| `docs/ARCHITECTURE.md` | How the daemon and the plugin work |
| `docs/HEAD-UNIT.md` | Hardware, paths, switches, install and rollback |
| `docs/BACKLOG.md` | Known problems and open work |

## Contributing

Pull requests and bug reports are welcome. Work in a branch and open a pull request; `main` is what runs in the car and is the rollback. Describe what you tested and on which head unit. By sending a contribution you agree that it is under the licence below.

## Licence

[PolyForm Noncommercial License 1.0.0](LICENSE). You may use, change and share the software for noncommercial purposes. You may not sell it or sell it installed in cars. The plugin is derived from nbt-android-auto and NBT-AAD, both under the same licence; their notices at the top of the plugin source must stay.
