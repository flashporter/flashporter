"""plays.py replay --azahar calls port.py cmd_azahar with a Namespace of its own: it must hold every option cmd_azahar
reads (2026-12-11: port.py's --cxi was not in it, and `replay N --azahar` stopped with AttributeError)"""
import ast
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parent.parent


def function(path, name):
    tree = ast.parse(path.read_text(encoding="utf-8"))
    return next(n for n in ast.walk(tree) if isinstance(n, ast.FunctionDef) and n.name == name)


class PlaysAzahar(unittest.TestCase):
    def test_namespace_has_every_option(self):
        read = {n.attr for n in ast.walk(function(TOOLS / "port.py", "cmd_azahar"))
                if isinstance(n, ast.Attribute) and isinstance(n.value, ast.Name) and n.value.id == "a"}
        given = set()
        for n in ast.walk(function(TOOLS / "plays.py", "run_azahar")):
            if isinstance(n, ast.Call) and isinstance(n.func, ast.Attribute) and n.func.attr == "Namespace":
                given |= {k.arg for k in n.keywords}
        self.assertTrue(read, "cmd_azahar reads no option: the test reads the wrong function")
        self.assertEqual(set(), read - given, "plays.py run_azahar does not give these options to cmd_azahar")


if __name__ == "__main__":
    unittest.main()
