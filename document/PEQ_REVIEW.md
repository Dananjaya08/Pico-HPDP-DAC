# PEQ review

Core 0 computes both supported rates in double precision and stores five float32 coefficients per band per rate. It publishes a complete snapshot when the atomic ready flag is clear. Further edits coalesce until Core 1 consumes the snapshot at a 48-frame DMA boundary. Previously two updates could return to the same bank index and leave stale coefficients active. Core 1 uses transposed direct form II with a 128-frame ramp. A rate switch clears state and selects the prepared bank during prefill. Extend this selection before adding 88.2 or 96 kHz.

## Math

Using the [RBJ Audio EQ Cookbook](https://www.w3.org/TR/audio-eq-cookbook/), shelves use alpha = sin(w0)/(2Q) and beta = 2 sqrt(A) alpha. The cosine term in a0 has opposite signs for LS and HS. Both firmware and graph previously used the LS sign for HS. Try Q around 0.707 for a smooth shelf. Higher Q can produce overshoot. BP has unity peak gain. AP changes phase with flat magnitude. Flat restores zero-gain peaks since pass filters still filter at zero gain.

## Host checks

A temporary native GCC harness included peq.c. The sweep covered seven types, both rates, 20/200/2000/20000 Hz, gain -12/0/+12 dB and Q 0.3/1/10. All 504 denominators passed second-order pole stability checks. Maximum absolute error at the configured frequency was 0.228 dB rounded up for the stored coefficients. The JavaScript graph matched ideal values there within 0.000001 dB. This excludes sample arithmetic and analog output.

At 30/300/3000/17000 Hz the complex response passed comparison with independent bilinear-transformed prototypes using tolerance 0.05 times max(1, reference magnitude). Additional checks covered consecutive edits, rate selection, left impulse with silent right channel and return to dry after bypass.

## Hardware pending

The copy_to_ram build places the DMA handler, Core 1 loop and PEQ routines in SRAM. Flash writes remain unimplemented. Check playback through rate switches, fast edits, bypass and reconnects with CDC open. Watch underruns, overruns and txstall. Compare max_irq_us with 1000 us at 48 kHz or about 1088 us at 44.1 kHz. DMA extrema are cumulative since startup. Check for clicks and clipping with stacked boosts.
