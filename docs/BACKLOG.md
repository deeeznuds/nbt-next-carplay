# Backlog

## Known problems

- **NO VIDEO and reboot on some starts.** The plugin starts `cpd` about 12 s after the HMI loads, sometimes while Early Video still owns window 1024. The daemon takes the window over; when Early Video shuts down 10 to 30 s later, the driver dies. Fix: the daemon must wait until window 1024 is free (`WalControl info` lists the windows) before creating it. Needs the output of `WalControl info` from the car first.
- **Volume cannot be turned down to 0** with the browser audio source.
- **CarPlay appears late after the head unit wakes.**

## Open work

- Dongle menu on the CarPlay page. Daemon side is done (`cpd-adapter`, management words in `cpd.cmd`). The page itself needs free text, a list and action handlers in the plugin; `HmiMain3D` on this head references `PluginApp::updateModel(unsigned, Parcel const&, unsigned char)`, `Parcel::writeString` and `setProperty`, the calling convention must be read from the head unit's own `libAppFramework.A.so` first. Labels (Russian, English follows the system language): "Адаптер" name row, "Активное устройство", "Нет подключений", "Сохраненные устройства"; a row in the list connects that phone; actions: disconnect, pairing mode, microphone adapter or phone, factory reset behind a confirmation page. Pairing mode opens a waiting page (adapter name to pick on the phone, PIN if the dongle sends one, busy indicator, cancel); it closes when a phone connects or after a minute with a "not found" text. `pairstop` only clears the state: no dongle message that ends pairing is known.
- Daemon hold6 and plugin v6 (new keys, focus event pool, Open CarPlay button) pass the host scenarios but are not tested on the car yet.
- The daemon no longer has the mode without the plugin. Without a working plugin it never shows the picture; roll back to the previous daemon in that case.

- Disabled state and busy ring for the "Open CarPlay" button: needs `libAppFramework.A.so` and `libCoreFramework.A.so` from this head unit to check `PluginApp::setProperty`.
- Stock microphone with its processing for Siri and calls. Lowest priority.
- Track, artist and album from the dongle (it sends them) to the head unit, so the factory audio views show the real track.
- More dongle features: calls, dark / light theme, launching Maps / Music / Phone from NAV / MEDIA / COM, car GPS to the phone, listing and forgetting paired phones.
- Distribution to testers: binding to a VIN or hardware allow-list, a pre-install checker with backup and rollback, an installer app.

## Tried and dropped

- **Hardware H.264 decoding (Cinemo + MSVDX through MME).** The control path works on `/dev/mme/zone4` (connect, new track session with a valid SQL statement, set track session, play file to output 5), but playing rebooted the head unit every time with no picture and no sound. Dropped; every further attempt has to be worked out offline first.
- **NBT-AAD's video path** (mm-renderer, QNX Screen, LayerManager) exists on NBT Evo only. This head unit has WalServer and io-media-cinemo instead.
- **Quarter-resolution chroma** to save upload time: rejected for picture quality.
