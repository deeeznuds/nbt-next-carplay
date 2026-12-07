# nbt-next-carplay

Apple CarPlay on the factory BMW NBT head unit (the original NBT, not NBT Evo) through a Carlinkit CPC200-CCPA dongle: picture on the factory display, sound through the head unit, control with the iDrive controller and the steering wheel.

## Layout

| Path | Content |
|---|---|
| `daemon/` | `cpd`: video, audio and controller daemon |
| `plugin/` | HMI plugin: the "CarPlay" entry under Multimedia, keeps the BMW menus from reacting to the controller |
| `build.sh` | Build and tests |
| `docs/` | Architecture, head unit notes, backlog |

## Build

Needs the `nbt-toolchain` repository next to this one (or its path in `NBT_TC`), plus `python3`, `clang`, `ld.lld` and `g++`.

```
./build.sh daemon    # out/cpd
./build.sh plugin    # out/NbtCarPlay.tar
./build.sh test      # plugin scenarios on the host
```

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

## Licence note

The plugin is derived from nbt-android-auto and NBT-AAD, both under PolyForm Noncommercial 1.0.0. Their notices at the top of the plugin source must stay.

`daemon/speexdsp/` is a copy of the Speex DSP library (BSD licence, see `daemon/speexdsp/COPYING`).
