import os
import time

import pytest

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
pytest.importorskip("PySide6")
from PySide6.QtCore import QSettings
from PySide6.QtWidgets import QApplication

from gbadecomp import gui
from test_runtime import busy, module


@pytest.fixture
def window(tmp_path):
    app = QApplication.instance() or QApplication([])
    s = QSettings(str(tmp_path / "gui.ini"), QSettings.Format.IniFormat)
    s.setValue("root", str(tmp_path / "projekt"))
    w = gui.Window(s)
    yield w
    if w.process:
        w.cancel()
        wait(w, 10)
    w.deleteLater()
    app.processEvents()


def wait(w, seconds=60):
    end = time.monotonic() + seconds
    while w.process and time.monotonic() < end:
        QApplication.processEvents()
        time.sleep(0.01)
    assert not w.process, w.log.toPlainText()


def test_options():
    assert gui.Options().args() == []
    assert gui.Options(4, 8, True, True, True).args() == ["--hd", "4", "--aa", "8", "--blend", "--lcd", "--raster"]


def test_list_keeps_games(window, tmp_path):
    files = [tmp_path / n for n in ("Zwei (Europe).gba", "Eins.zip", "liesmich.pdf")]
    for f in files:
        f.write_bytes(b"x")
    window.add(files)
    assert [window.games.item(i).text() for i in range(window.games.count())] == ["Eins", "Zwei_(Europe)"]
    assert "liesmich.pdf" in window.log.toPlainText()
    window.games.setCurrentRow(1)
    assert window.game.rom.name == "Zwei (Europe).gba"
    assert not window.play_button.isEnabled() and window.learn_button.isEnabled()
    window.remove_game()
    assert window.games.count() == 1 and (tmp_path / "projekt" / "Zwei_(Europe)").is_dir()


def test_job_log_and_result(window, tmp_path):
    p = module(tmp_path, busy())
    window.add([p])
    window.analyse("asm")
    assert not window.asm_button.isEnabled() and window.cancel_button.isEnabled()
    wait(window)
    assert "fertig" in window.status.text(), window.log.toPlainText()
    assert "swi 0x5" in (window.game.folder / "zerlegt/spiel.asm").read_text()
    window.learn_alone()
    wait(window)
    assert window.play_button.isEnabled() and window.bundle_button.isEnabled(), window.log.toPlainText()
    assert window.game.play(gui.Options(hd=2))[-2:] == ["--hd", "2"]


def test_cancel_and_failure(window):
    import sys
    window.run([[sys.executable, "-c", "import time; print('los', flush=True); time.sleep(60)"]], "Warten")
    end = time.monotonic() + 20
    while "los" not in window.log.toPlainText() and time.monotonic() < end:
        QApplication.processEvents()
    window.cancel()
    wait(window, 10)
    assert "abgebrochen" in window.status.text()
    window.run([["/gibt/es/nicht"], ["/auch/nicht"]], "Fehler")
    wait(window, 10)
    assert "fehlgeschlagen" in window.status.text() and not window.queue
