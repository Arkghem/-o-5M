# LTC lookup tables

`ltc1.bin` and `ltc2.bin` are the precomputed GGX Linearly Transformed Cosines
tables used by `shaders/pbr/ltc.glsl`.

- Format: raw little-endian RGBA16F texels, 64 x 64, row-major, no header
  (32,768 bytes each).
- Rows: `t` = `sqrt(1 - NdotV)` (row 0 is NdotV = 1).
- Columns: `a` = perceptual roughness (column 0 is roughness = 0).
- `ltc1.bin` stores the inverse LTC matrix terms `m00, m20, m02, m22`
  (normalised by `m11`, which is 1).
- `ltc2.bin` stores `(magnitude, average Schlick term, unused, clipless
  magnitude)`.
- Sampled with bilinear filtering and clamp-to-edge at
  `uv = (roughness, sqrt(1 - NdotV)) * (63/64) + 0.5/64`.

Source: the `fit/results/ltc_1.dds` and `fit/results/ltc_2.dds` tables from
[`selfshadow/ltc_code`](https://github.com/selfshadow/ltc_code), extracted by
stripping their 128-byte DDS headers unchanged. The tables are covered by the
BSD-3-Clause licence in `LICENSE.txt` (Copyright (c) 2017, Eric Heitz, Jonathan
Dupuy, Stephen Hill and David Neubelt). Reference:

> Real-Time Polygonal-Light Shading with Linearly Transformed Cosines.
> Eric Heitz, Jonathan Dupuy, Stephen Hill and David Neubelt.
> ACM Transactions on Graphics (Proceedings of ACM SIGGRAPH 2016) 35(4), 2016.
