"""Grafische Oberflaeche (PySide6). Jede Arbeit laeuft als eigener gbadecomp-Prozess, abbrechbar und mit Protokoll."""
from __future__ import annotations

import os
import re
import shlex
import signal
import sys
import time
from dataclasses import dataclass
from pathlib import Path

try:
    from PySide6.QtCore import QLibraryInfo, QLocale, QProcess, QProcessEnvironment, QSettings, Qt, QTimer, QTranslator, QUrl
    from PySide6.QtGui import QDesktopServices, QFontDatabase, QPixmap, QTextCursor
    from PySide6.QtWidgets import (
        QApplication, QCheckBox, QComboBox, QFileDialog, QFileSystemModel, QGroupBox, QHBoxLayout, QLabel, QLineEdit, QListWidget, QListWidgetItem, QMainWindow,
        QMessageBox, QPlainTextEdit, QProgressBar, QPushButton, QScrollArea, QSpinBox, QSplitter, QStackedWidget, QTabWidget, QTreeView, QVBoxLayout, QWidget)
except ImportError as e:
    raise ImportError("Die Oberflaeche braucht PySide6: pip install -e '.[gui]'") from e

ENDINGS = (".gba", ".agb", ".zip")
FILTER = "GBA-Spiele (" + " ".join(f"*{e} *{e.upper()}" for e in ENDINGS) + ");;Alle Dateien (*)"
IMAGES = {".png", ".gif", ".jpg", ".jpeg", ".bmp"}
TEXTS = {".txt", ".asm", ".c", ".h", ".s", ".md", ".html", ".json"}
TEXT_LIMIT = 1_000_000


# -- Befehle (ohne Fenster pruefbar) -----------------------------------------
def gbadecomp(*args) -> list[str]:
    # -P: der Arbeitsordner darf keine Module unterschieben; der Paketordner kommt ueber PYTHONPATH
    return [sys.executable, "-u", "-P", "-m", "gbadecomp", *map(str, args)]


def folder_name(name: str) -> str:
    return re.sub(r"[^\w.()+-]+", "_", name).strip("._") or "spiel"


@dataclass
class Options:
    hd: int = 1
    aa: int = 0
    blend: bool = False
    lcd: bool = False
    raster: bool = False

    def args(self) -> list[str]:
        return [*(["--hd", str(self.hd)] if self.hd > 1 else []), *(["--aa", str(self.aa)] if self.aa else []),
                *(f"--{n}" for n in ("blend", "lcd", "raster") if getattr(self, n))]


@dataclass
class Game:
    """Ordner eines Spiels unter dem Projektordner; modul.txt nennt die Datei. Liefert die Befehlszeilen."""
    folder: Path

    @property
    def rom(self) -> Path:
        return Path((self.folder / "modul.txt").read_text(encoding="utf-8").strip())

    @rom.setter
    def rom(self, file: Path) -> None:
        self.folder.mkdir(parents=True, exist_ok=True)
        (self.folder / "modul.txt").write_text(f"{file.resolve()}\n", encoding="utf-8")

    @property
    def exe(self) -> Path:
        """Wie `port` es genannt hat: das Programm liegt neben dem Modul gleichen Namens"""
        return next((p.with_suffix("") for p in sorted(self.folder.glob("*.gba")) if p.with_suffix("").is_file()), self.folder / "fehlt")

    @property
    def runs(self) -> int:
        return len(list((self.folder / "learn").glob("*.txt")))

    @property
    def pack(self) -> Path:
        return self.folder / "grafikpaket" / "pack.bin"

    @property
    def dump(self) -> Path:
        return self.folder / "grafikpaket" / "mitschrift.bin"

    def learn_playing(self) -> list[str]:
        return gbadecomp("port", self.rom, "-o", self.folder, "--play")

    def learn_alone(self, seconds: int) -> list[str]:
        return gbadecomp("port", self.rom, "-o", self.folder, "--frames", seconds * 60)

    def play(self, options: Options, pack: bool = False, dump: bool = False) -> list[str]:
        from . import port
        game = self.exe.with_name(self.exe.name + ".gba")
        profile = port.profile_for(game.read_bytes())
        return [str(self.exe), str(game), *(["--profile", str(profile)] if profile else []), *(["--pack", str(self.pack)] if pack else []),
                *options.args(), *(["--dump-gfx", str(self.dump)] if dump else [])]

    def bundle(self, out: Path, options: Options, pack: bool = False) -> list[str]:
        return gbadecomp("bundle", self.rom, "--learned", self.folder, "-o", out, *(["--pack", self.pack] if pack else []), *(["--optionen", *options.args()] if options.args() else []))

    def sound(self) -> list[str]:
        return gbadecomp("sound", self.rom, "-o", self.folder / "klang")

    def record(self, seconds: int, stems: bool) -> list[str]:
        return gbadecomp("record", self.rom, "-o", self.folder / "klang" / "mitschnitt.wav", "--frames", seconds * 60, *(["--stems"] if stems else []))

    def analyse(self, what: str, seconds: int = 30) -> list[str]:
        out = self.folder / "zerlegt"
        learned = ["--learned", self.folder] if self.runs else []
        if what == "grafik":
            return gbadecomp("gfx", self.rom, "-o", out / "grafik")
        if what == "speicher":
            return gbadecomp("snapshot", self.rom, "-o", out / "laufend", "--frames", seconds * 60)
        if what == "asm":
            return gbadecomp("disasm", self.rom, "-o", out / "spiel.asm", *learned)
        return gbadecomp("decompile", self.rom, "-o", out / "pseudo.c", *learned)


def games_in(root: Path) -> list[Game]:
    return [Game(p.parent) for p in sorted(root.glob("*/modul.txt"), key=lambda p: p.parent.name.lower())]


def add_files(root: Path, files: list[Path]) -> list[Game]:
    """Legt fuer jedes Modul einen Ordner an"""
    out = []
    for f in sorted(files, key=lambda f: f.name.lower()):
        g = Game(root / folder_name(f.stem))
        g.rom = f
        out.append(g)
    return out


# -- Fenster -----------------------------------------------------------------
def button(text: str, slot, tip: str = "") -> QPushButton:
    b = QPushButton(text)
    b.clicked.connect(lambda: slot())
    b.setToolTip(tip)
    return b


def row(*widgets, stretch: bool = True) -> QHBoxLayout:
    lay = QHBoxLayout()
    for w in widgets:
        lay.addWidget(w)
    if stretch:
        lay.addStretch(1)
    return lay


def hint(text: str = "") -> QLabel:
    lab = QLabel(text)
    lab.setWordWrap(True)
    lab.setTextInteractionFlags(Qt.TextInteractionFlag.TextSelectableByMouse)
    return lab


def group(title: str, *parts) -> QGroupBox:
    box = QGroupBox(title)
    lay = QVBoxLayout(box)
    for p in parts:
        lay.addWidget(p) if isinstance(p, QWidget) else lay.addLayout(p)
    return box


class Preview(QStackedWidget):
    """Zeigt eine Ergebnisdatei: Bild, Text oder Klang."""

    def __init__(self):
        super().__init__()
        self.path: Path | None = None
        self.player = None
        self.empty = hint("Links eine Datei auswählen.")
        self.empty.setAlignment(Qt.AlignmentFlag.AlignCenter)
        self.image = QLabel(alignment=Qt.AlignmentFlag.AlignCenter)
        area = QScrollArea()
        area.setWidgetResizable(True)
        area.setWidget(self.image)
        self.text = QPlainTextEdit(readOnly=True, lineWrapMode=QPlainTextEdit.LineWrapMode.NoWrap)
        self.text.setFont(QFontDatabase.systemFont(QFontDatabase.SystemFont.FixedFont))
        for w in (self.empty, area, self.text):
            self.addWidget(w)

    def message(self, text: str) -> None:
        self.empty.setText(text)
        self.setCurrentIndex(0)

    def show_file(self, path: Path) -> None:
        self.path = path
        if self.player:
            self.player.stop()
        kind = path.suffix.lower()
        if not path.is_file():
            self.message("Links eine Datei auswählen.")
        elif kind in IMAGES:
            pix = QPixmap(str(path))
            if pix.isNull():
                self.message(f"{path.name} ist nicht lesbar.")
                return
            zoom = max(1, min(4, 640 // max(1, pix.width()), 512 // max(1, pix.height())))
            self.image.setPixmap(pix.scaled(pix.size() * zoom))
            self.setCurrentIndex(1)
        elif kind in TEXTS:
            with path.open("rb") as f:
                data = f.read(TEXT_LIMIT + 1)
            more = "\n\n[gekürzt, „Extern öffnen“ zeigt alles]" if len(data) > TEXT_LIMIT else ""
            self.text.setPlainText(data[:TEXT_LIMIT].decode("utf-8", "replace") + more)
            self.setCurrentIndex(2)
        elif kind == ".wav" and self.play(path):
            self.message(f"{path.name} wird abgespielt.")
        else:
            self.message(f"{path.name}\n{path.stat().st_size} Bytes, keine Vorschau")

    def play(self, path: Path) -> bool:
        if not self.player:
            try:
                from PySide6.QtMultimedia import QAudioOutput, QMediaPlayer
            except ImportError:
                return False
            self.player = QMediaPlayer(self)
            self.output = QAudioOutput(self)
            self.player.setAudioOutput(self.output)
        self.player.setSource(QUrl.fromLocalFile(str(path)))
        self.player.play()
        return True


class Window(QMainWindow):
    def __init__(self, settings: QSettings | None = None):
        super().__init__()
        self.settings = settings or QSettings("gbadecomp", "gbadecomp")
        self.process: QProcess | None = None
        self.queue: list[list[str]] = []
        self.done, self.cancelled, self.title, self.started = None, False, "", 0.0
        self.timer = QTimer(self, interval=500)
        self.timer.timeout.connect(self._tick)
        self.setWindowTitle("gbadecomp")
        self.setAcceptDrops(True)
        self.work: list[QWidget] = []                 # nur bedienbar, wenn nichts laeuft
        self.pages = QTabWidget()
        for title, page in (("Spielen und übersetzen", self._game_page()), ("Klänge", self._sound_page()), ("Grafikpaket", self._pack_page()), ("Zerlegen", self._analysis_page())):
            self.pages.addTab(page, title)
        top = QSplitter(Qt.Orientation.Horizontal)
        top.addWidget(self._list_panel())
        top.addWidget(self.pages)
        top.setStretchFactor(1, 1)
        top.setSizes([280, 760])
        both = QSplitter(Qt.Orientation.Vertical)
        both.addWidget(top)
        both.addWidget(self._log_panel())
        both.setStretchFactor(0, 1)
        both.setSizes([560, 200])
        self.setCentralWidget(both)
        self.resize(1080, 800)
        if geometry := self.settings.value("geometry"):
            self.restoreGeometry(geometry)
        self.reload()

    def _button(self, text: str, slot, tip: str = "") -> QPushButton:
        b = button(text, slot, tip)
        self.work.append(b)
        return b

    def _list_panel(self) -> QWidget:
        self.games = QListWidget()
        self.games.setAccessibleName("Spieleliste")
        self.games.currentItemChanged.connect(lambda *_: self.refresh())
        self.games.itemDoubleClicked.connect(lambda *_: self.play())
        self.add_button = self._button("Hinzufügen …", self.choose_files, "Module als .gba oder .zip; auch ins Fenster ziehen")
        self.remove_button = self._button("Aus Liste nehmen", self.remove_game, "Ordner und Ergebnisse bleiben liegen")
        self.root_edit = QLineEdit(self.settings.value("root") or str(Path.home() / "gbadecomp"))
        self.root_edit.setAccessibleName("Projektordner")
        self.root_edit.editingFinished.connect(self.reload)
        w = QWidget()
        lay = QVBoxLayout(w)
        lay.addWidget(QLabel("Spiele"))
        lay.addWidget(self.games, 1)
        lay.addLayout(row(self.add_button, self.remove_button))
        lay.addWidget(QLabel("Projektordner"))
        lay.addLayout(row(self.root_edit, button("…", self.choose_root), stretch=False))
        return w

    def _game_page(self) -> QWidget:
        self.state = hint()
        self.hd = QComboBox()
        for n in (1, 2, 3, 4, 6, 8):
            self.hd.addItem("Original" if n == 1 else f"{n}fach", n)
        self.aa = QComboBox()
        for n in (0, 2, 4, 8, 16):
            self.aa.addItem("aus" if not n else f"{n}x", n)
        self.blend, self.lcd, self.raster, self.use_pack = (QCheckBox(t) for t in ("Farbverläufe glätten", "Blasse LCD-Farben", "Bildpunktraster", "Grafikpaket"))
        self.seconds = QSpinBox(minimum=5, maximum=3600, value=60, suffix=" s")
        self.play_button = self._button("Starten", self.play)
        self.learn_button = self._button("Spielen und lernen", self.learn_playing, "Alles, was dabei läuft, wird danach nach C übersetzt")
        self.alone_button = self._button("Ohne Fenster lernen", self.learn_alone)
        self.bundle_button = self._button("Programmdatei bauen …", self.bundle)
        self.folder_button = button("Ordner öffnen", lambda: self.game and self.open_path(self.game.folder))
        w = QWidget()
        lay = QVBoxLayout(w)
        lay.addWidget(self.state)
        lay.addWidget(group("Übersetzen", hint("Je mehr vom Spiel beim Lernen zu sehen war, desto mehr ist übersetzt; den Rest rechnet der eingebaute Interpreter. "
                                              "Zum Beenden das Spielfenster schließen, nicht „Abbrechen“ drücken."),
                            row(self.learn_button, self.alone_button, self.seconds)))
        lay.addWidget(group("Spielen", row(QLabel("Auflösung"), self.hd, QLabel("Kanten glätten"), self.aa),
                            row(self.blend, self.lcd, self.raster, self.use_pack),
                            hint("Tasten: Pfeile, X = A, Y oder Z = B, A und S = L und R, Enter = Start, Rücktaste = Select, F12 = Einstellungen. Was dort geändert wurde, geht dieser Auswahl vor."), row(self.play_button)))
        lay.addWidget(group("Einzelne Programmdatei", hint("Eine einzelne Programmdatei mit dem Spiel darin. Nur für den eigenen Gebrauch."), row(self.bundle_button, self.folder_button)))
        lay.addStretch(1)
        return w

    def _files_view(self) -> tuple[QTreeView, QFileSystemModel, Preview, QSplitter]:
        model = QFileSystemModel(self)
        view = QTreeView()
        view.setModel(model)
        for i in (1, 2, 3):
            view.hideColumn(i)
        view.setHeaderHidden(True)
        preview = Preview()
        view.selectionModel().currentChanged.connect(lambda i, _: preview.show_file(Path(model.filePath(i))))
        view.doubleClicked.connect(lambda i: self.open_path(Path(model.filePath(i))))
        split = QSplitter(Qt.Orientation.Horizontal)
        split.addWidget(view)
        split.addWidget(preview)
        split.setStretchFactor(1, 1)
        split.setSizes([260, 480])
        return view, model, preview, split

    def _sound_page(self) -> QWidget:
        self.sound_seconds = QSpinBox(minimum=10, maximum=3600, value=120, suffix=" s")
        self.stems = QCheckBox("Kanäle einzeln")
        self.sound_button = self._button("Lieder und Samples herausholen", lambda: self.sound(False), "MIDI und WAV; nur bei Spielen mit dem Klangtreiber von Nintendo")
        self.sound_play_button = self._button("Mitschneiden", lambda: self.sound(True), "Das Spiel läuft ohne Fenster, der Ton wird aufgenommen")
        self.sound_view, self.sound_model, self.sound_preview, split = self._files_view()
        w = QWidget()
        lay = QVBoxLayout(w)
        lay.addWidget(hint("Musik als MIDI, Samples und Mitschnitte als WAV. Eine WAV-Datei anklicken spielt sie ab."))
        lay.addLayout(row(self.sound_button, self.sound_play_button, self.sound_seconds, self.stems))
        lay.addWidget(split, 1)
        return w

    def _pack_page(self) -> QWidget:
        self.pack_state = hint()
        self.dump_button = self._button("1. Spielen und Grafik mitschneiden", self.dump_graphics)
        self.auto_button = self._button("2. Automatisch vergrößern und packen", self.pack_auto)
        self.images_button = self._button("Bilder zum Bearbeiten ablegen", self.pack_images)
        self.build_button = self._button("Bearbeitete Bilder packen", self.pack_build)
        w = QWidget()
        lay = QVBoxLayout(w)
        lay.addWidget(self.pack_state)
        lay.addWidget(group("Automatisch", row(self.dump_button, self.auto_button)))
        lay.addWidget(group("Von Hand", hint("Die Bilder in „hd“ lassen sich mit jedem Malprogramm ändern; Größe und Namen beibehalten."), row(self.images_button, self.build_button)))
        lay.addStretch(1)
        return w

    def _analysis_page(self) -> QWidget:
        self.gfx_button = self._button("Gepackte Grafik", lambda: self.analyse("grafik"))
        self.asm_button = self._button("Assembler", lambda: self.analyse("asm"))
        self.c_button = self._button("Pseudo-C (Ghidra)", lambda: self.analyse("c"))
        self.memory_button = self._button("Laufendes Spiel", lambda: self.analyse("speicher"), "Lässt das Spiel laufen und legt Ebenen, Figuren und Kacheln ab")
        self.analysis_seconds = QSpinBox(minimum=1, maximum=3600, value=30, suffix=" s")
        self.view, self.model, self.preview, split = self._files_view()
        w = QWidget()
        lay = QVBoxLayout(w)
        lay.addLayout(row(self.gfx_button, self.asm_button, self.c_button, self.memory_button, QLabel("nach"), self.analysis_seconds))
        lay.addWidget(split, 1)
        return w

    def _log_panel(self) -> QWidget:
        self.log = QPlainTextEdit(readOnly=True, maximumBlockCount=20000)
        self.log.setFont(QFontDatabase.systemFont(QFontDatabase.SystemFont.FixedFont))
        self.log.setAccessibleName("Protokoll")
        self.status = hint("Bereit")
        self.busy = QProgressBar(maximum=0, textVisible=False)
        self.busy.setMaximumWidth(120)
        self.cancel_button = button("Abbrechen", self.cancel)
        w = QWidget()
        lay = QVBoxLayout(w)
        top = row(self.busy, self.cancel_button, stretch=False)
        top.insertWidget(0, self.status, 1)
        lay.addLayout(top)
        lay.addWidget(self.log, 1)
        return w

    # -- Liste
    @property
    def root(self) -> Path:
        return Path(self.root_edit.text()).expanduser()

    @property
    def game(self) -> Game | None:
        item = self.games.currentItem()
        return item.data(Qt.ItemDataRole.UserRole) if item else None

    def reload(self, select: str = "") -> None:
        self.settings.setValue("root", str(self.root))
        select = select or (self.game.folder.name if self.game else "")
        self.games.clear()
        for g in games_in(self.root):
            item = QListWidgetItem(g.folder.name)
            item.setData(Qt.ItemDataRole.UserRole, g)
            self.games.addItem(item)
            if g.folder.name == select:
                self.games.setCurrentItem(item)
        if self.games.count() and not self.game:
            self.games.setCurrentRow(0)
        self.refresh()

    def choose_files(self) -> None:
        files, _ = QFileDialog.getOpenFileNames(self, "Spiele hinzufügen", self.settings.value("last") or str(Path.home()), FILTER)
        if files:
            self.settings.setValue("last", str(Path(files[0]).parent))
            self.add([Path(f) for f in files])

    def add(self, files: list[Path]) -> None:
        good = [f for f in files if f.is_file() and f.suffix.lower() in ENDINGS]
        for f in files:
            if f not in good:
                self._write(f"{f.name}: kein bekanntes Format\n")
        if good:
            self.reload(add_files(self.root, good)[0].folder.name)

    def remove_game(self) -> None:
        if self.game:
            (self.game.folder / "modul.txt").unlink(missing_ok=True)
            self.reload()

    def choose_root(self) -> None:
        if d := QFileDialog.getExistingDirectory(self, "Projektordner", str(self.root)):
            self.root_edit.setText(d)
            self.reload()

    def dragEnterEvent(self, e) -> None:
        if e.mimeData().hasUrls():
            e.acceptProposedAction()

    def dropEvent(self, e) -> None:
        self.add([Path(u.toLocalFile()) for u in e.mimeData().urls() if u.isLocalFile()])

    def open_path(self, path: Path) -> None:
        if path.exists():
            QDesktopServices.openUrl(QUrl.fromLocalFile(str(path)))

    def refresh(self) -> None:
        g, busy = self.game, self.process is not None
        for b in self.work:
            b.setEnabled(not busy and g is not None)
        self.add_button.setEnabled(not busy)
        self.games.setEnabled(not busy)
        self.busy.setVisible(busy)
        self.cancel_button.setEnabled(busy)
        ready = bool(g and g.exe.is_file())
        for b in (self.play_button, self.dump_button):
            b.setEnabled(not busy and ready)
        self.bundle_button.setEnabled(not busy and ready and g.runs > 0)
        packed = bool(g and g.pack.is_file())
        dumped = bool(g and g.dump.is_file())
        self.use_pack.setEnabled(packed)
        self.auto_button.setEnabled(not busy and dumped)
        self.images_button.setEnabled(not busy and dumped)
        self.build_button.setEnabled(not busy and bool(g) and (g.pack.parent / "hd").is_dir())
        if not g:
            self.state.setText("Noch kein Spiel. Links auf „Hinzufügen …“ klicken oder Dateien ins Fenster ziehen.")
            self.pack_state.setText("")
            return
        self.state.setText(f"<b>{g.folder.name}</b><br>" + ("" if g.rom.is_file() else "Es fehlt: ") + g.rom.name + "<br>"
                           + (f"Übersetzt aus {g.runs} {'Messlauf' if g.runs == 1 else 'Messläufen'}." if ready and g.runs else "Noch nicht übersetzt."))
        self.pack_state.setText("Paket vorhanden; auf der ersten Seite einschalten." if packed else "Mitschrift vorhanden." if dumped else "Noch keine Mitschrift." if ready else "Zuerst übersetzen.")
        for view, model, folder in ((self.sound_view, self.sound_model, g.folder / "klang"), (self.view, self.model, g.folder / "zerlegt")):
            view.setEnabled(folder.is_dir())
            shown = folder if folder.is_dir() else g.folder
            view.setRootIndex(model.setRootPath(str(shown)))

    # -- Aufgaben
    def options(self) -> Options:
        return Options(self.hd.currentData(), self.aa.currentData(), self.blend.isChecked(), self.lcd.isChecked(), self.raster.isChecked())

    def with_pack(self) -> bool:
        return self.use_pack.isEnabled() and self.use_pack.isChecked()

    def play(self) -> None:
        if self.play_button.isEnabled():
            self.run([self.game.play(self.options(), self.with_pack())], "Spiel läuft")

    def learn_playing(self) -> None:
        self.run([self.game.learn_playing()], "Lernen und übersetzen")

    def learn_alone(self) -> None:
        self.run([self.game.learn_alone(self.seconds.value())], "Lernen und übersetzen")

    def bundle(self) -> None:
        out, _ = QFileDialog.getSaveFileName(self, "Programmdatei", str(self.game.folder / f"{self.game.folder.name}-fertig"))
        if out:
            self.run([self.game.bundle(Path(out), self.options(), self.with_pack())], "Programmdatei bauen")

    def sound(self, record: bool) -> None:
        self.run([self.game.record(self.sound_seconds.value(), self.stems.isChecked()) if record else self.game.sound()], "Mitschneiden" if record else "Klänge herausholen")

    def dump_graphics(self) -> None:
        self.game.dump.parent.mkdir(parents=True, exist_ok=True)
        self.run([self.game.play(Options(), dump=True)], "Grafik mitschneiden")

    def pack_auto(self) -> None:
        self.run([gbadecomp("pack", self.game.dump, "--auto", "-o", self.game.pack)], "Grafikpaket bauen")

    def pack_images(self) -> None:
        folder = self.game.pack.parent
        self.run([gbadecomp("pack", self.game.dump, "-o", folder)], "Bilder ablegen", lambda: self.open_path(folder))

    def pack_build(self) -> None:
        self.run([gbadecomp("pack", "--hd", self.game.pack.parent / "hd", "-o", self.game.pack)], "Grafikpaket bauen")

    def analyse(self, what: str) -> None:
        self.run([self.game.analyse(what, self.analysis_seconds.value())], "Zerlegen")

    def run(self, commands: list[list[str]], title: str, done=None) -> None:
        if self.process:
            return
        self.queue, self.done, self.cancelled = list(commands), done, False
        self.title, self.started = title, time.monotonic()
        self.timer.start()
        self._next()

    def _next(self) -> None:
        cmd = self.queue.pop(0)
        self._write(f"$ {shlex.join(['gbadecomp', *cmd[5:]] if cmd[:5] == gbadecomp() else cmd)}\n")
        p = self.process = QProcess(self)
        env = QProcessEnvironment.systemEnvironment()
        package = str(Path(__file__).resolve().parent.parent)
        env.insert("PYTHONPATH", os.pathsep.join(filter(None, [package, env.value("PYTHONPATH")])))
        env.insert("PYTHONIOENCODING", "utf-8")
        p.setProcessEnvironment(env)
        p.setProcessChannelMode(QProcess.ProcessChannelMode.MergedChannels)
        params = QProcess.UnixProcessParameters()
        params.flags = QProcess.UnixProcessFlag.CreateNewSession         # eigene Gruppe: Abbrechen trifft auch Spiel und Compiler
        p.setUnixProcessParameters(params)
        p.readyReadStandardOutput.connect(lambda: self._write(bytes(p.readAllStandardOutput()).decode("utf-8", "replace")))
        p.finished.connect(lambda code, status: self._finished(code if status == QProcess.ExitStatus.NormalExit else -1))
        p.errorOccurred.connect(lambda err: err == QProcess.ProcessError.FailedToStart and self._failed_start())
        p.start(cmd[0], cmd[1:])
        self._tick()
        self.refresh()

    def _failed_start(self) -> None:
        self._write(f"{self.process.errorString()}\n")
        self._finished(-1)

    def _finished(self, code: int) -> None:
        self._write(bytes(self.process.readAllStandardOutput()).decode("utf-8", "replace"))
        self.process.deleteLater()
        self.process = None
        if code == 0 and not self.cancelled and self.queue:
            self._next()
            return
        self.queue.clear()
        self.timer.stop()
        result = "abgebrochen" if self.cancelled else "fertig" if code == 0 else "fehlgeschlagen, siehe Protokoll"
        self.status.setText(f"{self.title}: {result}")
        self.refresh()
        done, self.done = self.done, None
        if code == 0 and not self.cancelled and done:
            done()

    def cancel(self) -> None:
        if self.process and self.process.processId():
            self.cancelled = True
            self._kill(signal.SIGTERM)
            QTimer.singleShot(3000, self.process, lambda: self._kill(signal.SIGKILL))

    def _kill(self, sig: int) -> None:
        if self.process and (pid := self.process.processId()):
            try:
                os.killpg(pid, sig)
            except (ProcessLookupError, PermissionError):
                self.process.kill()

    def _tick(self) -> None:
        s = int(time.monotonic() - self.started)
        self.status.setText(f"{self.title} … {s // 60}:{s % 60:02}")

    def _write(self, text: str) -> None:
        if text:
            self.log.moveCursor(QTextCursor.MoveOperation.End)
            self.log.insertPlainText(text)
            self.log.moveCursor(QTextCursor.MoveOperation.End)

    def closeEvent(self, e) -> None:
        if self.process:
            if QMessageBox.question(self, "Beenden?", "Es läuft noch etwas. Abbrechen und beenden?") != QMessageBox.StandardButton.Yes:
                e.ignore()
                return
            if self.process:                                        # kann waehrend der Frage fertig geworden sein
                self.cancelled = True
                self.queue.clear()
                process = self.process
                self._kill(signal.SIGTERM)
                if not process.waitForFinished(3000):
                    self._kill(signal.SIGKILL)
                    process.waitForFinished(1000)
        self.settings.setValue("geometry", self.saveGeometry())
        e.accept()


def main(files: list[Path] | None = None, root: Path | None = None) -> int:
    app = QApplication.instance() or QApplication(sys.argv[:1])
    app.setApplicationName("gbadecomp")
    app.setDesktopFileName("gbadecomp")
    german = QTranslator(app)                       # Knoepfe und Spalten von Qt wie der Rest auf Deutsch
    if german.load(QLocale("de"), "qtbase", "_", QLibraryInfo.path(QLibraryInfo.LibraryPath.TranslationsPath)):
        app.installTranslator(german)
    settings = QSettings("gbadecomp", "gbadecomp")
    if root:
        settings.setValue("root", str(root.resolve()))
    w = Window(settings)
    w.show()
    if files:
        w.add([Path(f) for f in files])
    return app.exec()
