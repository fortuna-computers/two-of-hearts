# Sound files for the tests

Real files, in `/rom/sounds` of the tests' image (`test/make-rom.sh`), on the PC only: the board's `/rom` is the system's. All are free to keep and to hand on. What needs an
exact answer, such as a broken file, is a few bytes inside its test.

## MIDI, from the Internet

| File | What it is | License | SHA-256 |
|---|---|---|---|
| `bach-prelude.mid` | J. S. Bach, the prelude of BWV 846, typed in by Shay Rojansky, kept by Tobias Erbsland, [Mutopia](https://www.mutopiaproject.org/ftp/BachJS/BWV846/wtk1-prelude1/wtk1-prelude1.mid) | Public domain | `874e07d0479542971bfceaf420d6117da8d602d89d26eea4610e7dd1ef58bf26` |
| `bach-fugue.mid` | J. S. Bach, the fugue of BWV 846, typed in by Shay Rojansky, kept by Andreas Scherer, [Mutopia](https://www.mutopiaproject.org/ftp/BachJS/BWV846/wtk1-fugue1/wtk1-fugue1.mid) | Public domain | `e89f7d09096bbaf1bcb9e7b5d083c92e396fb9432c956d27185864e17a314ef1` |

Both are whole, as they came.

## Made for the tests of Ace of Clubs

From `../ace-of-clubs/sdk/mp3/test/`, unchanged, by Andre's project: a tone of 1,000 Hz for half a second, made with
`ffmpeg` and `libmp3lame` by its `make_fixtures.sh`. A generated tone, with nobody else's rights in it.

| File | What it is | SHA-256 |
|---|---|---|
| `cbr_stereo.mp3` | 44,100 Hz stereo, 128 kbps, no Info frame | `d7994ade076f0fa572c392e2982dff50b779fe1830b0f103ecc6a5e09feb8eb0` |
| `cbr_info.mp3` | the same with an Info frame | `9794d87b6d28fea96e908e09f4d9db47a97081a940820494c932ed9f4ea093de` |
| `vbr_xing.mp3` | mono, variable bitrate, with a Xing frame | `5a2108689287e05c00d2f69406e76a96c23e2f12d0af611d24a151bf80dd192c` |
| `mpeg2.mp3` | MPEG-2: 22,050 Hz mono, 32 kbps | `0bf460fcff29d770e0297560cc113bf9b01d4e253eb9ca4b9a0e3110c134b544` |
| `id3.mp3` | as `cbr_info.mp3`, with ID3v2 and ID3v1 tags | `d26ae56c620b9a69fab1486f1daee1a5db125aa665e621100f84ea1cfa3640de` |

## MP3, from the Internet

| File | `happy-adventure.mp3` |
|---|---|
| What | "Happy Adventure (Loop)", music; 44,100 Hz stereo, with a Xing frame |
| From | https://opengameart.org/content/happy-adventure-loop, the file `happy_adveture.mp3` (sic), SHA-256 `50aa6a32625fe8565403a0c8ceb772d7fb500b9267d0019eacfe0fc742b6c73d` |
| Author | TinyWorlds |
| License | CC0 |
| Cut | only its first 250,000 bytes, so that flashing the tests stays short: 814,464 frames of the 2,063,232 that it says |
| SHA-256 | `6bb85255652ef1f80cbced53d8ef67735e68a960c70ff073d0f1cae009f2bdcd` |

## Modules, made for the tests of Ace of Clubs

From `../ace-of-clubs/sdk/mod/test/`, unchanged, by Andre's project, written by its `make_mod.py`: a square wave of 32
bytes and a few notes. `trunc.mod` is `tone.mod` without its last 8 bytes.

| File | What it is | SHA-256 |
|---|---|---|
| `tone.mod` | 4 channels, 16 rows | `1ccba647cf35c5632f5b4736bbbdf30eea71cf2086b4dd7f48c718ef4a2ff444` |
| `speed.mod` | with changes of speed and tempo | `2e441cf1efe52e22d731a3a6963ea0e1d93df86324386a79810784a9350edb62` |
| `jump.mod` | with a jump back | `2b133c7d406a32dc96fb02c0d46c4cdcfb6cb30dcccea6205b2000a46a3dac2a` |
| `six.mod` | 6 channels | `4ca0045acacd86f6a6286726c696f223ed456e6640768cd38579059bea35390c` |
| `trunc.mod` | its last sample cut short | `7b9bc94ef432b9fbbbc1c9e3e28f9e357276e271f18c0e00d277940af781935d` |

## Module, from the Internet

| File | `heatwave-cruise.mod` |
|---|---|
| What | "heatwave cruise", a module of 4 channels, 84 s, whole, as it came |
| From | https://github.com/plugin-circuit-external/protracker, `wclap/mods/jam_-_heatwave_cruise.mod` at commit `a98fdd672452f19456a8297fab3785890dace32f` |
| License | CC0, as that repository's README says of the modules in `wclap/mods/`. Those in `assets/mods/` have none: take none of them |
| SHA-256 | `a4b79993c8b141aa18de375829312164ec83da2f86f471c620f0762668dbf9d9` |

## XMs, made for the tests of Ace of Clubs

From `../ace-of-clubs/sdk/xm/test/`, unchanged, by Andre's project, written by its `make_xm.py`: a sine wave of 64 bytes
and a note, in 2 channels. `trunc.xm` is `tone.xm` without its last 40 bytes.

| File | What it is | SHA-256 |
|---|---|---|
| `tone.xm` | 16 rows | `1c5643c1f5f53fa01c2eddcd8584e0a2a1dabfa0ebb4dbc5d1a4deb1b2ab7de8` |
| `jump.xm` | 8 rows, and 4 up to a jump back | `574ef206518bfd35891c893a542a006917d3da71ce12cb0652473213cf9dd965` |
| `trunc.xm` | its sample cut short | `83ed36ffe37a0818640cf25eaac21510482e03e9ca41f254452b9e9bef94de1b` |

## XM, from the Internet

| File | `my-street.xm` |
|---|---|
| What | "My Street", a module of 8 channels, 213 s, whole, as it came |
| From | https://opengameart.org/content/my-street, the file `my_street.xm_.zip`, SHA-256 `91af8433b5f48b4b013e9b6fae7ee5d3e3af4abbe6bc5902e55cd93bd8909973`, with `my street.xm` inside |
| Author | congusbongus |
| License | CC0 |
| SHA-256 | `197939b5bba8297f1b352259d18e4b1575daa699c7b6fa49ff747bed63587b9e` |
