#!/usr/bin/env python3
"""Compare original Rust and C++ lone-king scores on deterministic legal positions."""

import argparse
from pathlib import Path
import random
import subprocess

import chess


# Uppercase pieces belong to the stronger side. Lowercase pieces exercise
# inputs on which the weaker side also has material and NNUE takes over.
MATERIAL = ("", "N", "NN", "NNN", "B", "BB", "BBB", "BN", "BBN", "BNN",
            "Q", "R", "RR", "RQ", "QB", "RN", "QRBN", "QQB", "PR", "p", "n", "Rr", "Bb", "NPp")


def positions():
    rng = random.Random(0x86D351B5)
    for material in MATERIAL:
        for strong in (chess.WHITE, chess.BLACK):
            for turn in (chess.WHITE, chess.BLACK):
                for _ in range(128):
                    while True:
                        board = chess.Board(None)
                        board.turn = turn
                        pieces = "Kk" + material
                        for square, symbol in zip(rng.sample(range(64), len(pieces)), pieces):
                            piece = chess.Piece.from_symbol(symbol if strong else symbol.swapcase())
                            board.set_piece_at(square, piece)
                        if board.is_valid():
                            yield board.fen()
                            break


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rust", type=Path, help="executable built with reference.py --build-search")
    parser.add_argument("cpp", type=Path, help="CMake test_classic_rust_endgame executable")
    args = parser.parse_args()
    fens = list(positions())
    corpus = "\n".join(fens) + "\n"

    def score(executable, mode):
        result = subprocess.run([executable.resolve(), mode], input=corpus,
                                text=True, capture_output=True, check=True)
        scores = result.stdout.splitlines()
        if len(scores) != len(fens):
            raise SystemExit(f"{executable} returned {len(scores)} scores for {len(fens)} positions")
        return scores

    rust = score(args.rust, "endgames")
    cpp = score(args.cpp, "--score")
    for fen, expected, actual in zip(fens, rust, cpp):
        if expected != actual:
            raise SystemExit(f"{fen}: Rust {expected}, C++ {actual}")
    print(f"{len(fens)} legal positions matched, including {rust.count('none')} NNUE fallbacks")


if __name__ == "__main__":
    main()
