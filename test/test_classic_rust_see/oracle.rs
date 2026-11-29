// Host-only differential driver. The wrapper compiles the pinned upstream
// implementation unchanged and streams its scores to the C++ fixture runner.
use chess_core::{Move, Position, legal_moves, parse_uci};
use std::io::{self, BufRead, BufWriter, Write};

fn emit(out: &mut impl Write, fen: &str, pos: &Position, mv: Move) {
    writeln!(out, "{}\t{}\t{}", fen, mv, crate::see::see(pos, mv)).unwrap();
}

pub fn run() {
    let mut out = BufWriter::new(io::stdout().lock());
    for line in io::stdin().lock().lines().map_while(Result::ok) {
        let (fen, uci) = line.split_once('\t').unwrap();
        let pos = Position::from_fen(fen).unwrap();
        let mv = parse_uci(&pos, uci).unwrap_or_else(|| panic!("illegal {uci} in {fen}"));
        emit(&mut out, fen, &pos, mv);
    }
    // Use the upstream SEE unit test's four starts, xorshift and walk length.
    let starts = [
        chess_core::START_FEN,
        "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
        "r2q1rk1/pp2bppp/2n1pn2/3p4/2PP4/2N1PN2/PP3PPP/R2QKB1R w KQ - 0 9",
        "2r2rk1/1bqnbppp/p2ppn2/1p6/3NPP2/1BN1B3/PPPQ2PP/2KR3R w - - 0 1",
    ];
    let mut fen = String::new();
    for (n, start) in starts.iter().enumerate() {
        for game in 0..40u64 {
            let mut pos = Position::from_fen(start).unwrap();
            let mut seed = 0x9e37_79b9_7f4a_7c15u64 ^ (game * 7919 + n as u64);
            for _ in 0..80 {
                let moves = legal_moves(&pos);
                if moves.is_empty() {
                    break;
                }
                fen.clear();
                pos.write_fen(&mut fen).unwrap();
                for &mv in moves.as_slice() {
                    if mv.is_capture() || mv.promotion_kind().is_some() {
                        emit(&mut out, &fen, &pos, mv);
                    }
                }
                seed ^= seed << 13;
                seed ^= seed >> 7;
                seed ^= seed << 17;
                let next = moves.as_slice()[seed as usize % moves.len()];
                if !next.is_capture() && next.promotion_kind().is_none() {
                    emit(&mut out, &fen, &pos, next);
                }
                pos = pos.make_move(next);
            }
        }
    }
}
