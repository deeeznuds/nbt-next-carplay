# Backlog

## Known problems

- **NO VIDEO and reboot on some starts.** The plugin starts `cpd` about 12 s after the HMI loads, sometimes while Early Video still owns window 1024. The daemon takes the window over; when Early Video shuts down 10 to 30 s later, the driver dies. Fix: the daemon must wait until window 1024 is free (`WalControl info` lists the windows) before creating it. Needs the output of `WalControl info` from the car first.
- **Volume cannot be turned down to 0** with the browser audio source.
- **CarPlay appears late after the head unit wakes.**

## Open work

- Daemon hold6 and plugin v6 (new keys, focus event pool, Open CarPlay button) pass the host scenarios but are not tested on the car yet.
- The daemon no longer has the mode without the plugin. Without a working plugin it never shows the picture; roll back to the previous daemon in that case.

- Adapter items on the entry page pass the host scenarios but are not tested on the car yet. Open points: removing one saved phone (adapter message 0x22 is not confirmed for CarPlay phones), a real pairing-mode command (pairing is "disconnect and hold auto-connect" for now), whether the waiting sign (label property 8) is drawn on a normal page.
- Disabled state and busy ring for the "Open CarPlay" button: needs `libAppFramework.A.so` and `libCoreFramework.A.so` from this head unit to check `PluginApp::setProperty`.
- Echo canceller (`daemon/aec.h`) passes the host test with a synthetic echo but is not tested in the car yet; check that the caller no longer hears themselves and that the CPU load of the daemon stays acceptable.
- Stock microphone with its processing for Siri and calls. Lowest priority.
- Track, artist and album from the dongle (it sends them) to the head unit, so the factory audio views show the real track.
- More dongle features: calls, dark / light theme, launching Maps / Music / Phone from NAV / MEDIA / COM, car GPS to the phone, listing and forgetting paired phones.
- Distribution to testers: binding to a VIN or hardware allow-list, a pre-install checker with backup and rollback, an installer app.

## Tried and dropped

- **Hardware H.264 decoding (Cinemo + MSVDX through MME).** The control path works on `/dev/mme/zone4` (connect, new track session with a valid SQL statement, set track session, play file to output 5), but playing rebooted the head unit every time with no picture and no sound. Dropped; every further attempt has to be worked out offline first.
- **NBT-AAD's video path** (mm-renderer, QNX Screen, LayerManager) exists on NBT Evo only. This head unit has WalServer and io-media-cinemo instead.
- **Quarter-resolution chroma** to save upload time: rejected for picture quality.
