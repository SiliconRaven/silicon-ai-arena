"""Cross-game counts and CLI boundaries, without launching matches."""
import contextlib
import io
import unittest
from unittest.mock import patch

from arena import verify_results


class ResultsTest(unittest.TestCase):
    def test_all_ledgers_and_deduplication(self):
        with contextlib.redirect_stdout(io.StringIO()) as output:
            verify_results.main([])
        text = output.getvalue()
        self.assertIn('去重后计入排名 335,728 局', text)
        self.assertIn('另核对 Helium 增补 44,736 局、Claude Opus 5.6 增补 29,016 局，不计入正式排名', text)
        self.assertIn('共用 10,752 局', text)

    def test_selected_game_does_not_load_other_ledgers(self):
        with patch.object(verify_results, 'import_module') as loader:
            loader.return_value.verify.return_value = {'总计': 360}
            with contextlib.redirect_stdout(io.StringIO()) as output:
                verify_results.main(['escort'])
            loader.assert_called_once_with('arena.ledger_escort')
            self.assertIn('计入排名 360 局', output.getvalue())
            self.assertNotIn('Helium', output.getvalue())

    def test_partial_ledger_fails(self):
        with patch.object(verify_results, 'import_module') as loader:
            loader.return_value.verify.return_value = {'总计': 359}
            with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as exc:
                verify_results.main(['escort'])
            self.assertEqual(exc.exception.code, 1)
