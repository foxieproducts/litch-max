//! Host bridge to the private score_move and update_histories functions in upstream search.rs.
extern crate std;

use super::{MOVE_STACK, Search, SearchHooks, SearchLimits, SearchTables, TranspositionTable, TtEntry};
use chess_core::{Move, Position, Square, parse_uci};
use self::std::{eprintln, format, prelude::v1::*, println};

struct FrozenClock;
impl SearchHooks for FrozenClock {
    fn now_ms(&self) -> u64 { 0 }
}

fn move_list(pos: &Position, list: &str) -> Result<Vec<Move>, String> {
    if list == "-" {
        return Ok(Vec::new());
    }
    list.split(',').map(|text| parse_uci(pos, text).ok_or_else(|| format!("illegal move {text}"))).collect()
}

fn previous_move(text: &str) -> Result<Move, String> {
    if text == "-" {
        return Ok(Move::NULL);
    }
    // Both methods consult only the preceding move's target. Its flags are
    // unavailable in the supplied post-move position and are not consumed here.
    if text.len() != 4 && !(text.len() == 5 && b"qrbn".contains(&text.as_bytes()[4])) {
        return Err("invalid preceding UCI move".into());
    }
    let from = text.get(..2).and_then(Square::parse).ok_or("invalid previous source")?;
    let to = text.get(2..4).and_then(Square::parse).ok_or("invalid previous target")?;
    Ok(Move::new(from, to, 0))
}

fn probe(args: &[String]) -> Result<(), String> {
    let [fen, prev, depth, tried, probes, options @ ..] = args else {
        return Err("usage: rust-order FEN|startpos PREV|- DEPTH TRIED_CSV|- PROBE_CSV [PREFERRED_CSV|-] [REPEAT]".into());
    };
    if options.len() > 2 { return Err("too many arguments".into()); }
    let pos = if fen == "startpos" { Position::start() } else {
        Position::from_fen(fen).map_err(|e| format!("invalid FEN: {e:?}"))?
    };
    let prev = previous_move(prev)?;
    let depth = depth.parse::<u8>().map_err(|_| "invalid depth")?;
    let tried = move_list(&pos, tried)?;
    let probes = move_list(&pos, probes)?;
    let first = move_list(&pos, options.first().map(String::as_str).unwrap_or("-"))?;
    let repeat = options.get(1).map_or(Ok(1), |s| s.parse::<u16>()).map_err(|_| "invalid repeat")?;
    if tried.len() > MOVE_STACK || probes.is_empty() || first.len() > 2 || depth as usize > super::MAX_PLY {
        return Err("invalid move count, preferred list or depth".into());
    }
    let mut tables = Box::new(SearchTables::new());
    tables.moves[..tried.len()].copy_from_slice(&tried);
    let mut tt = [TtEntry::EMPTY];
    let mut search = Search {
        tables: &mut tables, tt: &mut TranspositionTable::new(&mut tt), hooks: &mut FrozenClock,
        limits: SearchLimits::depth(depth), base: 0, top: tried.len(), nodes: 0,
        next_check: 1, seldepth: 0, depth, stopped: false, start_ms: 0,
        deadline_ms: None, hard_deadline_ms: None,
    };
    if let Some(&cutoff) = tried.last() {
        for _ in 0..repeat {
            search.update_histories(&pos, 0, cutoff, depth.into(), prev);
        }
    }
    for mv in probes {
        println!("{mv} {}", search.score_move(&pos, mv, &first, prev));
    }
    Ok(())
}

pub fn run() {
    let args: Vec<_> = std::env::args().skip(1).collect();
    if let Err(error) = probe(&args) {
        eprintln!("{error}");
        std::process::exit(2);
    }
}
