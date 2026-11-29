//! Native oracle. Both the rules and the evaluator are from the pinned Rust checkout.
use chess_core::{GameStatus, Position, START_FEN, game_status, legal_moves, parse_uci};
use nnue_core::{Accumulator, Network, board::Board, output_bucket};
use std::collections::HashSet;
use std::fmt::Write;
use std::io::{self, BufRead};

#[repr(align(64))]
struct Aligned([u8; 102784]);
static BYTES: Aligned = Aligned(*include_bytes!(env!("NNUE_NET")));

const FNV_OFFSET: u64 = 0xcbf29ce484222325;
const FNV_PRIME: u64 = 0x100000001b3;

#[derive(Default)]
struct Coverage {
    inputs: HashSet<String>,
    positions: usize,
    buckets: [[usize; 8]; 2],
}

// Hash the little-endian bytes of all 256 signed lanes in White, Black order.
// The fixture keeps a checkpoint every 16 positions. Every scalar score is stored verbatim.
fn record(net: &Network<128>, position: &Position, hash: &mut u64, stats: &mut Coverage) -> i32 {
    let mut fen = String::new();
    position.write_fen(&mut fen).unwrap();
    let board = Board::from_fen(&fen).unwrap();
    let mut acc = Accumulator::<128>::new();
    acc.refresh(net, board.pieces.iter().copied());
    let score = chess_engine::evaluate_position(position);
    assert_eq!(score, acc.evaluate(net, board.stm, board.piece_count()), "{fen}");
    for side in 0..2 {
        for value in acc.lanes(side) {
            for byte in value.to_le_bytes() {
                *hash = (*hash ^ u64::from(byte)).wrapping_mul(FNV_PRIME);
            }
        }
    }
    stats.positions += 1;
    stats.buckets[board.stm][output_bucket(board.piece_count(), 8)] += 1;
    // Rights, EP and clocks are absent from the network inputs.
    let placement_and_turn = fen.splitn(3, ' ').take(2).collect::<Vec<_>>().join(" ");
    stats.inputs.insert(placement_and_turn);
    score
}

fn next_random(state: &mut u32) -> usize {
    *state ^= *state << 13;
    *state ^= *state >> 17;
    *state ^= *state << 5;
    *state as usize
}

fn replay(net: &Network<128>, fen: &str, forced: &[&str], plies: usize, seed: u32, stats: &mut Coverage) {
    println!("fen {fen}");
    let mut pos = Position::from_fen(fen).unwrap();
    let mut history = Vec::new();
    let mut state = seed;
    let mut hash = FNV_OFFSET;
    let mut block = 1;
    let mut steps = format!(" root {}", record(net, &pos, &mut hash, stats));
    for ply in 0..plies {
        if game_status(&pos, &history) != GameStatus::Ongoing {
            assert!(ply >= forced.len(), "premature termination: {fen} {forced:?}");
            break;
        }
        let next = if let Some(uci) = forced.get(ply) {
            parse_uci(&pos, uci).unwrap_or_else(|| panic!("illegal prefix: {fen} {uci}"))
        } else {
            let legal = legal_moves(&pos);
            legal.as_slice()[next_random(&mut state) % legal.len()]
        };
        history.push(pos.hash());
        pos = pos.make_move(next);
        let score = record(net, &pos, &mut hash, stats);
        write!(steps, " {next} {score}").unwrap();
        block += 1;
        if block == 16 {
            println!("{hash:016x}{steps}");
            steps.clear();
            block = 0;
            hash = FNV_OFFSET;
        }
    }
    if block != 0 {
        println!("{hash:016x}{steps}");
    }
}

fn clipping_edges(net: &Network<128>) {
    // Public upstream methods can construct arbitrary lanes with a synthetic
    // transformer. Use the original production output layer to score them.
    let mut data = Aligned(BYTES.0);
    let arch = nnue_core::Arch::detect(&data.0).unwrap();
    data.0[arch.ft_offset..arch.ft_bias_offset].fill(0);
    for bias in data.0[arch.ft_bias_offset..arch.ft_bias_offset + 256].chunks_exact_mut(2) {
        bias.copy_from_slice(&i16::MAX.to_le_bytes());
    }
    data.0[arch.ft_offset..arch.ft_offset + 128].fill((-128i8) as u8);
    data.0[arch.ft_offset + 128..arch.ft_offset + 256].fill((-127i8) as u8);
    let transformer = Network::<128>::new(&data.0).unwrap();
    let mut acc = Accumulator::new();
    acc.refresh(&transformer, std::iter::empty());
    let pawn = |sq| nnue_core::PieceSq { color: 0, kind: 0, sq };
    for _ in 0..511 {
        acc.add(&transformer, pawn(0));
    }
    acc.add(&transformer, pawn(1));
    assert!(acc.lanes(0).all(|v| v == i16::MIN));
    assert!(acc.lanes(1).all(|v| v == i16::MAX));
    for count in (2..=30).step_by(4) {
        println!("clip {count} {} {}", acc.evaluate(net, 0, count), acc.evaluate(net, 1, count));
    }
}

fn fixture() {
    let net = Network::<128>::new(&BYTES.0).unwrap();
    let mut stats = Coverage::default();
    println!("# h128-v4-i8.bin | esp32-rust-chess 86d351b5ce89d990fbda38f4ac86dda63473ddb5");
    println!("# Lane checkpoint, then (legal UCI move, resulting side-to-move cp) pairs.");
    clipping_edges(&net);
    for (fen, moves) in [
        ("r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1", &["e1g1", "e8c8"][..]),
        ("r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1", &["e1c1", "e8g8"][..]),
        ("4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 20", &["e5d6"][..]),
        ("4k3/8/8/8/3Pp3/8/8/4K3 b - d3 0 20", &["e4d3"][..]),
    ] {
        replay(&net, fen, moves, moves.len(), 1, &mut stats);
    }
    for (fen, prefix) in [
        ("1r2k3/P7/8/8/8/8/7p/4K3 w - - 0 40", ["a7a8", "a7b8"]),
        ("4k3/7P/8/8/8/8/p7/1R2K3 b - - 0 40", ["a2a1", "a2b1"]),
    ] {
        for squares in prefix {
            for piece in ['n', 'b', 'r', 'q'] {
                replay(&net, fen, &[&format!("{squares}{piece}")], 1, 1, &mut stats);
            }
        }
    }
    let starts = [
        START_FEN,
        "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
        "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1",
        "8/p3k3/6p1/3p4/1P1P3p/5P2/4K3/8 b - - 1 40",
        "8/8/4k3/8/2P5/3K4/8/8 b - - 0 40",
    ];
    for game in 0..55u32 {
        let seed = (game + 1).wrapping_mul(0x9e3779b9);
        replay(&net, starts[game as usize % starts.len()], &[], 128, seed, &mut stats);
    }
    assert!(stats.inputs.len() >= 4000);
    assert!(stats.buckets.iter().flatten().all(|&count| count >= 30));
    eprintln!("{} positions, {} distinct placement/turn inputs. Bucket counts by side: {:?}",
              stats.positions, stats.inputs.len(), stats.buckets);
}

fn main() {
    assert_eq!(chess_engine::nnue::net_info(), ("h128-v4-i8.bin", 128, 102784, "i8"));
    assert_eq!(chess_engine::nnue::net_out_buckets(), 8);
    if std::env::args().nth(1).as_deref() == Some("--score") {
        for line in io::stdin().lock().lines() {
            let fen = line.unwrap();
            let pos = Position::from_fen(&fen).unwrap_or_else(|_| panic!("invalid FEN: {fen}"));
            println!("{}", chess_engine::evaluate_position(&pos));
        }
    } else {
        fixture();
    }
}
