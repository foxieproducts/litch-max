# Litch-Max third-party notices

## mcu-max and micro-Max

The mcu-max code by Gissio is distributed under the [MIT license](https://github.com/Gissio/mcu-max/blob/aa03caffce50729566b5db6965bf735c31f33eea/LICENSE). Keep the copyright and permission notice with copies or substantial portions of the software.

mcu-max is based on [micro-Max 4.8](https://home.hccnet.nl/h.g.muller/umax4_8.c) by H.G. Muller. On August 22, 2026, Muller gave this permission for Micro-Max in response to a question about its use in an electronic chessboard.

> Micro-Max is public domain, so you can use it for whatever purpose you like.

The declaration names Micro-Max without a version restriction. Litch-Max records it as `LicenseRef-micro-Max-Public-Domain` for the underlying work and retains the MIT notice for mcu-max. [Author’s declaration](https://www.talkchess.com/forum/viewtopic.php?p=996683#p996683)

The [complete MIT notice](vendor/mcu-max/LICENSE) ships with the vendored library.

## ESP32 Rust Chess, tinychess and Dog

Litch-Max 1.1.0 uses the trained h128-v4-i8 network from Jan Blaha's ESP32 Rust Chess. It ports the NNUE inference and optional PIE arithmetic, iterative search, static exchange evaluation, move scoring and history, late-move reduction table, transposition table and lone-king endgame evaluation to C++. The upstream MIT grant expressly includes the network. The search and evaluation descend from Timmy6942025's tinychess and Folkert van Heusden's Dog. Retain both original MIT notices with redistributed source, binaries and weights. [Pinned sources and network identity](vendor/esp32-rust-chess/README.md) · [Jan Blaha’s original MIT notice](vendor/esp32-rust-chess/LICENSE) · [Folkert van Heusden’s original MIT notice](vendor/esp32-rust-chess/LICENSE-tinychess)

## Historical reference sources

The frozen [opening-book baseline](tools/engine_knowledge/historical/baseline/) retains
the original Foxie embedded headers under [MPL 2.0](LICENSE). They are copyright
Foxie Products, LLC. The library and its public headers build independently of
that historical snapshot.

## Optional generator dependency

The opening-book generator uses separately installed [python-chess](https://python-chess.readthedocs.io/en/latest/#license) under GPL-3.0-or-later for generation and validation. The C++ library and firmware do not link or bundle python-chess.
