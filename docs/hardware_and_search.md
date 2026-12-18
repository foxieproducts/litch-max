# Running Litch-Max on the ESP32-S3

## Hardware and memory

The Foxie Litch board uses Espressif's ESP32-S3-MINI-1-N8 module. Its two 32-bit Xtensa LX7 cores run at up to 240 MHz. The chip has 512 KB of SRAM, and the N8 module has 8 MB of flash and no PSRAM. A search runs on one worker. The board also needs internal RAM for Bluetooth, board I/O and the rest of the firmware. [Espressif module datasheet, sections 1.1–1.2](https://documentation.espressif.com/esp32-s3-mini-1_mini-1u_datasheet_en.html)

| ESP32-S3 memory, bytes | Shipped engine at `9594558` | Litch-Max 1.1 | Use |
| --- | ---: | ---: | --- |
| Shared workspace | 12,112 | 11,600 | One active Classic or Duck search |
| Duck search scratch | 5,568 | 5,568 | Part of the shared workspace during a full Duck turn |
| Firmware search worker stack | 8,192 | 8,192 | Separate allocation shared by the two search modes |
| NNUE weight tensors in mapped flash | 0 | 100,640 | Read-only typed weights and biases |

The firmware engine reserves one workspace for its lifetime. Litch-Max 1.1.0 aligns it to 16 bytes and keeps one pair of 128-lane int16 accumulators inside it. In the original search, separating the full 64-bit cache keys from their six-byte payloads recovers 1,024 bytes while keeping 512 ordinary and 128 tactical entries. The ported search uses its own table in the same reservation. Each simultaneous search needs a separate owner. Keep the workspace outside the worker’s stack. `sizeof(SearchWorkspace)` gives the reservation for your target. `RequiredBytes()`, `RustSearchRequiredBytes()` and `DuckRequiredBytes()` expose the target layouts. [Workspace and result types](../include/litch_max/classic_chess_search.hpp)

### Adapting the Rust search to the shipped board

Litch-Max keeps the Rust engine’s aspiration windows, move ranking, verified null move, extensions, reductions and quiescence within the shared search allocation. The C++ port uses Litch’s 0x88 position and incremental make/unmake. Its 320-entry unified transposition table stores full 64-bit keys, side-to-move scores and generation information in 5,120 bytes. The original Rust no-PSRAM configuration gives its table 16 KiB. Litch’s caller also owns Duck, Hint and the board services.

The move list shares 384 slots across active plies. An unusually wide position streams any remaining pseudo-legal moves through the same legal-make check. Four small history tables occupy 512 bytes. Their signed updates match the original formula. Positions that map to the same entry share an ordering preference. The full-capacity comparison tables occupy 35,328 bytes. Original and C++ full-capacity move ranking agreed on all 8,838 scores in a 346-position host comparison. The packed late-move reduction table uses 2,048 bytes of flash for the original 4,096 values. [History and reductions](../src/classic_chess_rust_order.hpp) · [Reference probes](../tools/nnue_reference/README.md)

With `SearchConfig::mateThreatExtension`, the port checks whether the opponent could deliver immediate mate after a pass near the root. When it verifies that threat, the search examines defenses two plies deeper. A late quiet move that creates such a threat also keeps its normal scout depth. The scan respects cancellation and charges legal checking probes to the node budget. Transposition keys distinguish each near-root horizon, and extended entries store their nominal search depth. A regression covers a queen threat on f3 and the color-reversed position. The original Rust rules independently enumerate the forced mates and all legal replies. [Search tests](../test/test_classic_rust_search/test_main.cpp) · [Reference commands](../tools/nnue_reference/README.md)

The worker’s weighted recursion limit accounts for main search, quiescence and null verification at the same chess ply. The production limit is 4,096 bytes within the 8,192-byte worker. A constrained leaf still checks checkmate, stalemate and draws before static evaluation. Affected score bounds stay out of the transposition table. `SearchResult::stackLimitedNodes` counts constrained nonterminal leaves. The build tests exercise the real cap and a separate native build with 736 bytes that forces the boundary on a known first-ply position. [Search implementation](../src/classic_chess_rust_search.cpp) · [Stack and rule regressions](../test/test_classic_rust_search/test_main.cpp)

Pass that workspace in `DuckChessSearchConfig::workspace` for a full Duck turn on a small task stack. The convenience call without an owner uses 5,568 bytes of automatic scratch on Xtensa, in addition to ordinary call frames. Duck placement requires no search workspace. [Duck search configuration](../include/litch_max/duck_chess_search.hpp)

The Duck evaluator computes piece occupancy and material once for each chess move, then reuses them across its legal Duck placements. At 240 MHz on the development S3, an interleaved comparison of six positions repeated three times gave a median speedup of 1.97× for a full turn at 8,192 nodes. The move, Duck square, score and completed depth agreed in all 18 pairs. A separate 18-pair comparison of 16 placement calls per trial gave a median speedup of 2.53× and the same selected squares. Both implementations ran in the same firmware with board services active. [Duck evaluator](../src/duck_chess_analysis.cpp) · [Fixed-work regression positions](../test/test_continuous_duck_search/test_main.cpp)

For Classic applications with a second execution lane, the portable API accepts caller-owned secondary storage and a synchronous executor. A single-worker application needs only its ordinary workspace. [Two-worker storage and scheduling](parallel_classic_search.md)

Check the production ELF after each compiler or search change. The verifier compares the actual Xtensa entry frames against the source charges and adds the fixed firmware call chain. The remaining stack must accommodate leaf evaluation, move legality, callbacks and FreeRTOS context. Record the minimum free worker stack with a real board search and active Bluetooth. The calibrated build caps nominal iterative depth at 12 plies.

```sh
python3 tools/check_s3_search_stack.py /path/to/firmware.elf --objdump /path/to/xtensa-esp32s3-elf-objdump
```

### ESP32-S3 vector kernels

Scalar NNUE works on native hosts, S3 and C3. An S3 qualification build can define `LITCH_MAX_ENABLE_S3_PIE=1` and create an `NnuePieTaskScope` on its pinned search worker. The first scope per core tests signed feature replacement and clipped output reduction against independent scalar arithmetic. The kernels run only for that registered task, with aligned buffers and a passing self-test. Reading `NnuePieStatus(core)` reports availability, test progress, success or failure. Removing the build flag selects scalar inference. [Acceleration API](../include/litch_max/classic_chess_acceleration.hpp) · [Kernel implementation](../src/classic_chess_nnue_pie.cpp)

The vector qualification below used Arduino-ESP32 2.0.17 and ESP-IDF 4.4.7 with FreeRTOS. That build's `_xt_coproc_exc` handler saves and restores q0–q7 and both ACCX halves on a CP3 ownership change. Its interrupt dispatcher preserves the interrupted thread's shift and loop state. The kernels let FreeRTOS acquire CP3 on first use, and return before a voluntary yield. Interrupt handlers cannot call the kernels. The tested firmware's search worker runs at priority 2 on core 0 alongside BLE. Other callers, including immediate evaluation on the board loop, retain scalar inference. The 1.0.6 firmware candidate uses scalar inference with ESP-IDF 6.1.1 and GCC 15.2.0. Vector qualification on another SDK requires a fresh context-switch audit. [Espressif task and interrupt port](https://github.com/espressif/esp-idf/blob/v4.4.7/components/freertos/port/xtensa/portasm.S) · [Coprocessor exception handler](https://github.com/espressif/esp-idf/blob/v4.4.7/components/freertos/port/xtensa/xtensa_vectors.S) · [Espressif S3 register save macros](https://github.com/espressif/esp-idf/blob/v4.4.7/components/xtensa/esp32s3/include/xtensa/config/tie-asm.h) · [Original MIT kernels](https://github.com/j3corre/esp32-rust-chess/blob/86d351b5ce89d990fbda38f4ac86dda63473ddb5/crates/nnue-core/src/pie.rs)

The opt-in kernel object uses 16 bytes of writable state. Xtensa GCC 8.4.0 reports a 320-byte arithmetic self-test frame and a 32-byte frame per kernel at `-Os`. A complete board search includes other stack frames. Read its high-water mark with Bluetooth and normal board services active. Private firmware built with `LITCH_S3_PIE_STRESS=1` adds a `game bench pie` diagnostic after an NNUE worker search. A higher-priority task takes CP3 between the test task's register loads and stores on core 0. A successful `game bench status` reports `pie_stress=passed checked_rounds=64`. A register mismatch disables acceleration for that core. Take available-heap measurements after the two diagnostic tasks finish.

### Measured on the production S3 board

An ESP32-S3-MINI-1-N8 at 240 MHz ran the complete firmware from `32f353b` with Litch-Max `25c87bb`. At Level 11, each backend searched the same three firmware benchmarks to 65,536 nodes with seed 5 and the opening book disabled. Each timing is one worker run. Scalar and PIE returned the same move, signed root score, completed depth and count of stack-limited leaves in all three positions.

| Firmware case | Move | Score, cp | Depth, plies | Stack-limited leaves | Scalar, ms | PIE, ms |
| ---: | --- | ---: | ---: | ---: | ---: | ---: |
| 2 | `f1c1` | -257 | 7 | 1 | 13,424 | 11,069 |
| 3 | `f2f3` | -294 | 8 | 359 | 12,263 | 9,981 |
| 6 | `d8h4` | -39 | 6 | 486 | 13,624 | 11,401 |

PIE raised node rate by 19.5% to 22.9% across these positions, with a median gain of 21.3%. The pinned worker on core 0 passed its boundary self-test. All 64 preemptions preserved q0–q7 and both ACCX halves. Core 1 used the scalar path. After authenticated Bluetooth activity, the worker reported 2,268 bytes of its 8,192-byte stack still free.

The host firmware selects the time and work limits. LITCH 1.0.6 reserves 250 ms of its 11-second Classic Level 11 allowance for completing the turn. The board and phone share a ceiling of 67,759 nodes and 16 plies. The following 30- and 60-second measurements describe earlier benchmark profiles.

The integrated 60-second Classic CPU profile completed a median of 11 plies at 7,037 nodes/s across the six firmware benchmark positions. Search time ranged from 0.173 to 59.752 seconds, with a median of 47.420 seconds. At a 30-second limit the same engine finished at a median of 9.5 plies and 6,845 nodes/s. On the first six-position recapture the shipped 1.0.0 engine completed a median of 6 plies and 5,689 nodes/s. The two new profiles chose the same move on all six positions. Full games at their separate board budgets gave the one-minute profile a 19–46–7 record against the half-minute profile, +59 Elo with a 95% paired-opening interval of +15 to +104. [Strength comparisons and calibration protocol](../README.md#classic-playing-strength)

The firmware’s background Hint has its own publication policy. On one saved 32-ply board position it chose `d2c4` at depth 8 after five seconds and at depth 12 when it finished. Across six cold five-second Hint positions the completed depths were 7, 5, 7, 4, 9 and 5. The nine-second CPU test profile searched at least 51,639 nodes across four nontrivial positions and matched the earlier one-minute move on five of the six positions. A shared move proves agreement on that position. Overall playing strength requires paired games. The companion firmware includes the physical replay and match tools under `tools/elo`. [Litch firmware](https://github.com/foxieproducts/litch)

A same-boot compiler check used identical scalar row-replacement and clipped squared-dot loops, 32 real network rows and the same aligned inputs. After one warm-up pair, 17 timed pairs alternated compiler order. A batch of 96 replacements and 96 reductions took a median 407,573 cycles at `-Os` and 366,409 at `-O3`. All 18 paired checksums matched. Compiling the full scalar evaluation unit at `-O3` added 498 bytes of target code. The firmware comparison above uses `-Os` for the scalar fallback. [Scalar evaluator](../src/classic_chess_nnue.cpp)

### Accumulator depth experiment

A host trial compared bounded lazy stacks against one in-place accumulator at engine `706660e`, before cache compaction. Twelve interleaved Release runs per configuration used the six board benchmark positions, a limit of 65,536 nodes per position, a preliminary root and maximum depth 24. Every run produced the same six moves, scores, completed depths and 327,843 total nodes. A lazy level recorded the piece changes and materialized them on first evaluation. Above its limit, the trial updated and reversed the deepest slot in place.

| Accumulator slots | Xtensa Classic state bytes | Feature-pair row loads per panel | Median host panel, ms |
| ---: | ---: | ---: | ---: |
| 1, eager | 12,624 | 2,078,945 | 143.4 |
| 4, lazy | 14,272 | 2,014,510 | 144.1 |
| 32, lazy | 29,328 | 767,719 | 138.1 |

The 32-slot trial added 16,704 bytes to save 5.3 ms on this host panel. The 4-slot trial added 1,648 bytes and showed no host speedup. The tight internal-RAM budget favors the single in-place accumulator in the firmware candidate.

## Shipped Litch-Max 1.0.0 board measurements

The Litch 1.0 calibration used a USB-powered V3.3 running at 240 MHz with normal board services active. The board searched each of six fixed Classic positions once at each of the eleven levels, giving 66 measurements. The table summarizes each level’s six positions with medians and ranges. It rounds node and time medians to whole values. Worker time runs from search start to the final move. The measurement excludes input handling and delivery of the move to the player.

Here is one of the six positions, an Italian opening with White to move. The levels are firmware presets. Node counts include work spent trying to reach a deeper iteration.

```text
r1bqkb1r/pppp1ppp/2n2n2/4p3/2B1P3/5N2/PPPP1PPP/RNBQK2R w KQkq - 4 4
```

| Level | Median nodes (range) | Completed depth, plies (range) | Worker time, ms (range) |
| ---: | ---: | ---: | ---: |
| 1 | 36 (2–42) | 1 (1–1) | 8 (2–8) |
| 2 | 577 (14–1,117) | 2 (2–2) | 89 (3–177) |
| 3 | 3,264 (171–3,584) | 2 (1–4) | 636 (24–654) |
| 4 | 7,552 (171–9,852) | 3 (2–6) | 1,406 (25–1,430) |
| 5 | 14,400 (171–28,032) | 3 (3–6) | 2,808 (23–2,815) |
| 6 | 24,960 (171–49,152) | 4 (3–7) | 4,909 (24–4,919) |
| 7 | 34,624 (171–66,176) | 4 (3–7) | 7,010 (25–7,025) |
| 8 | 51,648 (171–101,248) | 4 (3–7) | 10,508 (26–10,524) |
| 9 | 88,704 (171–174,080) | 5 (3–8) | 17,517 (28–17,525) |
| 10 | 146,880 (171–277,888) | 5 (3–8) | 28,014 (28–28,021) |
| 11 | 312,704 (171–591,360) | 6 (3–9) | 60,006 (28–60,014) |

These measurements use the `classic-fast-deadlines-v3` CPU policy recorded in the [calibration dataset](https://github.com/foxieproducts/litch/blob/main/tools/elo/classic_strength_1_0.json). In that 1.0 calibration, Level 11 had a 60-second time limit and a 1.8-million-node ceiling. Position complexity changes both node count and depth, so measure the positions that matter on your own target. A separate desktop match used work budgets derived from this calibration to estimate [playing strength](../README.md#classic-playing-strength).

## Choosing a budget

**Classic.** Start with an explicit `maxNodes` and `maxDepth`. The [Classic example](../examples/classic.cpp) sets 4,096 nodes and three plies. One ply is one player's move. Full search also examines tactical continuations at the horizon (quiescence), which count toward the node limit. Leave `firstRootNodeReserve` at zero for a strict node limit. A larger reserve can let the first root exceed `maxNodes`. A zero node limit removes that cap.

A quick one- or two-ply static evaluation (`staticLeafOnly` with the corresponding depth) can suit a novice opponent. It can miss a recapture or tactic beyond that horizon. Full search spends more work exploring such positions. Inspect `completedDepth` and `available` before playing a result. An interrupted search can retain a legal move from the last completed depth. If it never completed an eligible depth, it may have no move to play. Supply the real position's reversible halfmove count through `reversibleHalfmoves` when the fifty-move rule matters.

**Wall time.** A node budget alone cannot promise a response time. Supply a monotonic deadline through `SearchConfig::shouldStop` and `stopContext`. This desktop example uses a Classic `SearchConfig config` and `<chrono>`.

```cpp
using Clock = std::chrono::steady_clock;
auto deadline = Clock::now() + std::chrono::milliseconds(200);
config.stopContext = &deadline;
config.shouldStop = [](void* context) {
    return Clock::now() >= *static_cast<const Clock::time_point*>(context);
};
// Run the search while deadline is in scope.
```

On a board, use its monotonic timer in the callback. Cancellation is cooperative and takes effect at search checkpoints. Classic also exposes `cooperate` for the caller to yield to other tasks. Keep callbacks short and let search run off the input or display thread.

**Duck.** Its depth counts complete turns. Each ordinary chess move branches again over empty Duck destinations, so a one-turn Duck search and a one-ply Classic search cover different amounts of work. Set Duck's own `maxNodes` and `maxDepth` and pass a deadline callback to `FindBestDuckChessTurn` if needed. Check its return value and `completedDepth` before using the move. A budget that expires partway through the first depth can leave an empty result. The two variants also report scores in different units (100 per Classic pawn and 1,000 per Duck pawn).

Keep the Duck square alongside the FEN. The blocker cannot be captured. After an ordinary chess move, commit the resulting FEN and new Duck square together. Capturing the opposing king wins immediately and ends the turn before placement. The [Duck example](../examples/duck.cpp) exercises both paths.
