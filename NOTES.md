# C5 CW TX experiment

ESP-IDF v6.1 `examples/phy/cert_test` built for esp32c5 (console on USB-Serial/JTAG). Test board: MAC 10:bd:a3:c7:fa:48, `/dev/cu.usbmodem11201`.

- `wifiscwout -e 1 -c <chan> -p <backoff>` starts a CW tone via `esp_phy_wifi_tx_tone` (librftest.a), `-e 0` stops. Backoff unit is 0.25 dB.
- 5 GHz channels (36, 165) are accepted; the 2.4 GHz-only doc range (1~14) is not enforced.
- Back-to-back `-e 1` with a new `-p` while running is accepted without a stop.
- Not yet verified over the air: no free receiver (the C5VRX receiver port is held by another process, P4 off limits).

## P4 verification (tools/sweep.py, tools/analyze.py)

P4 (USB 303a:8000, shown as "C5VRX Receiver") captured 500k-sample bursts at 40 MS/s with C5VRX `iqcap.py`, tuned to 5825 MHz, while the test C5 sent CW on ch 165.

- Carrier lands at +0.02 MHz from 5825, 55-65 dB over the spectrum median.
- Backoff 400, 240, 160, 120: peak stays 62-65 dB over median, so the receiver sees no clear power change across these steps (the receiver AGC or a TX power floor is hiding it). Backoff 80 and 40 show 45 and 55 dB with early-burst clipping, AGC-dominated.
- Amplitude vs backoff needs AGC held fixed on the receiver, not done.

## Fixed-gain sweep (tools/fixedgain.py, tools/latency.py)

The first sweep was misleading: `iq start` re-settles the receiver gain on the tone every run. With `c5 send gain N` after `iq start` the gain stays put. Control with TX off is 15-27 dB abs, so the tone is real.

Gain 46, peak power in dB (abs) vs backoff (0.25 dB units): 0: 72.7, 16: 68.7, 32: 65.7, 48: 62.0, 64: 55.2, 80: 44.0. Backoff 96 to 400 all give about 83 dB, higher than backoff 0, so values above ~88 fall outside the calibrated range and give a strong tone instead of a weak one. Use 0..80 (0-20 dB down).

Step 0 to 64 mid-capture: envelope settles within ~1 ms (disturbance from 12.5 to 13.4 ms into the capture), amplitude 4.2 to 2.2. Host-to-air delay is not measurable this way.

## NTSC colour transmit (main/cmd_ntsc.c, main/ntsc_gen.h, main/ntsc_tx.S, tools/gen_ntsc_tx.py)

Result: the P4's own decoder locks to the test C5 and renders colour bars in colour (burst 5.5k to 6.7k against the 700 threshold, 231 of 262 hsyncs a field, vsync found), continuously for 18 s with 6-frame bursts and for 12 s gapless.

Store timing (`sbench`, `lbench` history in git): a store to 0x600a041c takes 15 cycles and the next store waits for it, so one register at a time (the 10-bit word, freq bits 11:2) gives at most 16 MS/s. An A+F pair is 30 cycles. A load from SRAM issued after a store waits for the store to finish and costs about 6 more cycles, but extra loads in the same batch cost about 0.2 each (8 loads right after a store: 28 cycles). Nops after a store are hidden behind it.

Loop design: 3 samples packed per word (10 bits each), 8 words loaded per group, 24 stores per group at 16 to 17 cycle spacing, then the load stall interval (about 28 cycles). Average 16.7 cycles a sample, about 14.3 MS/s. `tools/gen_ntsc_tx.py` writes the unrolled assembly (19 groups, 456 samples, one half line) and `ntsc_sched.h` with the CPU cycle offset of every store. The encoder evaluates the composite (sync, burst, chroma) averaged over each sample's actual hold interval, so the uneven spacing does not distort the 3.58 MHz chroma. Timing is quantised (about 3 cycles, adding a nop in some places changes nothing and in others adds 3), so the half line length is calibrated by measurement: 7626.69 cycles over real frames, 8,008,030 cycles a frame (29.97 Hz), line 63.55 us.

Quantisation drops the 2 low freq bits, so there are about 49 levels from sync tip to white at 1.4 words per IRE. `base` defaults to -40 words, which puts blanking 1.5 MHz below the carrier so sync tip to peak chroma spans about -3.8 to +4.0 MHz in a host simulation, centred inside the ±6.67 MHz the P4's 13.33 MS/s decoder follows without wrapping (at 0 the top reached +5.7 MHz).

`dither=1` (error feedback) smooths the ramp but adds noise on the receiver (more clicks, higher sync tip noise); `dither=0` gives steps in the ramp and cleaner bars.

The 35 degree `hue` this once needed was a timing error. Over-the-air chroma phase (cap/nt4.bin) drifted 1.8 degrees/us within each half line and jumped back at its end, splitting the green bar: each normal group runs about 0.57 cycles longer than the generator's model and the last group makes it up. `gen_ntsc_tx.py` now adds that to the store times in `ntsc_sched.h` (the assembly is unchanged), and a host simulation of the TX with that timing decodes correct bars at `hue` 0, the new default (`tools/ntsc_dump.c` and `tools/txsim.py`: bar phase errors within 3.5 degrees, against up to 30 with a 60 degree jump in the capture).

The rainbow moiré in the ramp and grey areas of the October pictures came from the receiver, not the C5: that capture carries an I/Q DC offset of -16 dB at exactly 0 Hz in the receiver's frame, which beats with the carrier at the video level's frequency and lands in the chroma band for mid greys. Subtracting it clears the moiré. The P4 decoder has tracked and removed I/Q DC since November. Burst amplitude at the receiver is about 12 IRE for 20 sent (FM bandwidth, hold and demod filtering), burst frequency within about 0.5 kHz of nominal in the P4's time base.

Commands (console, `. ~/.espressif/tools/activate_idf_v6.1.sh`, app partition flash only): `wifiscwout -e 1 -c 165 -p 40` first, then `ntx <ms> [base wpi pattern burst sat mono dither hue amp_end seg ramp_frames gapless]`. The first `ntx` with new arguments builds the tables (about 1 s); later ones with the same arguments start at once, so prime it before capturing. `ntanim <ms> [frames]` loops a coloured block moving across a grey band from SRAM tables (24 frames fits, about 44 KB heap left). `ntcal` times the player.

Interrupts and watchdogs: the player runs with interrupts off. The interrupt watchdog (300 ms) is now disabled in sdkconfig.defaults, and the task watchdog was already off, so `ntx ... gapless=1` plays one continuous call (a pass counter in the player loops the frame list); 12 s ran with no hiccup. Without it, bursts of 6 frames (200 ms) with a 300 us gap also hold the P4 lock.

Power during video: the tone amplitude is bits 17:10 of 0x600a041c (216 at backoff 0 down to 136 at backoff 80, 0 beyond 120). Passing a different amplitude per `nt_play` call (every `seg` half lines) ramps power with the video running; the I/Q envelope followed the ramp in steps of 3.3 ms, though over 40 amplitude units it moved only about 10 dB at the receiver. The P4 decoder lost sync at the bottom of a fast ramp since its gain follows slowly.

PSRAM: the test XIAO ESP32-C5 reports no embedded PSRAM (esptool flash-id shows 8 MB flash only), so a PSRAM loop was not possible. Frames come from SRAM tables (about 150 KB free), so a loop needs the picture built from a small set of reusable half-line tables; reading a full-rate waveform from PSRAM or flash would stall the cache far longer than the 28-cycle load window allows.

Open: vertical position of the picture wanders a little between grabs with burst gaps (not seen gapless in a short check), the decoder reports many broad pulses "outside the vsync window", and sync/burst SNR is limited by receiver noise at this level (clicks), not checked with an antenna.

## On air after the timing fix (2026-12-14)

P4USB on 5825 MHz, test C5 at backoff 40, `ntx 9000 -40 1.4 0 20 1 0 1 0 -1 0 105 0 1`: the P4's decoder locks (231/262 hsyncs, burst 5740, blanking -1524 kHz, sync tip -3698 kHz, as designed) and shows correct bars with an unbroken green bar. In the I/Q capture (cap/nt5.bin) the bar phase errors are -3 to +3 degrees in the first half line and +7 to +14 in the second, against up to 30 with a 60 degree jump before. The second half sits about 2 cycles off the model; not corrected yet.

Left: a faint rainbow around mid-grey in the ramp, where the carrier is about 1.5 MHz from centre, which fits an I/Q image beating at twice that offset, and the top 20 rows of the P4's picture still show unlocked lines after vsync, as they did in October.

## Moving pattern: ntbounce

`ntbounce <ms> [colour=1..6] [positions=32] [w=120] [h=40]` bounces a colour box diagonally over a grey band, with bars above and a ramp below. Each of the horizontal positions has its own tables, built only for the half lines the box touches (about 100 KB at 32 positions); vertical motion only rewrites list entries. One frame list is patched in place: each frame plays all but its last five half lines (blank lines 261 and 262), the patching runs in their place, and the next frame starts on the cycle counter, so the sync train keeps its timing with two hsyncs missing before vsync. It runs with interrupts off for the whole `ms`. P4USB stays locked (231/262 hsyncs) through 40 s runs.

A `video grab` of a P-frame decodes in ffmpeg as a flat grey picture with no error, so grabs need a check that the picture is not flat.

## Tile scene: scene (main/cmd_scene.c, main/tile_scene.h, main/tile_gen.h, main/tile_tx.S)

`scene <ms> [first frame]` plays colour bars, three boxes moving at 3, 6 and 9 pixels a field (each also bouncing vertically, both fields move), a block frame counter (three rows of ten squares for hundreds, tens and ones), a patch stepping round the hue circle every 4 frames, multiburst (about 0.6 to 4.2 MHz) and a six-step staircase. `tools/scene_gif.py` renders the ideal picture to `docs/scene.gif` from the tile definitions (`tools/scene_render.c`). Start the tone first (`wifiscwout -e 1 -c 165 -p 70`). The first run after boot or `tlset` spends about 4.5 s building 85 tile families (95 KB of heap).

`tl_play` builds every 24-sample group from its own tile, so moving objects cost one list rewrite per frame, not a frame table per position. Each tile family holds 32 phase variants and the player picks the one for the group's subcarrier phase from a per-phase-class offset table. Sync and burst tiles have the exact phase of their group.

The C5's timing is not what the instruction count says. Stores within a group run about 16.05 cycles apart (16 instructions). A normal group always takes about 398.75 cycles: its load window waits on the bus and absorbs any nops added there or inside the group. Only the last group's pad lengthens the half line, which `gen_tile_tx.py` sets to 37 for 7626.06 cycles (NTSC wants 7626.67). `tlset <hl> <gap> <dw>` sets the encoder's model (half line, in-group gap, the last group's extra length); the defaults came from fitting the chroma phase of the bars in I/Q captures. With them the stores land within about 2 cycles (11 degrees of subcarrier) of the model, and bar phase errors are -10 to +13 degrees, about the same as `ntx`.

The frame's last line (525) isn't in the list: `cmd_scene` writes its hsync from C and then runs `sc_frame` (about 54 us at -O2) before the next frame. On P4USB it locks at 254/262 hsyncs a field (the other 8 are vsync). The garbage at the top of the picture was a half-line slip in the second field's layout, now fixed (in `ntx` and `ntbounce` too).

## Broadcast control and frame timing (main/cmd_scene.c, tools/frametimer.py)

`tx on|off [channel] [backoff]` broadcasts the scene from a background task; channels are band names (A, B, E, F, R, L 1 to 8) or MHz. A channel off the Wi-Fi grid uses the nearest Wi-Fi channel and shifts every sample by the NCO offset (about 154 kHz a word that far out, checked on R1, F4 and E4 with P4USB). While it's on, typed lines are read from the USB-serial FIFO between frames and run there, so the console still works; there's no echo until Enter.

For receiver latency and tearing the scene has a full-height bar a tile further right each frame, and strips at the top and bottom that repeat the block counter's ones row; in a torn frame they disagree. `tx marks on` sends `F<frame mod 1000, hex>` on serial just before each frame starts. `tools/frametimer.py` reads the counters and bar from frames (live from ffmpeg, or images) and reports torn, repeated and skipped frames, and with `--c5` the time from each frame's start to its arrival on the host.
