# Production NNUE reference

The standalone CTest `classic_nnue_reference` checks 6,074 side-to-move
centipawn scores, including 5,938 distinct piece-placement and turn combinations.
Both sides appear in every output bucket. The positions include both castling
directions, en passant and every quiet and capturing promotion for both colors.
CTest replays the legal moves through Litch-Max and verifies every score plus
a checkpoint over both 128-lane accumulators every 16 positions and at the end
of each game. For the clipping checks, the oracle uses a synthetic transformer
to set every White lane to −32,768 and every Black lane to 32,767. It then
scores those lanes with the original production output layer for both turns
in all eight buckets. The ordinary test runs offline with C++ alone.

The recorded fixture used Rust 1.95.0 (`59807616e`) on aarch64 macOS.
With Git, Python 3 and that Rust toolchain on the path, run from the
Litch-Max repository root.

```sh
git clone https://github.com/j3corre/esp32-rust-chess.git /tmp/litch-nnue-upstream
git -C /tmp/litch-nnue-upstream checkout --detach 86d351b5ce89d990fbda38f4ac86dda63473ddb5
python3 tools/nnue_reference/reference.py /tmp/litch-nnue-upstream
```

The utility verifies the commit and network SHA-256, then builds the original
`chess-core`, `chess-engine` and `nnue-core` crates using local paths and
offline Cargo. Regeneration must reproduce the checked-in fixture byte for
byte. The Rust rules engine emits legal seeded playouts and explicit special
moves. Litch-Max reconstructs the positions independently from the root FEN
and UCI move sequence. Each checkpoint hashes little-endian signed lane bytes
in White, Black order using FNV-1a-64.

Use `--score` to read one FEN per line from standard input and emit
the upstream score for each position. Use `--write` to replace the fixture
when intentionally updating it.
