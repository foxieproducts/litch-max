"""Compare the native SEE test executable with unchanged Rust sources, offline."""

import argparse
import json
from pathlib import Path
import subprocess
import tempfile


PIN = "86d351b5ce89d990fbda38f4ac86dda63473ddb5"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--upstream", required=True, type=Path)
    parser.add_argument("--test-exe", required=True, type=Path)
    parser.add_argument("--rustc", default="rustc")
    args = parser.parse_args()
    upstream = args.upstream.resolve()
    binary = args.test_exe.resolve()
    # Read exact blobs from the commit, independent of worktree state.
    if subprocess.check_output(["git", "-C", upstream, "rev-parse", PIN + "^{commit}"], text=True).strip() != PIN:
        raise ValueError("pinned esp32-rust-chess revision unavailable")
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        core = "crates/chess-core/src"
        see = "crates/chess-engine/src/see.rs"
        paths = subprocess.check_output(
            ["git", "-C", upstream, "ls-tree", "-r", "--name-only", PIN, "--", core, see], text=True
        ).splitlines()
        for name in paths:
            dest = root / name
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(subprocess.check_output(["git", "-C", upstream, "show", f"{PIN}:{name}"]))
        library = root / "libchess_core.rlib"
        subprocess.run([args.rustc, "--edition=2024", "-O", "--crate-name", "chess_core",
                        "--crate-type", "rlib", root / core / "lib.rs", "-o", library], check=True)
        driver = Path(__file__).with_name("oracle.rs").resolve()
        wrapper = root / "main.rs"
        wrapper.write_text(f"#[path = {json.dumps(see)}] mod see;\n"
                           f"#[path = {json.dumps(str(driver))}] mod driver;\n"
                           "fn main() { driver::run(); }\n")
        oracle = root / "oracle"
        subprocess.run([args.rustc, "--edition=2024", "-O", "--extern",
                        f"chess_core={library}", wrapper, "-o", oracle], check=True)
        cases = subprocess.check_output([binary, "--cases"])
        with subprocess.Popen([oracle], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as rust:
            rust.stdin.write(cases)
            rust.stdin.close()
            # Score vectors stay in the pipe and never need a retained corpus.
            subprocess.run([binary, "--verify"], stdin=rust.stdout, check=True)
            rust.stdout.close()
            if rust.wait() != 0:
                raise RuntimeError("Rust SEE oracle failed")


if __name__ == "__main__":
    main()
