"""split_ppu.py keeps every function, in order, and can run twice."""
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from split_ppu import START, split

HEAD = '#include "ppu_recomp.h"\nstatic inline int helper(int a)\n{\n    return a;\n}\n\n'


def function(i):
    return "void func_%08X(ppu_context* ctx) {\n    ctx->gpr[3] = %d;\n%s}\n\n" % (i, i, "    ;\n" * (i % 7))


def bodies(folder):
    out = []
    for path in sorted(folder.glob("ppu_recomp_*.cpp")):
        head, *rest = START.split(path.read_text())
        assert head == HEAD
        out += [r.strip() for r in rest]
    return out


class SplitTest(unittest.TestCase):
    def test_split(self):
        with tempfile.TemporaryDirectory() as name:
            folder = Path(name)
            (folder / "ppu_recomp_000.cpp").write_text(HEAD + "".join(map(function, range(90))))
            (folder / "ppu_recomp_001.cpp").write_text(HEAD + "".join(map(function, range(90, 100))) +
                                                       "const int table[] = { 1 };\n")
            before = bodies(folder)
            for parts in (10, 10, 3):
                split(folder, parts)
                self.assertEqual(len(list(folder.glob("*.cpp"))), parts)
                self.assertEqual(bodies(folder), before)

    def test_different_heads_are_refused(self):
        with tempfile.TemporaryDirectory() as name:
            folder = Path(name)
            (folder / "ppu_recomp_000.cpp").write_text(HEAD + function(1))
            (folder / "ppu_recomp_001.cpp").write_text("int other;\n" + function(2))
            with self.assertRaises(SystemExit):
                split(folder, 2)


if __name__ == "__main__":
    unittest.main()
