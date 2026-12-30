"""Das Beispiel laeuft mit einem selbstgebauten Modul durch"""
import subprocess
import sys
from pathlib import Path

from test_runtime import busy, module

ROOT = Path(__file__).parent.parent


def test_export_writes_a_page(tmp_path):
    p = module(tmp_path, busy())
    r = subprocess.run([sys.executable, str(ROOT / "examples/export.py"), str(p), "-o", str(tmp_path / "e"), "--seconds", "1"], capture_output=True, text=True, timeout=100)
    assert r.returncode == 0, r.stdout + r.stderr
    page = (tmp_path / "e/index.html").read_text()
    assert "TESTMODUL" in page and 'src="laufend/bild.png"' in page and 'src="mitschnitt/kanal-welle.wav"' in page
    assert len(list((tmp_path / "e/mitschnitt").glob("*.wav"))) == 7
