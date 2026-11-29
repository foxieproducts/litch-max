#!/usr/bin/env python3
"""Check or regenerate scalar test vectors using the pinned, unmodified Rust engine."""

import argparse
import hashlib
import json
import os
from pathlib import Path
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
    args = parser.parse_args()
    root = args.upstream.resolve()
    revision = subprocess.check_output(["git", "-C", root, "rev-parse", "HEAD"], text=True).strip()
    sources = ["Cargo.toml", "crates/chess-core", "crates/chess-engine", "crates/nnue-core"]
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
        dependencies = "\n".join(
            f"{name} = {{ path = {json.dumps(str(root / 'crates' / name))}{features} }}"
            for name, features in [
                ("chess-core", ""), ("chess-engine", ""), ("nnue-core", ', features = ["std"]')
            ]
        )
        manifest.write_text(
            '[package]\nname = "litch-nnue-reference"\nversion = "0.1.0"\nedition = "2024"\n'
            '[[bin]]\nname = "reference"\n'
            f'path = {json.dumps(str(HERE / "main.rs"))}\n[dependencies]\n{dependencies}\n',
            encoding="utf-8",
        )
        env = {**os.environ, "NNUE_NET": str(network), "CARGO_TARGET_DIR": str(work / "target")}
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
