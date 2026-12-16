# KR v K rank certificate

`src/duck_rook_rank.hpp` contains a read-only, five-bit rank table for three-piece king-and-rook versus king positions. The certificate assumes no castling rights and a Duck already on an empty square. A returned rank is an upper bound on attacker turns to a win under the rank recurrence. Zero means invalid input or no certificate.

Squares use the engine's `a8 == 0` numbering. The lookup reflects and transposes the board into one of ten lone-king representatives, then reads the packed flash table. The table contains 10 × 64 × 64 entries and occupies 25,600 bytes.

The generator is portable C++17 and uses no third-party dependencies. From the `lib/litch-max` directory:

```sh
c++ -O3 -std=c++17 -Wall -Wextra -Werror tools/duck_rook/generate.cpp -o /tmp/generate-duck-rook-ranks
/tmp/generate-duck-rook-ranks --output src/duck_rook_rank_data.inc
/tmp/generate-duck-rook-ranks --check src/duck_rook_rank_data.inc
```

Generation recomputes the monotone rank recurrence, checks old-Duck coverage for every canonical layout, checks direct witnesses on a deterministic sample, compares the packed lookup on all 249,984 labeled piece layouts and all eight board symmetries, and verifies invalid inputs return zero. A normal `BUILD_TESTING` CTest target runs the same deterministic check against the checked-in data.
