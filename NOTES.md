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
