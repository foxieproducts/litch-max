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


if __name__ == "__main__":
    unittest.main()
