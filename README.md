# c5-bench-vtx

An ESP32-C5 that transmits an analog NTSC test scene on 5.8 GHz FM, as a repeatable video source for testing FPV receivers. It needs no video hardware: the C5's Wi-Fi PHY sends a CW tone, and the firmware frequency-modulates it by writing the tone generator's NCO from a tight loop.

![The test scene](docs/scene.gif)

The scene has colour bars, four boxes moving at different speeds, multiburst (about 0.6 to 4.2 MHz) and a grey staircase. A full-height white bar moves one tile right each frame, so a receiver that tears or stitches frames shows it with a step. The GIF is rendered from the scene code (`mise run gif`), not captured over the air, so it shows the ideal picture.

## Hardware

Any ESP32-C5 board with USB (tested on a Seeed XIAO ESP32-C5) and a 5.8 GHz antenna. The console is the C5's built-in USB-serial-JTAG. A heatsink is recommended. The user LED (GPIO 27 on the XIAO, set in menuconfig under Bench VTX) stays lit while powered and blinks about once a second while broadcasting.

![A Seeed ESP32-C5 with antenna](docs/c5-bench-vtx.jpg)

## Setup

- ESP-IDF v6.1, installed under `~/.espressif` (the tasks source `~/.espressif/tools/activate_idf_v6.1.sh`).
- [mise](https://mise.jdx.dev) for the tasks below, and picocom for the console (`brew install picocom`).

## Tasks

```bash
mise run build     # build the firmware
mise run flash     # build and flash the C5
mise run console   # open the console in picocom (Ctrl-A Ctrl-X to quit)
mise run web       # open the control page in Chrome
mise run gif       # regenerate docs/scene.gif after changing the scene
```

`flash` and `console` use the only ESP USB-serial port attached. With more than one ESP board on the bench they refuse to guess: set `PORT=/dev/cu.usbmodemXXXX`, or keep it in an untracked `mise.local.toml` under `[env]`.

## Web control

`tools/vtxweb.html` controls the C5 from Chrome or Edge over Web Serial, with no server: broadcast on/off, a band and channel grid, power, chip temperature, and a console line for anything else. Open it straight from disk (`mise run web`) and click Connect C5. It keeps the port only if the board answers like a bench VTX, and only while the tab is in view, so other tools can flash boards while it's in the background. Click the port chip to release it before `flash` or `console`. Add `?fake` to the URL to try the page with a simulated C5.

## Console

```text
tx on           broadcast the scene on the last channel
tx on R1        broadcast on R1 (5658 MHz)
tx F4 60        change channel and power while broadcasting
tx 5745         any frequency in MHz from 5150 to 5950
tx off          stop
tx              show the state
status          state, channel, power, chip temperature, uptime and MAC
```

Channels are band and number (A, B, E, F, R or L, 1 to 8) or MHz. The optional last number is the PHY's power backoff, in 0.25 dB steps (default 80, the lowest, roughly 0.6 mW). Below 20 needs `force` on the end (`tx R1 0 force`), because a continuous carrier at that power overheats the C5 within a minute.

Estimated output, taking backoff 0 as the datasheet's 18 dBm typical for 5 GHz 802.11a (ESP32-C5 datasheet, Table 6-8). Not measured: the CW tone, the scene's NCO amplitude and the board's antenna path can each move it a few dB.

| backoff                                                                                                                                                                                                                                                                                 | dBm | mW   |
| --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | --- | ---- |
| 0                                                                                                                                                                                                                                                                                       | ~18 | ~60  |
| 20                                                                                                                                                                                                                                                                                      | ~13 | ~20  |
| 40                                                                                                                                                                                                                                                                                      | ~8  | ~6   |
| 60                                                                                                                                                                                                                                                                                      | ~3  | ~2   |
| 80 (default)                                                                                                                                                                                                                                                                            | ~-2 | ~0.6 |
| It starts broadcasting as soon as it's powered, on R1 at first. The on/off state, channel and backoff are saved in flash and used after a reboot, so a board left off with `tx off` stays off. The console keeps working while it broadcasts; there's no line editing beyond backspace. |

`help` lists the rest, which are for working on the transmitter: `scene <ms>` plays the scene in the foreground and reports its frame timing, and `tlcal` and `tlset` measure and set the timing model.

## How it works

See [NOTES.md](NOTES.md) for the development history: how the FM, colour subcarrier and sync are generated, the C5's store timing and how it was calibrated against a receiver, and the tile player behind the moving scene.
