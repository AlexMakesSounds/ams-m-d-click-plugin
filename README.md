# AMS M-D-Click

A mouth de-click plugin for voice-over: it removes mouth clicks, lip smacks and other short
transients that don't belong in a voice recording, and leaves the voice alone.
VST3, AU (Mac) and Standalone. Same look and fonts as ShiftForge.

![AMS M-D-Click, dark](Screenshots/ams-m-d-click.png)
![AMS M-D-Click, light](Screenshots/ams-m-d-click-light.png)

## Controls

| Control | What it does |
|---|---|
| **Sensitivity** | How easily a sound counts as a click. Raise it until the clicks go; if consonants start to sound dull, lower it. |
| **Frequency** | Where the detector listens. Lower (1-2 kHz) also catches darker lip smacks; higher (4-8 kHz) catches only sharp ticks. |
| **Widening** | Repairs a little more audio around each click, for clicks with a soft start or tail. |
| **Reduction** | How much of each click is taken out (100 % = completely). |
| **Listen Clicks** | Hear only what is being removed. If you hear words in it, lower Sensitivity. |
| **Stereo Link** | One detector for both sides of a stereo track (keeps the stereo image steady). |
| **Bypass** | The original sound, with the same delay, so you can compare fairly. |
| **Preset** | Voice-Over Standard, Gentle, Aggressive, Lip Smacks, Bright Clicks Only, Podcast / Dialogue. |
| **Scale** | Window size 50-200 % (or drag the corner). Opens at 75 %; each instance keeps its size, and new ones open at the size you chose last. |
| **Sun / moon** | Dark or light look, remembered for all instances. |

The **Click Monitor** shows the last 7 seconds: the voice in blue and every removed click in yellow (orange in the light look),
with a counter of clicks removed.

## How it works

1. **Listen.** The signal is split into half-octave bands from the Frequency setting upwards, measured every 0.25 ms.
2. **Detect.** Each moment is compared with the 12 ms before *and* after it. Pitch pulses repeat on both sides,
   consonants and word starts keep going afterwards; a mouth click stands alone. In pauses a second test also finds
   clusters of clicks and longer lip smacks (up to about 10 ms).
3. **Repair.** The click is rebuilt from the audio on both sides, with matching room noise so no hole is left.
   Inside the voice only the bands above the click's lower edge are replaced.

**Phase:** everything outside a repair is the input, bit for bit, only delayed: no filter sits in the signal path, so
there is no phase shift. **Oversampling** is not used: run at four times the sample rate, the detector finds
practically the same clicks for about twice the CPU.

## Performance

- **Latency:** fixed 18.9 ms (908 samples at 48 kHz), reported to the DAW, which compensates automatically.
  That is the price of looking ahead; for live monitoring while recording, switch the plugin off.
  It never changes while you play, and Bypass keeps the same delay.
- **CPU:** under 1 % of one core for a stereo track (128-sample buffers).
- No memory is allocated while audio plays; switching Listen/Bypass fades over a few ms, so it never clicks.

## Building

Like ShiftForge, GitHub builds it automatically for Mac and Windows on every push (see the **Actions** tab).
To build on a Mac yourself (needs Xcode command line tools and CMake):

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

Tests: `cmake --build build --target mdc_dsp_test` then run `build/mdc_dsp_test` (synthetic voice-over with
known clicks; reports how many were caught, how much the voice changed, speed and latency).
