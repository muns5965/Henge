# P1 reference record (Apple A17 Pro measured output)
Source: henge-reftest3-1797343314.zip (run 2026-12-15, iPadOS 27.3, Apple A17 Pro GPU). Raw files are copied byte for byte; sha256 is in the manifest.
Class: observed-hardware, normative: false. This is a compatibility reference, NOT a Metal specification value.
Expected value: none (the declared texture2d<half> does not match the bound r32Uint format, so the run recorded the output only).

## Case r32uint-read-control (verdict: match)
| texel | u32 (hex) | low half | high half |
|---|---|---|---|
| 0 | 0x38003c00 | 1.0 | 0.5 |
| 1 | 0x38013c01 | 1.0009765625 | 0.50048828125 |
| 2 | 0x38023c02 | 1.001953125 | 0.5009765625 |
| 3 | 0x38033c03 | 1.0029296875 | 0.50146484375 |
| 4 | 0x38043c04 | 1.00390625 | 0.501953125 |
| 5 | 0x38053c05 | 1.0048828125 | 0.50244140625 |
| 6 | 0x38063c06 | 1.005859375 | 0.5029296875 |
| 7 | 0x38073c07 | 1.0068359375 | 0.50341796875 |
| 8 | 0x38083c08 | 1.0078125 | 0.50390625 |
| 9 | 0x38093c09 | 1.0087890625 | 0.50439453125 |
| 10 | 0x380a3c0a | 1.009765625 | 0.5048828125 |
| 11 | 0x380b3c0b | 1.0107421875 | 0.50537109375 |
| 12 | 0x380c3c0c | 1.01171875 | 0.505859375 |
| 13 | 0x380d3c0d | 1.0126953125 | 0.50634765625 |
| 14 | 0x380e3c0e | 1.013671875 | 0.5068359375 |
| 15 | 0x380f3c0f | 1.0146484375 | 0.50732421875 |

## Case r32uint-sampled-as-half (rgba32float output, 5 samples)
uv pairs written by the test: (0.125,0.125) (0.375,0.125) (0.625,0.375) (0.875,0.875) (0.5,0.5)

| sample | r | g | b | a |
|---|---|---|---|---|
| 0 | 1.0 | 0.0 | 0.0 | 5.960464477539063e-08 |
| 1 | 1.0009765625 | 0.0 | 0.0 | 5.960464477539063e-08 |
| 2 | 1.005859375 | 0.0 | 0.0 | 5.960464477539063e-08 |
| 3 | 1.0146484375 | 0.0 | 0.0 | 5.960464477539063e-08 |
| 4 | 1.009765625 | 0.0 | 0.0 | 5.960464477539063e-08 |

## Reading of the raw data (observed, not a Metal specification statement)
The texture is r32Uint 4x4, sampled nearest, normalised coordinates, clamp-to-edge. Each sample point maps to texel index floor(v*4)*4 + floor(u*4): 0, 1, 6, 15, 10.
For all 5 samples: r = the LOW 16 bits of that texel's u32, reinterpreted as a half (0x3c00, 0x3c01, 0x3c06, 0x3c0f, 0x3c0a); the HIGH 16 bits (0x38xx) never appear.
g = b = 0.0. a = 5.96e-08 = half bit pattern 0x0001 (the smallest subnormal), which equals the integer 1 (the default alpha of a one-channel integer format) reinterpreted as half.
This is NOT a numeric u32-to-half conversion (that would give inf or a large value for 0x38003c00). It fits "raw channel bits, low 16 bits, read as half; unused channels default to integer (0,0,0,1) bits".
Limits: 5 points, one format (r32Uint), nearest only, clamp-to-edge only. The same read through texture2d<half> of rg32Uint / rgba32Uint, other filters or values above 16 bits is not measured.

## Files
- henge-reftest3-1797343314.zip (original, unmodified)
- capability.json, summary.txt (copied from the ZIP)
- p1half/*.bin (copied from the ZIP)
