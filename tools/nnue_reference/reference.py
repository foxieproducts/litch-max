#!/usr/bin/env python3
"""Verify NNUE test vectors or build the pinned Rust search reference offline."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


PIN = "86d351b5ce89d990fbda38f4ac86dda63473ddb5"
NETWORK_SHA256 = "f345ebc5903e5d4c4af77b154021aa7480143df2b741117bea13b42951982813"
HERE = Path(__file__).resolve().parent
FIXTURE = HERE.parents[1] / "test/test_classic_nnue_reference/production.txt"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("upstream", type=Path, help="local esp32-rust-chess checkout")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--write", action="store_true", help="replace the tracked regression fixture")
    mode.add_argument("--score", action="store_true", help="read one FEN per line and emit centipawns")
    mode.add_argument("--build-search", type=Path, metavar="EXECUTABLE",
                      help="build the original host UCI and search comparison commands offline")
    mode.add_argument("--build-order", type=Path, metavar="EXECUTABLE",
                      help="build an isolated probe for the original private move-ordering methods")
    args = parser.parse_args()
    root = args.upstream.resolve()
    revision = subprocess.check_output(["git", "-C", root, "rev-parse", "HEAD"], text=True).strip()
    sources = ["Cargo.toml", "crates/chess-core", "crates/chess-engine", "crates/nnue-core"]
    if args.build_search:
        sources.append("sim/src/uci.rs")
    executable = args.build_search or args.build_order
    if executable and executable.is_dir():
        parser.error("supply an executable filename")
    changes = subprocess.check_output(["git", "-C", root, "status", "--porcelain", "--", *sources])
    if revision != PIN or changes:
        parser.error(f"expected unmodified upstream source at {PIN}")
    network = root / "crates/chess-engine/nets/h128-v4-i8.bin"
    if hashlib.sha256(network.read_bytes()).hexdigest() != NETWORK_SHA256:
        parser.error(f"unexpected production network bytes in {network}")

    # This standalone manifest references only three local crates. Cargo does not
    # resolve any simulator, firmware or web dependencies from upstream's workspace.
    with tempfile.TemporaryDirectory(prefix="litch-nnue-reference-") as directory:
        work = Path(directory)
        manifest = work / "Cargo.toml"
        entry = HERE / "main.rs"
        crates = root / "crates"
        if args.build_search:
            # Compile the checked-out upstream UCI itself. Its normal simulator
            # also links a web server, whereas this executable needs only chess.
            entry = work / "main.rs"
            modules = {"uci": root / "sim/src/uci.rs", "diagnostics": HERE / "search.rs"}
            entry.write_text("".join(f"#[path = {json.dumps(str(path))}] mod {name};\n"
                                     for name, path in modules.items())
                             + "fn main() { diagnostics::run() }\n", encoding="utf-8")
        elif args.build_order:
            # The private methods are visible to a child module. In a temporary
            # copy, append only its declaration; every upstream method stays intact.
            overlay = work / "upstream"
            crates = overlay / "crates"
            for name in ("chess-core", "chess-engine", "nnue-core"):
                shutil.copytree(root / "crates" / name, crates / name)
            package = (root / "Cargo.toml").read_text().split("[workspace.package]", 1)[1]
            (overlay / "Cargo.toml").write_text(
                '[workspace]\nresolver = "3"\nmembers = ["crates/*"]\n[workspace.package]'
                + package, encoding="utf-8")
            with (crates / "chess-engine/src/search.rs").open("a", encoding="utf-8") as f:
                f.write(f'\n#[path = {json.dumps(str(HERE / "order.rs"))}] pub mod order_probe;\n')
            entry = work / "main.rs"
            entry.write_text("fn main() { chess_engine::search::order_probe::run() }\n",
                             encoding="utf-8")
        crates_and_features = [("chess-core", ""), ("chess-engine", "")]
        if not executable:
            crates_and_features.append(("nnue-core", ', features = ["std"]'))
        dependencies = "\n".join(
            f"{name} = {{ path = {json.dumps(str(crates / name))}{features} }}"
            for name, features in crates_and_features
        )
        manifest.write_text(
            '[package]\nname = "litch-nnue-reference"\nversion = "0.1.0"\nedition = "2024"\n'
            '[[bin]]\nname = "reference"\n'
            f'path = {json.dumps(str(entry))}\n[dependencies]\n{dependencies}\n'
            + ('[profile.release]\ncodegen-units = 1\nlto = "fat"\n' if executable else ''),
            encoding="utf-8",
        )
        env = {**os.environ, "NNUE_NET": str(network), "CARGO_TARGET_DIR": str(work / "target")}
        if executable:
            subprocess.run(["cargo", "build", "--quiet", "--offline", "--release",
                            "--manifest-path", str(manifest)], env=env, check=True)
            filename = "reference.exe" if os.name == "nt" else "reference"
            shutil.copy2(work / "target/release" / filename, executable)
            print(executable.resolve())
            return 0
        cmd = ["cargo", "run", "--quiet", "--offline", "--release", "--manifest-path", str(manifest)]
        if args.score:
            return subprocess.run([*cmd, "--", "--score"], env=env).returncode
        actual = subprocess.check_output(cmd, env=env)
    if args.write:
        FIXTURE.write_bytes(actual)
    elif actual != FIXTURE.read_bytes():
        sys.exit("production fixture differs from the pinned Rust evaluator")
    print(f"{hashlib.sha256(actual).hexdigest()}  {FIXTURE.name}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
