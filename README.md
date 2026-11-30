# LLMPSP for old Nintendo 3DS / 2DS

This fork ports the shared Falcon-H1 Tiny 90M inference code to the original
Nintendo 3DS/2DS ARM11. It builds as a Homebrew Launcher app (`.3dsx`) and does
not use New 3DS features or touch input. Inference is CPU-only; generation can
take a long time.
[LLMPSP](https://github.com/thatblend/LLMPSP)

## Install

1. Copy `3ds/llmpsp.3dsx` to the `/3ds/` folder on your SD card. The included
   `3ds/INSTALL.txt` has full SD-card setup instructions.
2. Obtain the PSP-format FHQ4 v3 `model.fhq4` separately and copy it to
   `/3ds/llmpsp/model.fhq4` on the SD card. The model is not included.
3. Launch **LLMPSP** from the Homebrew Launcher.

The app uses the top screen for menus, prompts, status, and generated text.
The bottom screen is used for custom prompt entry. Use Up/Down to select a
preset or custom prompt; during generation, B cancels and START exits. Logs
and generated text are written to `/3ds/llmpsp/` on the SD card.

## Build

Install the devkitPro `3ds-dev` group, including devkitARM and libctru, then:

```sh
export DEVKITPRO=/opt/devkitpro
export DEVKITARM=/opt/devkitpro/devkitARM
make -C 3ds
```

The Homebrew Launcher build is created at `3ds/llmpsp.3dsx`. See
[`3ds/README.md`](3ds/README.md) for build details, controls, memory behavior,
and known performance limitations.

## Memory and performance

The original 3DS/2DS has limited memory and processing power. The app starts
with a 128-token context and caches as much of the model weights in memory as
it can; uncached weights are streamed from the SD card. Partial caching may
be necessary depending on available heap. There is no physical-device
benchmark yet. Current planning estimates are 0.05-0.2 tokens/second with all
weights cached, potentially below 0.05 tokens/second when streaming from SD.
These are estimates, not measured results.

## Model license

The model weights are not included. Falcon-H1 is released by TII under the
Falcon LLM License; review its terms before obtaining or redistributing
`model.fhq4` or anything derived from it. This project is not affiliated with
or endorsed by TII. The project code is MIT licensed; see [`LICENSE`](LICENSE).

The PSP-oriented upstream project documentation is preserved in
[`README-PSP.md`](README-PSP.md).

## AI used

⚠️ I didn't code this I used AI soryyyyy T-T ⚠️
