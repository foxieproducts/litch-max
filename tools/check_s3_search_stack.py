#!/usr/bin/env python3
"""Check the Rust-port recursion charges against an Xtensa windowed-ABI build."""
import argparse
from pathlib import Path
import re
import subprocess
import sys


ENGINE = "litch_max::classic_chess::"
RUST = ENGINE + "rust_port::"
SEARCH = RUST + "(anonymous namespace)::Search::"
RECURSIVE = {"AlphaBeta": "ALPHA_BETA_BYTES", "Quiescence": "QUIESCENCE_BYTES",
             "NullProbe": "NULL_HELPER_BYTES"}
OUTER = {
    "TaskEntry": "modules::AsyncThinkWorker::TaskEntry(",
    "WorkerRun": "modules::AsyncThinkWorker::Run(",
    "PollThinkProgress": "modules::LitchMaxEngine::PollThinkProgress(",
    "PollClassicThinkProgress": "modules::LitchMaxEngine::PollClassicThinkProgress(",
    "WorkspaceRun": ENGINE + "SearchWorkspace::Run(",
    "RustRun": RUST + "Run(",
    "Iterate": SEARCH + "Iterate(",
}
SYMBOL = re.compile(r"^[\da-fA-F]+ <(.+)>:$")
ENTRY = re.compile(r"\bentry\s+a1,\s*(0x[\da-fA-F]+|\d+)\b")
STACK_WRITE = re.compile(r"\b(?:addi|addmi|add|sub|mov|movsp|movi|l32i)(?:\.n)?\s+a1,")
SOURCE = Path(__file__).resolve().parents[1] / "src" / "classic_chess_rust_search.cpp"


def source_limits(source):
    names = [*RECURSIVE.values(), "RECURSION_BYTES"]
    limits = {}
    for name in names:
        matches = re.findall(r"constexpr unsigned " + name + r"\s*=\s*(\d+)U?;", source)
        if len(matches) != 1:
            raise ValueError(f"expected one numeric production value for {name}")
        limits[name] = int(matches[0])
    return limits


def clone_names(objdump, elf):
    # Xtensa GCC 15 appends $isra$0 to an Itanium name. objdump -C leaves
    # the entire symbol mangled; demangle its original name with the same tools.
    table = subprocess.check_output([objdump, "-t", str(elf)], text=True)
    symbols = sorted({fields[-1] for line in table.splitlines() if "$" in line
                      and (fields := line.split()) and fields[-1].startswith("_Z")
                      and "$" in fields[-1]})
    if not symbols:
        return {}
    filt = str(objdump).removesuffix("objdump") + "c++filt"
    originals = [symbol.split("$", 1)[0] for symbol in symbols]
    decoded = subprocess.check_output([filt], input="\n".join(originals) + "\n",
                                      text=True).splitlines()
    if len(decoded) != len(symbols):
        raise ValueError("incomplete Xtensa symbol demangling")
    return dict(zip(symbols, decoded))


def frame_sizes(lines, engine_only, clones=None):
    wanted = {name: SEARCH + name + "(" for name in RECURSIVE}
    if not engine_only:
        wanted.update(OUTER)
    frames = {}
    current = None
    for line in lines:
        symbol = SYMBOL.match(line)
        if symbol:
            name = clones.get(symbol[1], symbol[1]) if clones else symbol[1]
            current = None if "::{lambda" in name else next(
                (key for key, prefix in wanted.items() if name.startswith(prefix)), None)
            if current:
                if current in frames:
                    raise ValueError(f"multiple bodies for {current}; inspect compiler outlining")
                frames[current] = None
        elif current:
            entry = ENTRY.search(line)
            if entry:
                if frames[current] is not None:
                    raise ValueError(f"multiple stack entries in {current}")
                frames[current] = int(entry[1], 0)
            elif STACK_WRITE.search(line):
                raise ValueError(f"additional stack-pointer adjustment in {current}: {line.strip()}")
    for name in wanted:
        if name not in frames and name in {"NullProbe", "Iterate"}:
            continue  # The qualified compiler inlines these helpers.
        if frames.get(name) is None:
            raise ValueError(f"missing windowed-ABI frame for {name}; inspect the unstripped build")
    return frames


def verify(frames, limits, engine_only, stack_bytes):
    for name, charge in RECURSIVE.items():
        size = frames.get(name, 0)
        if size > limits[charge]:
            raise ValueError(f"{name} uses {size} bytes, above its {limits[charge]}-byte charge")
        if name in frames:
            print(f"{name} uses {size} bytes of its {limits[charge]}-byte charge.")
        else:
            print(f"{name} has no separate frame. The caller still reserves {limits[charge]} bytes.")
    if not engine_only:
        outer = sum(frames.get(name, 0) for name in OUTER)
        remainder = stack_bytes - outer - limits["RECURSION_BYTES"]
        print(f"Firmware caller frames use {outer} bytes. The recursion budget is {limits['RECURSION_BYTES']} bytes.")
        print(f"{remainder} bytes remain for helper calls, callbacks, RTOS context and margin.")
        if remainder <= 0:
            raise ValueError("worker stack is exhausted before helper calls")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path, help="unstripped S3 firmware ELF or engine object")
    parser.add_argument("--objdump", default="xtensa-esp32s3-elf-objdump")
    parser.add_argument("--engine-only", action="store_true", help="check only the recursive engine frames")
    parser.add_argument("--worker-stack", type=int, default=8192, help="allocated task stack in bytes")
    args = parser.parse_args()
    try:
        limits = source_limits(SOURCE.read_text())
        clones = clone_names(args.objdump, args.elf)
        with subprocess.Popen([args.objdump, "-d", "-C", str(args.elf)], stdout=subprocess.PIPE,
                              text=True) as process:
            frames = frame_sizes(process.stdout, args.engine_only, clones)
            if process.wait():
                raise ValueError("Xtensa disassembly failed")
        verify(frames, limits, args.engine_only, args.worker_stack)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(f"S3 stack check failed: {error}")


if __name__ == "__main__":
    main()
