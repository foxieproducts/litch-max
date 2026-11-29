# Classic NNUE weights and inference

ESP32 Rust Chess distributes `h128-v4-i8.bin` under the MIT license, copyright 2026 Jan Blaha. The project's third-party notice says the network was trained for ESP32 Rust Chess in a separate project. The published source identifies the project and copyright holder, without naming an individual trainer or publishing the training run. Litch-Max uses those trained weights. [Upstream license and network statement](https://github.com/j3corre/esp32-rust-chess/blob/86d351b5ce89d990fbda38f4ac86dda63473ddb5/THIRD_PARTY.md#nnue-network) · [Original MIT text](LICENSE)

| Item | Pinned value |
| --- | --- |
| Source commit | `86d351b5ce89d990fbda38f4ac86dda63473ddb5` |
| Source file | [crates/chess-engine/nets/h128-v4-i8.bin](https://github.com/j3corre/esp32-rust-chess/blob/86d351b5ce89d990fbda38f4ac86dda63473ddb5/crates/chess-engine/nets/h128-v4-i8.bin) |
| File length | 102,784 bytes |
| SHA-256 | `f345ebc5903e5d4c4af77b154021aa7480143df2b741117bea13b42951982813` |
| Architecture | ESPNNUE v1, 768 piece-square features, 128 signed 16-bit accumulator lanes per perspective, eight material buckets, direct SCReLU output |
| Quantization | Signed 8-bit feature weights, signed 16-bit feature biases and serialized output weights, signed 32-bit output biases. QA 127, QB 64, QH 1024, score scale 400. QH applies to optional deeper layers, absent in this file. |

Litch-Max's Classic implementation adapts the board features, perspective mapping, output computation and bucket selection from the upstream engine and NNUE core. The upstream authors credit the search and evaluation lineage to Timmy6942025's tinychess, a fork of Dog by Folkert van Heusden. The original license in both cited repositories and the copy carried by ESP32 Rust Chess have identical bytes. [Engine adapter](https://github.com/j3corre/esp32-rust-chess/blob/86d351b5ce89d990fbda38f4ac86dda63473ddb5/crates/chess-engine/src/nnue.rs) · [Inference and format](https://github.com/j3corre/esp32-rust-chess/tree/86d351b5ce89d990fbda38f4ac86dda63473ddb5/crates/nnue-core/src) · [tinychess](https://github.com/Timmy6942025/tinychess/tree/dfa7fc7f45f4741827cb5be51342f4140669ce63) · [Dog](https://github.com/folkertvanheusden/Dog/tree/55aefddecea89cb9ec0d2aef582892848868e1ba) · [Original MIT text, copyright 2022–2025 folkertvanheusden](LICENSE-tinychess)

The optional ESP32-S3 kernels adapt the upstream PIE arithmetic. The optional rook-or-queen versus bare king scoring rule adapts the three-piece subset of the upstream endgame evaluation. Jan Blaha's MIT notice applies to both ports. [PIE implementation](https://github.com/j3corre/esp32-rust-chess/blob/86d351b5ce89d990fbda38f4ac86dda63473ddb5/crates/nnue-core/src/pie.rs) · [Endgame evaluation](https://github.com/j3corre/esp32-rust-chess/blob/86d351b5ce89d990fbda38f4ac86dda63473ddb5/crates/chess-engine/src/endgame.rs)

From the library root, run `python3 tools/nnue/embed_network.py --check` to verify the original bytes and the C++ initializer. The generator narrows the serialized output weights losslessly after checking their range. The resulting read-only tensors occupy 100,640 bytes. Both firmware and standalone builds embed them for offline evaluation. [Generator](../../tools/nnue/embed_network.py)
