# KR versus K Duck win-rank certificate

`src/duck_rook_rank.hpp` provides an internal, read-only lookup for three-piece
king-and-rook versus lone-king positions. It assumes ordinary king/rook
movement, no castling rights, and a Duck on one of the empty squares. A positive
rank is a conservative upper bound on attacker turns to a win under the
recurrence below. Zero means invalid input or that this table has no certificate.

## Certificate recurrence

For each possible starting Duck square, the attacker needs a legal move
that captures the lone king or leaves the defender with only losing replies.
A capture of the king ends the game immediately. Otherwise the attacker must
also put the Duck on a different empty square. A player with no legal piece
move wins in Duck chess, so the verifier rejects any placement that leaves
the defender unable to move.

The generator implements this as a monotone rank construction. Rank 1 contains
layouts where the attacker can force a win in one compound turn. For candidate
rank `k`, it tests the following conditions for every nonterminal attack.

1. The old Duck must not block the attacker move's path.
2. A legal replacement square must be empty and different from the old square.
3. The defender must have a legal move. Every available king step must allow
   an immediate recapture or leave a position of rank at most `k - 1`.

The Duck can block at most one escape square. The generator combines the
starting Duck squares covered by each attacking move. Rank `k` requires
coverage of every starting square. A child rank covers every possible Duck
placement by the defender, so the bound still holds after the defender has
relocated the Duck. A king that captures the rook must land next to the
attacking king for an immediate recapture. Every other reply strictly
decreases the rank, ruling out a cycle.

The certificate applies only when the rook side is to move with exactly
these three pieces, no castling rights or en passant square, and an on-board
Duck. The generator
checks the mask proof for every canonical layout and directly enumerates all
king replies for a deterministic sample of old-Duck placements.

## Table and regeneration

Squares use Litch's `a8 == 0` numbering. The lookup folds board symmetries into
ten representative lone-king squares and reads a five-bit value from a 10 ×
64 × 64 table, occupying 25,600 bytes of read-only data.

The generator is portable C++17 and has no third-party dependencies. From the
`lib/litch-max` directory, compile it without the production-header check so it
can regenerate the include even when that include is absent or damaged.

```sh
c++ -O3 -std=c++17 -Wall -Wextra -Werror tools/duck_rook/generate.cpp -o /tmp/generate-duck-rook-ranks
/tmp/generate-duck-rook-ranks --output /tmp/duck_rook_rank_data.inc
/tmp/generate-duck-rook-ranks --check /tmp/duck_rook_rank_data.inc
```

Compare the temporary output with `src/duck_rook_rank_data.inc` before replacing
the checked-in generated file. A normal `BUILD_TESTING` CTest target enables the
production-header check. It verifies byte-for-byte output, every one of the
249,984 labeled piece layouts, all eight symmetries, invalid inputs, and the
mask and sampled-witness checks.

```sh
cmake -S . -B /tmp/litch-duck-rook-build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build /tmp/litch-duck-rook-build --target test_duck_rook_rank_data
ctest --test-dir /tmp/litch-duck-rook-build -R duck_rook_rank_data --output-on-failure
```

## Check the engine's moves

The independent verifier uses the production move generator. The default
test asks the public search API to choose moves for both colors across the
full range of ranks. The longer check looks for a winning action for each
of the 249,984 labeled piece layouts and all 61 possible starting Duck
squares. It checks possible replies to those actions separately from the
public search sample.

```sh
cmake --build /tmp/litch-duck-rook-build --target test_duck_rook_policy
ctest --test-dir /tmp/litch-duck-rook-build -R duck_rook_policy --output-on-failure
/tmp/litch-duck-rook-build/test_duck_rook_policy --exhaustive
```
