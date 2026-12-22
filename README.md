# Sound Keeper for Linux

[日本語](README.ja.md)

A Linux (PipeWire) port of [vrubleg/soundkeeper](https://github.com/vrubleg/soundkeeper) v1.3.7. It keeps playing a nearly silent signal to prevent audio outputs such as SPDIF and HDMI from going to sleep.

## Build and install

Requirements: a C++20 compiler, make, pkg-config, libpipewire, libsystemd

```sh
make
make install    # installs to ~/.local/bin and adds a systemd user unit
systemctl --user daemon-reload
systemctl --user enable --now soundkeeper
```

To change the settings, run `systemctl --user edit soundkeeper` and add:

```ini
[Service]
ExecStart=
ExecStart=%h/.local/bin/soundkeeper digital
```

## Usage

```sh
soundkeeper [settings...]
```

As in the original, settings are given as arguments or in the executable file name (e.g. `SoundKeeperSineF10A5`).

| Devices | Description |
| --- | --- |
| `primary` | The default output (default) |
| `all` | All hardware outputs |
| `digital` | SPDIF and HDMI only |
| `analog` | Everything except SPDIF and HDMI |
| `marked` | Outputs with `!` in their name (including virtual sinks) |

| Signal | Description |
| --- | --- |
| `fluctuate` | The smallest non-zero sample 50 times per second (default) |
| `openonly` | Only opens the output |
| `zero` | Silence |
| `sine` | Sine wave (1Hz, 1% amplitude) |
| `white` / `brown` / `pink` | Noise (1% amplitude) |

Parameters: `-f` frequency (Hz), `-a` amplitude (%), `-l` play time (s), `-w` waiting time (s), `-t` fade time (s)

| Other | Description |
| --- | --- |
| `sleepd` | Pause while all displays are off |
| `sleepl` | Pause while the session is locked (requires a locker that sets logind's `LockedHint`) |
| `sleepy` | Both of the above |
| `remote` | Include network outputs |
| `kill` | Stop the running instance |
| `--verbose` | Print logs |

The names used by `marked` can be changed with a WirePlumber rule (`~/.config/wireplumber/wireplumber.conf.d/51-mark.conf`).

```
monitor.alsa.rules = [
  {
    matches = [ { node.name = "alsa_output.pci-0000_00_00.0.hdmi-stereo" } ]
    actions = { update-props = { node.description = "HDMI !" } }
  }
]
```

## Differences from the original

- Uses the native PipeWire API instead of WASAPI.
- On devices where PipeWire applies the volume in software, `fluctuate` compensates for it so that the samples are not rounded down to zero. Nothing reaches the device while it is muted or at zero volume.
- There is no idle timer or suspend monitoring, since audio playback blocking system suspend is a Windows-specific issue.
