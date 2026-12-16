"""Exercise CLI JSON output against a local catalogue without running the editor."""
import io
import json
from contextlib import redirect_stdout
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from arianectl import main
from catalogue_fixture import make_catalogue
from service import ArianeService


class CliTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)

    def cli(self, *args, status=0):
        output = io.StringIO()
        with redirect_stdout(output):
            code = main(["--state-dir", str(self.root), *args])
        self.assertEqual(code, status, output.getvalue())
        return json.loads(output.getvalue())

    def test_bad_patch_shapes_report_json_before_engine_access(self):
        path = self.root / "proposal.json"
        for command in ("patch", "resolve-patch"):
            for data in ({}, None, [], {"operations": {}}, [42], [{}]):
                with self.subTest(command=command, data=data):
                    path.write_text(json.dumps(data))
                    result = self.cli(command, str(path), status=1)
                    self.assertFalse(result["ok"])
                    self.assertIn("operations", result["error"])

    def test_missing_call_parameters_report_json(self):
        for method in ("assets.search", "assets.inspect"):
            result = self.cli("call", method, status=1)
            self.assertFalse(result["ok"])
            self.assertIn(method, result["error"])

    def test_partial_circle_never_broadens_to_the_entire_scene(self):
        with patch.object(ArianeService, "engine", return_value={"items": []}) as engine:
            result = self.cli("list-page", "--x", "0", status=1)
            self.assertIn("x, y and radius", result["error"])
            engine.assert_not_called()
            self.cli("list-page", "--x", "0", "--y", "0", "--radius", "5")
            engine.assert_called_once_with("list_page", [0, 64, 0, 0, 5])

    def test_defined_only_respects_lod_filter(self):
        database = make_catalogue(self.root, [{"id": 777, "name": "lod_fixture", "category": "lod"}])
        args = ["--db", str(database), "assets", "search", "--category", "lod", "--defined-only"]
        with patch.object(ArianeService, "probe_asset", return_value={"defined": True}) as probe:
            self.assertEqual(self.cli(*args)["assets"], [])
            probe.assert_not_called()
            assets = self.cli(*args, "--include-lod")["assets"]
            self.assertEqual([a["id"] for a in assets], [777])
            self.assertTrue(assets[0]["runtime"]["defined"])
