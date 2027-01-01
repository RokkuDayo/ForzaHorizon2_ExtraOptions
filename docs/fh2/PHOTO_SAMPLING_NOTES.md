# Photo Mode accumulation sampling

`Video → Photo Mode Samples=Default` retains the layer's accumulation grid.
In the original game, density 295 produces 129 entries in each of two sample vectors. The numeric presets request an
approximate count. The mod chooses the closest count within a small density
window around the disk-area estimate. It changes the four-byte density control,
then leaves generation, allocation, sorting, cache invalidation and capture
requests to the game. It never advertises a count larger than the generated lists.

The supported image's native generator has been executed for these settings:

| Requested samples | Native entries per vector | Grid density |
| --- | --- | --- |
| 0 or 129 | 129 | 295 |
| 256 | 255 | 580 |
| 512 | 512 | 1165 |
| 1024 | 1023 | 2316 |
| 2048 | 2049 | 4627 |
| 4096 | 4095 | 9269 |

Both lists are read with the same accumulation index. The first contains disk
offsets and weights; the second contains randomized spatial offsets and a
temporal component. The render preparation uses them alongside Photo Mode's
camera effects. This supports interpreting them as paired lens/shutter samples
in one accumulation sequence, rather than separate counts multiplied together.
The final Photo Mode capture requests the generated count with parameter 1;
the settled preview requests the same count with parameter 5. Those parameters
are preserved; the fixture does not establish an exact preview render count.

Higher counts increase capture time. The preset changes accumulation density independently of the shader tap count.
