import os
import subprocess
import sys
import time
import zipfile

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
    assert gui.Options(4, 8, True, True, True, 5).args() == ["--hd", "4", "--aa", "8", "--blend", "--lcd", "--raster", "--autofire", "5"]


def test_bundle_for_a_device_leaves_out_the_expensive_options(tmp_path):
    g = gui.Game(tmp_path / "a.gba", tmp_path)
    assert g.bundle(tmp_path / "x", gui.Options(4, 8, lcd=True), target="pi")[-4:] == ["--target", "pi", "--optionen", "--lcd"]


def test_list_keeps_modules(window, tmp_path):
    good = module(tmp_path, busy(), "Zwei (Europe).gba")
    bad = tmp_path / "Eins.gba"
    bad.write_bytes(b"x")
    window.add_modules([good, bad, tmp_path / "liesmich.pdf"])
    assert [window.list.item(i).text() for i in range(window.list.count())] == ["Zwei (Europe)", "Eins"]
    assert "liesmich.pdf" in window.log.toPlainText()
    assert window.content.topLevelItem(0).text(1) == "TESTMODUL"
    assert not window.play_button.isEnabled() and window.learn_button.isEnabled()
    window.list.setCurrentRow(1)
    assert "Nicht lesbar" in window.game_info.text() and not window.learn_button.isEnabled()
    window.remove_module()
    again = gui.Window(window.settings)                              # die Liste bleibt fuers naechste Mal
    assert again.modules() == [good]
    again.deleteLater()


def test_single_module_survives_restart(window, tmp_path):
    p = module(tmp_path, busy())
    window.add_modules([p])
    window.settings.sync()
    text = "import sys; from PySide6.QtCore import QSettings; from PySide6.QtWidgets import QApplication; from gbadecomp import gui; " \
           "a = QApplication([]); print(gui.Window(QSettings(sys.argv[1], QSettings.Format.IniFormat)).modules())"
    r = subprocess.run([sys.executable, "-c", text, window.settings.fileName()], capture_output=True, text=True, timeout=60)
    assert str(p) in r.stdout, r.stderr


def test_job_log_and_result(window, tmp_path):
    window.add_modules([module(tmp_path, busy())])
    window.analyse("disasm")
    assert not window.analysis_buttons["disasm"].isEnabled() and window.cancel_button.isEnabled()
    wait(window)
    assert "Assembler fertig: 1 Dateien" in window.status.text(), window.log.toPlainText()
    assert "swi 0x5" in (window.game.folder / "zerlegt/asm/spiel.asm").read_text()
    window.seconds.setValue(10)
    window.learn_alone()
    wait(window)
    assert window.play_button.isEnabled() and window.bundle_button.isEnabled(), window.log.toPlainText()
    assert window.game.play(gui.Options(hd=2))[-2:] == ["--hd", "2"]


@pytest.mark.parametrize("name", ["p.gba", "Mario & Luigi - Saga (Europe) (En,Fr,De).gba", "Aussen (USA).zip"])
def test_translate_without_learning(window, tmp_path, name):
    p = module(tmp_path, busy(), "Innen (Europe).gba" if name.endswith(".zip") else name)
    if name.endswith(".zip"):                                        # das Programm heisst nach dem Modul im Archiv
        with zipfile.ZipFile(tmp_path / name, "w") as z:
            z.write(p, p.name)
        p = tmp_path / name
    window.add_modules([p])
    assert "Noch nicht übersetzt" in window.learn_state.text() and window.translate_button.isEnabled()
    window.translate()
    assert not window.translate_button.isEnabled()
    wait(window)
    assert "<b>Übersetzt</b>" in window.learn_state.text() and window.play_button.isEnabled(), window.log.toPlainText()
    assert window.game.runs == 0 and "Uebersetzung fertig" in window.log.toPlainText()
    learn = window.game.folder / "learn" / "000.txt"                 # Lauf, nach dem abgebrochen wurde
    learn.write_text("08000000 0\n")
    later = window.game.exe.stat().st_mtime + 5
    os.utime(learn, (later, later))
    window.refresh()
    assert "noch nicht übersetzt" in window.learn_state.text()


def test_cancel_and_failure(window):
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


def test_counter_and_recording_are_optional():
    assert gui.Options(fps=2, record=True).args() == ["--fps", "2", "--rec"]
    assert not {"--fps", "--rec"} & set(gui.Options().args())
