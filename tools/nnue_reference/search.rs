//! Command-line access to the pinned upstream engine. UCI handling is upstream's own module.
use chess_core::{Color, GameStatus, Move, Position, game_status, legal_moves, parse_uci};
use chess_engine::{Engine, IterationInfo, SearchHooks, SearchLimits, SearchTables, TtEntry};
use std::io::{self, BufRead, Write};
use std::mem::size_of;
use std::time::Instant;

const USAGE: &str = "usage: reference [uci | config | lmr | eval FEN | endgames | see FEN [MOVE] | mate white|black PLIES FEN [MOVE ...] | search nodes|depth LIMIT TT_ENTRIES CHECK_INTERVAL FEN [MOVE ...]]";

fn position(fen: &str) -> Result<Position, String> {
    if fen == "startpos" {
        return Ok(Position::start());
    }
    Position::from_fen(fen).map_err(|e| format!("invalid FEN: {e:?}"))
}

fn legal_move(pos: &Position, text: &str) -> Result<Move, String> {
    parse_uci(pos, text).ok_or_else(|| format!("illegal move {text}"))
}

fn replay(fen: &str, moves: &[String], require_ongoing: bool) -> Result<(Position, Vec<u64>), String> {
    let mut pos = position(fen)?;
    let mut history = Vec::with_capacity(moves.len());
    for text in moves {
        if require_ongoing && game_status(&pos, &history).is_over() {
            return Err(format!("game ended before {text}"));
        }
        let mv = legal_move(&pos, text)?;
        history.push(pos.hash());
        pos = pos.make_move(mv);
    }
    Ok((pos, history))
}

fn forces_mate(pos: &Position, attacker: Color, left: u8, history: &mut Vec<u64>, nodes: &mut u64) -> bool {
    *nodes += 1;
    let attacking = pos.side_to_move() == attacker;
    if left == 0 && (attacking || !pos.in_check()) {
        return false;
    }
    match game_status(pos, history) {
        GameStatus::Checkmate { winner } => return winner == attacker,
        GameStatus::Ongoing if left > 0 => {}
        _ => return false,
    }
    let mut choices: Vec<_> = legal_moves(pos).as_slice().iter()
        .map(|&mv| (mv, pos.make_move(mv))).collect();
    choices.sort_by_key(|(mv, child)| (!child.in_check(), !mv.is_capture()));
    history.push(pos.hash());
    // One successful attacking line suffices. Every legal defense must lose.
    let result = if attacking {
        choices.iter().any(|(_, child)| (left != 1 || child.in_check())
            && forces_mate(child, attacker, left - 1, history, nodes))
    } else {
        choices.iter().all(|(_, child)| forces_mate(child, attacker, left - 1, history, nodes))
    };
    history.pop();
    result
}

fn mate(args: &[String]) -> Result<(), String> {
    let [color, plies, fen, moves @ ..] = args else { return Err(USAGE.into()); };
    let attacker = match color.as_str() {
        "white" => Color::White,
        "black" => Color::Black,
        _ => return Err(USAGE.into()),
    };
    let plies = plies.parse::<u8>().map_err(|_| "invalid proof horizon in plies")?;
    let (pos, mut history) = replay(fen, moves, true)?;
    let mut nodes = 0;
    let forced = forces_mate(&pos, attacker, plies, &mut history, &mut nodes);
    println!("forced {forced} attacker {color} plies {plies} legal_moves {} nodes {nodes}",
             legal_moves(&pos).as_slice().len());
    Ok(())
}

struct Clock {
    start: Instant,
    interval: u64,
    completed_nodes: u64,
}

impl SearchHooks for Clock {
    fn now_ms(&self) -> u64 {
        self.start.elapsed().as_millis() as u64
    }
    fn check_interval(&self) -> u64 {
        self.interval
    }
    fn on_iteration(&mut self, info: &IterationInfo) {
        self.completed_nodes = info.nodes;
    }
}

fn search(args: &[String]) -> Result<(), String> {
    let [kind, value, entries, interval, fen, moves @ ..] = args else {
        return Err(USAGE.into());
    };
    let limits = match kind.as_str() {
        "nodes" => SearchLimits {
            max_nodes: Some(value.parse().map_err(|_| "invalid node limit")?),
            ..SearchLimits::depth(90)
        },
        "depth" => SearchLimits::depth(value.parse::<u8>().map_err(|_| "invalid depth")?.min(90)),
        _ => return Err(USAGE.into()),
    };
    let entries = entries.parse::<usize>().map_err(|_| "invalid TT size")?;
    let interval = interval.parse::<u64>().map_err(|_| "invalid check interval")?;
    if entries == 0 || entries > 100_000_000 || interval == 0 {
        return Err("TT entries must be 1..100000000, check interval must be positive".into());
    }
    let (pos, history) = replay(fen, moves, false)?;
    let mut tables = Box::new(SearchTables::new());
    let mut tt = vec![TtEntry::EMPTY; entries];
    let mut clock = Clock { start: Instant::now(), interval, completed_nodes: 0 };
    let result = Engine::new(&mut tables, &mut tt).search(&pos, &history, &limits, &mut clock);
    let pv = result.pv().iter().map(ToString::to_string).collect::<Vec<_>>().join(" ");
    println!("bestmove {} score {} depth {} seldepth {} nodes {} completed_nodes {} pv {}",
             result.best_move, result.score, result.depth, result.seldepth, result.nodes,
             clock.completed_nodes, pv);
    Ok(())
}

fn dispatch(args: &[String]) -> Result<(), String> {
    match args.first().map(String::as_str) {
        None | Some("uci") if args.len() <= 1 => crate::uci::run(),
        Some("config") if args.len() == 1 => {
            let (file, hidden, bytes, integer) = chess_engine::nnue::net_info();
            println!("network {file} bytes {bytes} hidden {hidden} transformer {integer}");
            println!("tables_bytes {} tt_entry_bytes {} max_ply {} pv_len {}",
                     size_of::<SearchTables>(), size_of::<TtEntry>(),
                     chess_engine::search::MAX_PLY, chess_engine::PV_LEN);
            println!("see_piece_values {:?}", chess_engine::see::PIECE_VALUES);
            for level in 1..=chess_engine::LEVEL_COUNT {
                println!("level {level} {:?}", chess_engine::level_limits(level, 0));
            }
        }
        Some("lmr") if args.len() == 1 => {
            let mut out = io::stdout().lock();
            for row in &chess_engine::search::LMR_REDUCTIONS {
                out.write_all(row).map_err(|e| e.to_string())?;
            }
        }
        Some("eval") if args.len() == 2 => {
            let pos = position(&args[1])?;
            println!("nnue {} endgame {:?}", chess_engine::evaluate_position(&pos),
                     chess_engine::endgame::evaluate(&pos));
        }
        Some("endgames") if args.len() == 1 => {
            for line in io::stdin().lock().lines() {
                let pos = position(&line.map_err(|e| e.to_string())?)?;
                match chess_engine::endgame::evaluate(&pos) {
                    Some(score) => println!("{score}"),
                    None => println!("none"),
                }
            }
        }
        Some("see") if args.len() == 2 || args.len() == 3 => {
            let pos = position(&args[1])?;
            if let Some(text) = args.get(2) {
                println!("{}", chess_engine::see::see(&pos, legal_move(&pos, text)?));
            } else {
                for &mv in legal_moves(&pos).as_slice() {
                    println!("{mv} {}", chess_engine::see::see(&pos, mv));
                }
            }
        }
        Some("search") => return search(&args[1..]),
        Some("mate") => return mate(&args[1..]),
        _ => return Err(USAGE.into()),
    }
    Ok(())
}

pub fn run() {
    let args: Vec<_> = std::env::args().skip(1).collect();
    if let Err(error) = dispatch(&args) {
        eprintln!("{error}");
        std::process::exit(2);
    }
}
