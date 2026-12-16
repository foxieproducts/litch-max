# KR versus K Duck win-rank certificate

`src/duck_rook_rank.hpp` provides an internal, read-only lookup for three-piece
king-and-rook versus lone-king positions. It assumes ordinary king/rook
movement, no castling rights, and a Duck on one of the empty squares. A positive
rank is a conservative upper bound on attacker turns to a win under the
recurrence below. Zero means invalid input or that this table has no certificate.

## Certificate recurrence

For a fixed layout and each possible old Duck square, the attacker must have at
least one legal compound turn: make a legal king or rook move, then place the
Duck on an empty square other than its old square. After the placement, every
legal lone-king reply must preserve a lower-rank win. A direct king/rook capture
of the lone king is an immediate win. If the defender has no legal piece move,
the rules award the win to the side to move, so an attacker turn that leaves the
defender fowled is a winning certificate.

The generator implements this as a monotone rank construction. Rank 1 contains
layouts where the attacker can force a win in one compound turn. For candidate
rank `k`, it checks each attacker move and computes which old-Duck squares that
move can cover:

1. The old Duck must not block the attacker move's path.
2. A legal replacement square must be empty and different from the old square.
3. Every defender king destination must either be fowled by the replacement
   Duck or lead to a child layout already ranked at most `k - 1`.

For one attacker move, at most one defender destination can be rescued by the
single replacement Duck. The generator forms the mask of old-Duck squares
covered by each move and unions these masks with the squares where no attacker
move is legal (the defender is already fowled). A layout receives rank `k` only
when the union covers every possible old-Duck square. The child-rank bound makes
the construction monotone and prevents same-rank cycles. Capturing the rook is
accepted only when the attacking king can immediately recapture the lone king
and the child bound permits that shorter win.

This certificate is deliberately limited to the three-piece material class;
it does not model castling, other pieces, repetition, or history. The generator
checks the mask proof for every canonical layout and directly enumerates all
king replies for a deterministic sample of old-Duck placements.

## Table and regeneration

Squares use Litch's `a8 == 0` numbering. The lookup folds board symmetries into
ten representative lone-king squares and reads a five-bit value from a 10 ×
64 × 64 table, occupying 25,600 bytes of read-only data.

The generator is portable C++17 and has no third-party dependencies. From the
`lib/litch-max` directory, compile it without the production-header check so it
can regenerate the include even when that include is absent or damaged:

```sh
c++ -O3 -std=c++17 -Wall -Wextra -Werror tools/duck_rook/generate.cpp -o /tmp/generate-duck-rook-ranks
/tmp/generate-duck-rook-ranks --output /tmp/duck_rook_rank_data.inc
/tmp/generate-duck-rook-ranks --check /tmp/duck_rook_rank_data.inc
```

Compare the temporary output with `src/duck_rook_rank_data.inc` before replacing
the checked-in generated file. A normal `BUILD_TESTING` CTest target enables the
production-header check; it verifies byte-for-byte output, every one of the
249,984 labeled piece layouts, all eight symmetries, invalid inputs, and the
mask and sampled-witness checks. Run it with:

```sh
cmake -S . -B /tmp/litch-duck-rook-build -DBUILD_TESTING=ON
cmake --build /tmp/litch-duck-rook-build --target test_duck_rook_rank_data
ctest --test-dir /tmp/litch-duck-rook-build -R duck_rook_rank_data --output-on-failure
```
