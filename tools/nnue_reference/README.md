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

## Original Rust search

The same checkout and toolchain can build the original host UCI interface and a
one-shot comparison tool. The build invokes the three local crates and the
original `chess-engine/build.rs`, including its production network selection
and 64 × 64 late-move reduction table. The binary has no runtime data files.

```sh
python3 tools/nnue_reference/reference.py /tmp/litch-nnue-upstream --build-search /tmp/rust-search
/tmp/rust-search search nodes 5000 1365 1 startpos
/tmp/rust-search search depth 3 1365 1024 startpos
/tmp/rust-search see '4k3/8/8/3p4/4P3/8/8/4K3 w - - 0 1' e4d5
/tmp/rust-search eval startpos
/tmp/rust-search lmr | shasum -a 256
/tmp/rust-search config
```

The `search` arguments are the limit type and value, TT entry count, polling
interval in nodes, root FEN (or `startpos`), then optional legal UCI moves
whose preceding positions are retained for repetition detection. Each process
starts with empty tables. The examples give e2e4 at +41 centipawns, completed
depth 5 and 5,000 nodes, and d2d4 at +22, depth 3 and 589 nodes. The first
5,000 nodes include a partial depth 6; `completed_nodes` reports 4,206.
Search scores are signed for the side to move. The SEE example scores +100.
Omit the move to print SEE for all legal moves. The `eval` command prints
the raw NNUE and the optional endgame score separately.

For a corpus of legal positions with one FEN per line, compare the upstream
lone-king evaluation against the C++ test executable. Each prints `none` on
material delegated to NNUE, or signed centipawns for the static endgame value.

```sh
/tmp/rust-search endgames < positions.fen > /tmp/rust-endgames.txt
build/test_classic_rust_endgame --score < positions.fen > /tmp/cpp-endgames.txt
diff -u /tmp/rust-endgames.txt /tmp/cpp-endgames.txt
```

For a deterministic comparison over 24 material sets, both colors and both
turns, install the host-only `python-chess==1.999` test dependency and run
`python3 tools/nnue_reference/check_endgames.py /tmp/rust-search build/test_classic_rust_endgame`.

`lmr` writes 4,096 raw bytes, one row per depth from 0 through 63, with
columns indexed by move number from 0 through 63. Its SHA-256 is
`1bc51698cb2a3c78ea67fb4aecaae2818ef1a2d7c5cc1789822b1a9f377b091a`.
`config` reads the engine's original eight level limits, SEE piece values and
compiled type sizes. The pinned host search tables use 75,376 bytes and each
TT entry uses 12 bytes on aarch64 macOS.

With no arguments the executable runs the original `sim/src/uci.rs`. It
defaults to one thread and 16 MiB of hash memory. Use
`setoption name TTEntries value 1365` to match the upstream S3 without PSRAM.
Upstream host UCI polls at 1,024-node intervals and the upstream firmware polls
every 128 nodes. A node limit can overrun to the next poll or finish during a
completed iteration. The one-shot node example polls every node. For interactive
runs use a UCI controller that waits for `bestmove` before sending `quit`.
The S3 TT and polling settings come from [chip.rs](https://github.com/j3corre/esp32-rust-chess/blob/86d351b5ce89d990fbda38f4ac86dda63473ddb5/firmware/src/chip.rs)
and [engine_thread.rs](https://github.com/j3corre/esp32-rust-chess/blob/86d351b5ce89d990fbda38f4ac86dda63473ddb5/firmware/src/engine_thread.rs).

### Exact bounded mate proof

`mate COLOR PLIES FEN [MOVE ...]` asks whether the named side can force
checkmate within the given number of half-moves after the optional moves.
It uses the original `chess-core` legal moves and game outcomes. One
attacking continuation must succeed against every legal defense. The FEN
supplies the fifty-move clock, and the supplied moves supply repetition history.

```sh
defense_fen='r1b2rk1/ppp2ppp/8/1NbBp3/2QnPn2/8/PPPP1PqP/1RB1K2R w K - 0 12'
for move in c4f1 b5d4 h1f1; do
    /tmp/rust-search mate black 7 "$defense_fen" "$move"
done
/tmp/rust-search mate black 6 "$defense_fen" h1f1 g2f3
/tmp/rust-search mate black 4 "$defense_fen" h1f1 g2f3
```

At seven plies the two accepted White defenses, c4f1 and b5d4, return
`forced false`. After h1f1 the answer is true. Black's g2f3 then forces mate
against all 29 legal White replies within six more plies. The four-ply check
returns false. These are bounded results for the specified position.

### Move-ordering probe

The upstream cutoff-history updater and move scorer are private Rust methods.
`--build-order` copies the three verified crates to a temporary build directory
and appends a host-only child module declaration to the copy of `search.rs`.
The probe invokes the original methods there. The ordinary UCI build takes its
sources directly from the verified checkout.

```sh
python3 tools/nnue_reference/reference.py /tmp/litch-nnue-upstream --build-order /tmp/rust-order
/tmp/rust-order startpos - 4 d2d4,e2e4 d2d4,e2e4,b1c3
```

The arguments are a FEN or `startpos`, the previous UCI move or `-`, depth,
a comma-separated list of tried moves ending with the cutoff (or `-`), and a
comma-separated list of moves to score. All moves other than the preceding
move must be legal in the supplied position. The updater and scorer use the
preceding move's target square. Two optional final arguments select up to two
preferred moves (or `-`) and a repetition count for the same history update.
The example returns −190 for d2d4, +190 for e2e4 and 0 for b1c3.
