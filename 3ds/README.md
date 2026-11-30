# LLMPSP for old Nintendo 3DS / 2DS

This port runs the shared Falcon-H1 Tiny 90M inference code on the original
3DS/2DS ARM11 target. It builds `llmpsp.3dsx` and its Homebrew Launcher SMDH.
No New 3DS features or touch input are used.

## Build

Install the devkitPro `3ds-dev` group (including devkitARM and libctru), then:

```sh
export DEVKITPRO=/opt/devkitpro
export DEVKITARM=/opt/devkitpro/devkitARM
make -C 3ds
```

The output is `3ds/llmpsp.3dsx`. Copy it to the SD card's `/3ds/` folder.

## Model and files

Copy the PSP-format `model.fhq4` (FHQ4 version 3) to:

```text
sdmc:/3ds/llmpsp/model.fhq4
```

The tokenizer is embedded in `model.fhq4`; there is no separate tokenizer
file. Logs and generated text are appended to
`sdmc:/3ds/llmpsp/llmpsp_log.txt` and
`sdmc:/3ds/llmpsp/llmpsp_output.txt`.

Menus, status, errors, prompt preview, and generated text render on the top
screen. The bottom screen stays blank except while entering a custom prompt,
when it displays the on-screen keyboard. Use Up/Down to select a built-in
prompt or "Write a custom prompt...". Before typing, choose either the stock
3DS software keyboard or the custom on-screen keyboard. The custom keyboard
uses the D-pad and A; B deletes, X toggles shift, and on-screen actions
include space, clear, send, and cancel. Choose the stock keyboard if the
custom keyboard display has visual artifacts. During generation B cancels and
START exits.
Progress shows the completed Q4 matrix-work percentage across all prompt
tokens, the current token/layer/matrix-group percentage, and elapsed time.
That percentage counts actual matrix multiply work, not an elapsed-time
prediction. The most recent reply text remains visible. Inference is CPU-only
on old 3DS/2DS and can take a long time.

## Memory and performance

The app starts with a 128-token context and float16 Mamba state, reports the
libc heap size/free estimate, and reserves up to 2 MiB for non-model
allocations. The reserve is obtained with `malloc`, so weight caching uses
actual allocatable heap rather than the system-wide application memory
region. It caches as much of the weight region as possible; uncached weights
are streamed from the SD card in aligned 128 KiB windows. If essential model
tables, runtime, or minimum streaming headroom do not fit, a readable error
is shown instead of continuing with an invalid allocation.

The model's weight region is about 46.6 MiB; runtime state at this context is
roughly 3.5 MiB, plus about 1 MiB of tokenizer and small tensors. An all-cached
run therefore peaks around 52-55 MiB including the executable and reserved
headroom. The exact free heap varies by firmware and is reported on screen and
in the log. Old 3DS/2DS has little margin; partial caching may be necessary.

There is no physical old-3DS benchmark yet. A rough planning estimate is
0.05-0.2 tokens/second with all weights cached; SD streaming can reduce that
below 0.05 tokens/second. This ARM11 build uses the scalar C kernels rather
than the PSP VFPU assembly. The smallest practical alternative if memory or
speed is inadequate is a smaller context and/or a smaller quantized model;
this build does not silently change the shipped model or quantization.
