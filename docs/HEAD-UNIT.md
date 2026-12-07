# Head unit

## Hardware

- BMW F15 X5, original NBT (not Evo), iDrive ID4, HMI build "hmi2012", hardware NBT-B069.
- QNX 6.5.0, x86 (Intel Atom), NVIDIA graphics behind WalServer.
- Display 1280x480, no touch. Input is the iDrive controller (ZBE3) and the steering wheel, both read over MOST.
- Body controller BDC2.
- Dongle: Carlinkit CPC200-CCPA, USB 1314:1521. The phone connects to the dongle only, not to the head unit's Bluetooth.

## Coding needed for the plugin

`HU_NBT`: `A4A_REMOTE_APPS = aktiv`, `REMOTE_HMI = aktiv` (and `CONNECTED_DRIVE = aktiv`). Without them the HMI never loads plugins.

## Paths

| Path | What |
|---|---|
| `/fs/sda0/carplay/cpd` | Daemon. `cpd.prev` next to it is the previous version |
| `/var/opt/hmi/data/rw/Plugins/NbtCarPlay/` | Plugin files |
| `/opt/sys/bin/customer.sh` | Autostart script run by the head unit. The plugin also starts `cpd` itself |
| `/var/carplay.log` | Autostart and daemon output |
| `/dev/shmem/cpd.log`, `/dev/shmem/cpd-plugin.log` | Daemon and plugin logs (RAM, lost at power off) |

## Switches

| File | Effect |
|---|---|
| `/var/carplay_off` | Daemon is not started. Created automatically after 4 fast crash reboots |
| `/var/carplay_bootcnt` | Boot counter of that guard |
| `off` in the plugin folder | Plugin does nothing |
| `nostart` in the plugin folder | Plugin does not start `cpd` |
| `noauto`, `nopdc` in the plugin folder | No automatic show, no parking view handling |
| `boots` in the plugin folder | Plugin start counter; three short HMI runs in a row switch the plugin off |
| `/var/carplay_noasrc` | Old audio path (silent track) instead of the browser source |
| `/var/carplay_f6` | Audio as a main source: connection F6, input `input_stereo_1`, no silent track. Wins over `carplay_noasrc`. The source is taken when CarPlay comes on screen and again after a key CarPlay keeps |
| `/var/carplay_hw` | Not needed any more, the hardware path is the default (`hw=0` on the command line turns it off, a missing `nbt_decoder` or `/var/carplay_hwfail` means software drawing). Video through the head unit's own H.264 decoder: the daemon starts `/fs/sda0/carplay/nbt_decoder` once per start of the head unit and pipes the stream to it. No rear camera detection in this mode; the plugin hides CarPlay for the parking view |
| `/var/carplay_hwfail` | Written by the daemon when the decoder stops reading; while it exists the daemon draws in software |

## Commands

All commands run on the owner's Mac.

Stop the daemon:

```
ssh nbt 'slay cpd'
```

Install a daemon build, keeping the old one:

```
ssh nbt 'mount -uw /fs/sda0; cp /fs/sda0/carplay/cpd /fs/sda0/carplay/cpd.prev; slay cpd; sleep 1; cat > /fs/sda0/carplay/cpd; chmod +x /fs/sda0/carplay/cpd' < out/cpd
```

Roll back:

```
ssh nbt 'mount -uw /fs/sda0; slay cpd; sleep 1; cp /fs/sda0/carplay/cpd.prev /fs/sda0/carplay/cpd'
```

## Things that bite

- `/fs/sda0` is read-only after every boot: `mount -uw /fs/sda0` before writing.
- The HMI loads plugins only at start, and its starter entry never restarts it. A new plugin is picked up after the car has slept.
- Replacing the plugin library in place while the HMI has it loaded can crash the HMI. Unpack somewhere outside `Plugins`, then move the files in.
- A second folder with a manifest inside `Plugins` is loaded as a second plugin.
- `shutdown -S reboot` leaves the display without signal for a long time. Do not use it.
- Holding the volume knob does not restart this head unit.
- There is no `head` binary on the head unit.
