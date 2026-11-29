import contextlib
import io
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import check_s3_search_stack as stack


class SearchStackTest(unittest.TestCase):
    def frames(self, alpha_bytes):
        function = stack.SEARCH
        lines = [f"42000000 <{function}AlphaBeta(int)>:", f"42000000: 004136 entry a1, {alpha_bytes}",
                 f"42001000 <{function}Quiescence(int)>:", "42001000: 004136 entry a1, 144"]
        return stack.frame_sizes(lines, engine_only=True)

    def test_frame_above_production_charge_fails(self):
        limits = stack.source_limits(stack.SOURCE.read_text())
        charge = limits["ALPHA_BETA_BYTES"]
        with contextlib.redirect_stdout(io.StringIO()):
            stack.verify(self.frames(charge), limits, True, 8192)
            with self.assertRaisesRegex(ValueError, "AlphaBeta uses .* above"):
                stack.verify(self.frames(charge + 16), limits, True, 8192)

    def test_xtensa_dollar_clone_keeps_stack_and_duplicate_checks(self):
        raw = "_ZN9litch_max13classic_chess9rust_port12_GLOBAL__N_16Search9AlphaBetaEi$isra$0"
        clones = {raw: stack.SEARCH + "AlphaBeta(int)"}
        body = [f"00000000 <{raw}>:", "0: entry a1, 256",
                f"00000010 <{stack.SEARCH}Quiescence(int)>:", "10: entry a1, 144"]
        self.assertEqual(stack.frame_sizes(body, True, clones)["AlphaBeta"], 256)
        with self.assertRaisesRegex(ValueError, "multiple bodies for AlphaBeta"):
            stack.frame_sizes(body + [f"00000020 <{clones[raw]}>:"], True, clones)
        with self.assertRaisesRegex(ValueError, "additional stack-pointer"):
            stack.frame_sizes(body[:2] + ["4: addi a1, a1, -32"] + body[2:], True, clones)


if __name__ == "__main__":
    unittest.main()
