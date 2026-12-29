# AMS M-D-Click

A mouth de-click plugin for voice-over: it removes mouth clicks, lip smacks and other short
transients that don't belong in a voice recording, and leaves the voice alone.
VST3, AU (Mac) and Standalone. Same look and fonts as ShiftForge.

![AMS M-D-Click](Screenshots/ams-m-d-click.png)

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
| **Scale** | Window size 50-200 % (or drag the corner). |

The **Click Monitor** shows the last 7 seconds: the voice in blue and every removed click in yellow,
with a counter of clicks removed.

## How it works

1. **Detect.** A short prediction model of the voice predicts each sample from the ones before it.
   Voice is predictable, a click is not, so the prediction error jumps at a click. That error is
   filtered at the Frequency setting and compared with its background level (Sensitivity sets the ratio).
2. **Check.** A click is short and dies away. Anything longer than 3.5 ms, anything that repeats like the
   voice's own pitch pulses, and anything after which the audio stays loud (the start of a word) is left alone.
3. **Repair.** The click is rebuilt from the audio on both sides (least-squares interpolation), and the
   voice's low band is kept, so vowels keep their body.

## Performance

- **Latency:** fixed 6.8 ms (325 samples at 48 kHz), reported to the DAW, which compensates automatically.
  It never changes while you play, and Bypass keeps the same delay.
- **CPU:** about 0.6 % of one core for a stereo track (measured on Apple M5 Pro, 128-sample buffers).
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
