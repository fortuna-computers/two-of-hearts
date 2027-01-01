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
