"""Grafische Oberflaeche (PySide6). Jede Arbeit laeuft als eigener gbadecomp-Prozess, abbrechbar und mit Protokoll."""
from __future__ import annotations

import os
import re
import shlex
import shutil
import signal
import sys
import time
from dataclasses import dataclass, field, replace
from pathlib import Path

try:
    from PySide6.QtCore import QLibraryInfo, QLocale, QProcess, QProcessEnvironment, QSettings, Qt, QTimer, QTranslator, QUrl
    from PySide6.QtGui import QDesktopServices, QFontDatabase, QPixmap, QTextCursor
    from PySide6.QtWidgets import (
        QApplication, QCheckBox, QComboBox, QFileDialog, QFileSystemModel, QFormLayout, QGroupBox,
        QHBoxLayout, QLabel, QLineEdit, QListWidget, QListWidgetItem, QMainWindow, QMessageBox, QPlainTextEdit,
        QProgressBar, QPushButton, QScrollArea, QSpinBox, QSplitter, QStackedWidget, QTabWidget, QTreeView,
        QTreeWidget, QTreeWidgetItem, QVBoxLayout, QWidget)
except ImportError as e:
    raise ImportError("Die Oberflaeche braucht PySide6: pip install -e '.[gui]'") from e

from . import decompile, port, rom, sound

ENDINGS = (".gba", ".agb", ".zip")
FILTER = "GBA-Module (" + " ".join(f"*{e} *{e.upper()}" for e in ENDINGS) + ");;Alle Dateien (*)"
IMAGES = {".png", ".gif", ".jpg", ".jpeg", ".bmp"}
TEXTS = {".txt", ".asm", ".c", ".h", ".s", ".md", ".html", ".json"}
TEXT_LIMIT = 1_000_000


# -- Befehle (ohne Fenster pruefbar) -----------------------------------------
def gbadecomp(*args) -> list[str]:
    # -P: der Arbeitsordner darf keine Module unterschieben; der Paketordner kommt ueber PYTHONPATH
    return [sys.executable, "-u", "-P", "-m", "gbadecomp", *map(str, args)]


@dataclass
class Options:
    hd: int = 1
    aa: int = 0
    blend: bool = False
    lcd: bool = False
    raster: bool = False
    autofire: int = 0
    fps: int = 0                                                        # Leistungsanzeige: 1 kurz, 2 ausfuehrlich
    record: bool = False

    def args(self) -> list[str]:
        return [*(["--hd", str(self.hd)] if self.hd > 1 else []), *(["--aa", str(self.aa)] if self.aa else []),
                *(f"--{n}" for n in ("blend", "lcd", "raster") if getattr(self, n)), *(["--autofire", str(self.autofire)] if self.autofire else []),
                *(["--fps", str(self.fps)] if self.fps else []), *(["--rec"] if self.record else [])]


@dataclass
class Game:
    """Modul und Ordner eines Spiels; liefert die Befehlszeilen."""
    module: Path | None = None
    folder: Path = Path()
    profile: Path | None = None
    name: str = ""                                                      # rom.Rom.name: ohne "(Europe)", bei ZIP der Name darin

    @property
    def exe(self) -> Path:
        return self.folder / port.safe(self.name or self.module.stem)   # wie in port.port

    @property
    def pack_dir(self) -> Path:
        return self.folder / "grafikpaket"

    @property
    def pack(self) -> Path:
        return self.pack_dir / "pack.bin"

    @property
    def dump(self) -> Path:
        return self.pack_dir / "mitschnitt.bin"

    @property
    def runs(self) -> int:
        return len(list((self.folder / "learn").glob("*.txt")))

    @property
    def useful_runs(self) -> int:
        return sum(p.stat().st_size > 0 for p in (self.folder / "learn").glob("*.txt"))

    @property
    def translated(self) -> str:
        """"" = nur Interpreter, "alt" = es gibt Gelerntes, das noch nicht uebersetzt ist, "ja" = auf dem neuesten Stand"""
        code = [p.stat().st_mtime for p in (self.folder / "src").glob("code*.c")]
        if not code or not self.exe.is_file():
            return ""
        learned = [p.stat().st_mtime for p in (self.folder / "learn").glob("*.txt") if p.stat().st_size]
        return "ja" if self.exe.stat().st_mtime >= max(code + learned) else "alt"

    def translate(self) -> list[str]:
        return gbadecomp("port", self.module, "-o", self.folder, "--translate")

    def learn_playing(self) -> list[str]:
        return gbadecomp("port", self.module, "-o", self.folder, "--play")

    def learn_alone(self, seconds: int) -> list[str]:
        return gbadecomp("port", self.module, "-o", self.folder, "--frames", seconds * 60)

    def play(self, options: Options, pack: bool = False, dump: bool = False) -> list[str]:
        return [str(self.exe), f"{self.exe}.gba", *(["--profile", str(self.profile)] if self.profile else []), *(["--pack", str(self.pack)] if pack else []),
                *options.args(), *(["--dump-gfx", str(self.dump)] if dump else [])]

    def film(self, rec: Path, out: Path, options: Options, pack: bool = False) -> list[str]:
        return [*self.play(options, pack), "--replay", str(rec), "--film", str(out)]

    def bundle(self, out: Path, options: Options, pack: bool = False, target: str = "") -> list[str]:
        if target:                                                  # Vergroessern ist fuer die kleinen Geraete zu teuer
            options = replace(options, hd=1, aa=0, blend=False, raster=False)
        return gbadecomp("bundle", self.module, "--learned", self.folder, "-o", out, *(["--pack", self.pack] if pack else []), *(["--target", target] if target else []),
                         *(["--optionen", *options.args()] if options.args() else []))

    def analyse(self, cmd: str, out: Path, seconds: int = 30) -> list[str]:
        learned = ["--learned", self.folder] if self.runs else []
        return gbadecomp(cmd, self.module, "-o", *{"disasm": [out / "spiel.asm", *learned], "decompile": [out / "spiel.c", *learned],
                                                   "record": [out / "mitschnitt.wav", "--stems", "--frames", seconds * 60], "snapshot": [out, "--frames", seconds * 60]}.get(cmd, [out]))


def profile_lines(profile: Path | None) -> dict[str, str]:
    """Erste Angabe je Zeilenart eines Profils (name, info ...)."""
    out: dict[str, str] = {}
    for line in profile.read_text(encoding="utf-8").splitlines() if profile else []:
        key, _, rest = line.partition(" ")
        if key and not key.startswith("#"):
            out.setdefault(key, rest.strip())
    return out


def folder_name(name: str) -> str:
    return re.sub(r"[^\w.()+-]+", "_", name).strip("._") or "spiel"


def describe(module: Path) -> list[tuple[str, str]]:
    """Was ueber das Modul bekannt ist, zeilenweise"""
    r = rom.load(module)
    songs = sum(1 for x in sound.Sappy(r.data).songs)
    return [("Titel", r.title), ("Kennung", r.code), ("Größe", f"{len(r.data) >> 20} MB, belegt {r.used / (1 << 20):.1f} MB"), ("Spielstand", str(r.save) + (", mit Uhr" if r.clock else "")),
            ("Klang", f"Nintendo-Treiber, {songs} Einträge" if songs else "eigener Treiber, nur Mitschnitt"), ("Kopf", "in Ordnung" if r.header_ok else "Prüfsumme falsch")]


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
        self.settings = settings or QSettings("gbadecomp", "gui")
        self.queue: list[list[str]] = []
        self.done = None
        self.process: QProcess | None = None
        self.cancelled = False
        self.started = 0.0
        self.game = Game()
        self.info: dict[str, str] = {}
        self.problem = ""
        self.setWindowTitle("gbadecomp")
        self.setAcceptDrops(True)

        self.tabs = QTabWidget()
        for page, title in ((self._game_page(), "Spiel übersetzen"), (self._pack_page(), "Grafikpaket"), (self._analysis_page(), "Modul zerlegen")):
            area = QScrollArea(widgetResizable=True)
            area.setFrameShape(QScrollArea.Shape.NoFrame)
            area.setWidget(page)
            self.tabs.addTab(area, title)
        upper = QSplitter(Qt.Orientation.Horizontal)
        upper.addWidget(self._module_panel())
        upper.addWidget(self.tabs)
        upper.setStretchFactor(1, 1)
        upper.setSizes([300, 760])
        split = QSplitter(Qt.Orientation.Vertical)
        split.addWidget(upper)
        split.addWidget(self._log_panel())
        split.setStretchFactor(0, 1)
        split.setSizes([590, 170])
        self.setCentralWidget(split)
        self.resize(1080, 800)
        if geometry := self.settings.value("geometry"):
            self.restoreGeometry(geometry)
        self.timer = QTimer(self, interval=1000)
        self.timer.timeout.connect(self._tick)
        saved = self.settings.value("modules") or []
        saved = [saved] if isinstance(saved, str) else saved            # QSettings liest eine Liste mit einem Eintrag als Text
        self.add_modules([Path(p) for p in saved if Path(p).is_file()])

    # Aufbau
    def _module_panel(self) -> QWidget:
        self.list = QListWidget()
        self.list.setAccessibleName("Module")
        self.list.currentRowChanged.connect(lambda _: self.module_changed())
        self.list.itemDoubleClicked.connect(lambda _: self.play_button.isEnabled() and self.play())
        self.add_button = button("Hinzufügen …", self.choose_modules)
        self.remove_button = button("Entfernen", self.remove_module, "Nur aus der Liste; Ordner und Ergebnisse bleiben liegen")
        self.module_info = hint()
        return group("Module", hint("Ein Eintrag je Spiel, als .gba oder .zip. Dateien lassen sich auch ins Fenster ziehen."),
                     self.list, row(self.add_button, self.remove_button), self.module_info)

    def _game_page(self) -> QWidget:
        page = QWidget()
        lay = QVBoxLayout(page)
        self.game_info = hint()
        self.folder_edit = QLineEdit()
        self.folder_edit.setAccessibleName("Spielordner")
        self.folder_edit.textEdited.connect(self._folder_edited)
        self.folder_button = button("Wählen …", self.choose_folder)
        self.folder_open = button("Öffnen", lambda: self.open_path(self.game.folder))
        lay.addWidget(group("Spiel", self.game_info, row(QLabel("Ordner:"), self.folder_edit, self.folder_button, self.folder_open, stretch=False)))

        self.learn_state = hint()
        self.learn_button = button("Spielen und lernen", self.learn_playing, "Öffnet das Spiel im Fenster. Danach wird der gelaufene Code übersetzt.")
        self.alone_button = button("Ohne Fenster lernen", self.learn_alone, "Lässt das Spiel mit zufälligen Tasten laufen.")
        self.translate_button = button("Übersetzen", self.translate, "Übersetzt das Spiel sofort mit allem, was schon gelernt wurde, ohne es zu starten.")
        self.seconds = QSpinBox(minimum=10, maximum=3600, value=60, suffix=" s Spielzeit")
        self.seconds.setAccessibleName("Dauer ohne Fenster")
        lay.addWidget(group("1. Lernen und übersetzen", hint("Spiele möglichst viel vom Spiel und schließe dann sein Fenster. Danach wird von selbst übersetzt; jeder weitere Lauf ergänzt das Gelernte. "
                            "„Übersetzen“ geht auch ohne Lernen, etwa nach einem abgebrochenen Lauf."),
                            row(self.learn_button, self.alone_button, self.seconds), row(self.translate_button), self.learn_state))

        self.hd = QComboBox()
        for n in range(1, 9):
            self.hd.addItem("Original" if n == 1 else f"{n}-fach", n)
        self.aa = QComboBox()
        for n in (0, 2, 4, 8, 16):
            self.aa.addItem(f"{n}-fach" if n else "aus", n)
        self.autofire = QSpinBox(maximum=25, suffix=" Schüsse/s", specialValueText="aus")
        self.blend = QCheckBox("Stufenlose Farbverläufe")
        self.lcd = QCheckBox("Blasse LCD-Farben")
        self.raster = QCheckBox("Bildpunktraster")
        self.use_pack = QCheckBox("Grafikpaket verwenden")
        self.fps = QComboBox()
        for i, text in enumerate(("aus", "Bilder je Sekunde", "ausführlich")):
            self.fps.addItem(text, i)
        self.record = QCheckBox("Bewegungen aufzeichnen")
        self.record.setToolTip("Ansehen im Startmenü des Spiels unter „Aufzeichnungen“. Gespeichert werden nur die Eingaben, eine Stunde braucht meist unter einem Megabyte.")
        form = QFormLayout()
        form.addRow("Auflösung:", self.hd)
        form.addRow("Kantenglättung:", self.aa)
        form.addRow("Dauerfeuer:", self.autofire)
        form.addRow("Leistungsanzeige:", self.fps)
        form.addRow(row(self.blend, self.lcd, self.raster, self.use_pack))
        form.addRow(self.record)
        self.play_button = button("Spiel starten", self.play)
        self.play_note = hint("Wurden im Spiel mit F12 eigene Bildeinstellungen gespeichert, gehen sie diesen vor.")
        self.film_button = button("Aufzeichnung als MP4 …", self.film, "Macht aus einer Aufzeichnung (.aufnahme), auch vom RG350M oder der Switch, einen Film mit Ton. "
                                  "Es gelten die Einstellungen oben; bei „Original“ wird vierfach vergrößert. Braucht ffmpeg.")
        lay.addWidget(group("2. Einstellen und spielen", form, row(self.play_button, self.film_button), self.play_note))

        self.bundle_button = button("Programmdatei bauen …", self.bundle)
        self.target = QComboBox()
        for text, name in (("diesen PC", ""), ("Raspberry Pi (32 Bit)", "pi"), ("RG350M", "rg350"), ("Nintendo Switch (Homebrew)", "switch")):
            self.target.addItem(text, name)
        self.target.setToolTip("Voraussetzungen und Bedienung: docs/DEVICES.md. Vergrößerung bleibt auf den Geräten aus, die Kanten glättet auf dem RG350M der Grafikchip.")
        lay.addWidget(group("3. Alles in eine Datei packen", hint("Modul, Profil, Einstellungen und SDL in einem Programm. Beim ersten Mal wird SDL geladen und gebaut. "
                            "Die Datei enthält das Spiel und darf nicht weitergegeben werden."), row(QLabel("Für:"), self.target, self.bundle_button)))
        lay.addStretch(1)
        return page

    def _pack_page(self) -> QWidget:
        page = QWidget()
        lay = QVBoxLayout(page)
        self.pack_state = hint()
        self.dump_button = button("Spielen und mitschneiden", self.dump_graphics)
        self.auto_button = button("4x-Fassung erzeugen", self.pack_auto, "Schreibt zu jeder Grafik eine vergrößerte Fassung nach hd/")
        self.pack_open = button("Bilderordner öffnen", lambda: self.open_path(self.game.pack_dir / "hd"))
        self.pack_button = button("Paket bauen", self.pack_build)
        lay.addWidget(self.pack_state)
        lay.addWidget(group("1. Grafiken mitschneiden", hint("Startet das übersetzte Spiel und sammelt die Grafiken, die es zeichnet. Danach das Spielfenster schließen."), row(self.dump_button)))
        lay.addWidget(group("2. Vergrößern und bearbeiten", hint("Die Bilder in hd/ lassen sich mit jedem Malprogramm bearbeiten. Name und Größe müssen gleich bleiben."), row(self.auto_button, self.pack_open)))
        lay.addWidget(group("3. Paket bauen", hint("Danach auf der Seite „Spiel übersetzen“ einschalten."), row(self.pack_button)))
        lay.addStretch(1)
        return page

    def _analysis_page(self) -> QWidget:
        page = QWidget()
        lay = QVBoxLayout(page)
        self.analysis_info = hint()
        lay.addWidget(self.analysis_info)
        self.analysis_buttons = {}
        jobs = (("gfx", "Gepackte Bilder", "Alle gepackten Grafiken im Modul als PNG"), ("sound", "Lieder und Samples", "MIDI und WAV beim Klangtreiber von Nintendo"),
                ("snapshot", "Laufendes Spiel", "Lässt das Spiel laufen und legt Ebenen, Figuren und Kacheln ab"), ("record", "Mitschnitt", "Lässt das Spiel laufen und nimmt jeden Tonkanal als WAV auf"),
                ("disasm", "Assembler", "Listing des ganzen Moduls"), ("decompile", "Pseudo-C", "Über Ghidra, kann lange dauern"))
        for cmd, title, tip in jobs:
            self.analysis_buttons[cmd] = button(title, lambda cmd=cmd: self.analyse(cmd), tip)
        self.run_seconds = QSpinBox(minimum=1, maximum=3600, value=30, suffix=" s laufen lassen")
        self.run_seconds.setAccessibleName("Laufzeit")
        all_buttons = list(self.analysis_buttons.values())
        lay.addLayout(row(*all_buttons[:3]))
        lay.addLayout(row(*all_buttons[3:], self.run_seconds))
        try:
            decompile.find_ghidra()
            self.ghidra = True
        except decompile.GhidraError:
            self.ghidra = False
            self.analysis_buttons["decompile"].setToolTip("Ghidra wurde nicht gefunden (GHIDRA_INSTALL_DIR setzen)")

        self.content = QTreeWidget()
        self.content.setHeaderLabels(["Im Modul", ""])
        self.content.setColumnWidth(0, 160)
        self.content.setRootIsDecorated(False)
        self.files = QFileSystemModel(self)
        self.results = QTreeView()
        self.results.setModel(self.files)
        for col in (2, 3):
            self.results.hideColumn(col)
        self.results.setColumnWidth(0, 200)
        self.results.selectionModel().currentChanged.connect(lambda new, _: self.preview.show_file(Path(self.files.filePath(new))))
        self.preview = Preview()
        self.view_button = button("Ungepackte Grafik suchen", self.view_raw, "Öffnet das Modul als Kachelbogen im Browser")
        self.extern_button = button("Extern öffnen", lambda: self.preview.path and self.open_path(self.preview.path))
        self.result_open = button("Ordner öffnen", lambda: self.open_path(self.analysis_dir()))
        lower = QSplitter(Qt.Orientation.Horizontal)
        lower.addWidget(self.results)
        lower.addWidget(self.preview)
        lower.setSizes([300, 420])
        box = group("Ergebnisse", lower, row(self.view_button, self.extern_button, self.result_open))
        split = QSplitter(Qt.Orientation.Vertical)
        split.addWidget(self.content)
        split.addWidget(box)
        split.setSizes([150, 350])
        lay.addWidget(split, 1)
        return page

    def _log_panel(self) -> QWidget:
        self.log = QPlainTextEdit(readOnly=True, maximumBlockCount=20000)
        self.log.setFont(QFontDatabase.systemFont(QFontDatabase.SystemFont.FixedFont))
        self.log.setAccessibleName("Protokoll")
        self.status = QLabel("Bereit")
        self.progress = QProgressBar(maximum=0, textVisible=False, maximumWidth=160)
        self.progress.hide()
        self.cancel_button = button("Abbrechen", self.cancel)
        box = QWidget()
        lay = QVBoxLayout(box)
        lay.addLayout(row(self.progress, self.status))
        lay.itemAt(0).layout().addWidget(self.cancel_button)
        lay.addWidget(self.log)
        return box

    # Module
    def modules(self) -> list[Path]:
        return [Path(self.list.item(i).data(Qt.ItemDataRole.UserRole)) for i in range(self.list.count())]

    def choose_modules(self) -> None:
        names, _ = QFileDialog.getOpenFileNames(self, "Module wählen", self.settings.value("last_dir", str(Path.home())), FILTER)
        if names:
            self.settings.setValue("last_dir", str(Path(names[0]).parent))
            self.add_modules([Path(n) for n in names])

    def add_modules(self, paths: list[Path]) -> None:
        if self.process:
            return
        for p in (p.resolve() for p in paths):
            if p.suffix.lower() not in ENDINGS or not p.is_file():
                self._write(f"{p.name}: kein GBA-Modul\n")
            elif p not in self.modules():
                item = QListWidgetItem(p.stem)
                item.setData(Qt.ItemDataRole.UserRole, str(p))
                item.setToolTip(str(p))
                self.list.addItem(item)
        self.settings.setValue("modules", [str(p) for p in self.modules()])
        if self.list.currentRow() < 0:
            self.list.setCurrentRow(0)
        self.module_changed()

    def remove_module(self) -> None:
        if (i := self.list.currentRow()) >= 0:
            self.list.takeItem(i)
            self.settings.setValue("modules", [str(p) for p in self.modules()])
            self.module_changed()

    def dragEnterEvent(self, e) -> None:
        if e.mimeData().hasUrls() and not self.process:
            e.acceptProposedAction()

    def dropEvent(self, e) -> None:
        self.add_modules([Path(u.toLocalFile()) for u in e.mimeData().urls() if u.isLocalFile()])
        e.acceptProposedAction()

    def current(self) -> Path | None:
        item = self.list.currentItem()
        return Path(item.data(Qt.ItemDataRole.UserRole)) if item else None

    def module_changed(self) -> None:
        p = self.current()
        if p != self.game.module:
            self.game.module, self.game.profile, self.game.name, self.problem = p, None, "", ""
            self.content.clear()
            try:
                if p:
                    r = rom.load(p)
                    self.game.name, self.game.profile = r.name, port.profile_for(r.data)
                    for line in describe(p):
                        QTreeWidgetItem(self.content, list(line))
            except (rom.RomError, OSError, ValueError) as e:
                self.problem = str(e)
            self.info = profile_lines(self.game.profile)
            folders = self.settings.value("folders") or {}
            self.folder_edit.setText(folders.get(str(p)) or str(self.root() / folder_name(self.game.profile.stem if self.game.profile else p.stem)) if p else "")
        self.module_info.setText(p.name if p else "")
        self.analysis_info.setText(f"<b>{p.name}</b>" if p else "Links ein Modul hinzufügen und auswählen.")
        self.refresh()

    # Ordner
    def root(self) -> Path:
        return Path(self.settings.value("root", str(Path.home() / "gbadecomp")))

    def _folder_edited(self, text: str) -> None:
        folders = dict(self.settings.value("folders") or {})
        folders[str(self.game.module)] = text.strip()
        self.settings.setValue("folders", folders)
        self.refresh()

    def choose_folder(self) -> None:
        if name := QFileDialog.getExistingDirectory(self, "Ordner für dieses Spiel", str(self.root() if self.root().is_dir() else Path.home())):
            self.folder_edit.setText(name)
            self._folder_edited(name)

    def analysis_dir(self) -> Path:
        return self.game.folder / "zerlegt"

    def open_path(self, path: Path) -> None:
        if not path.exists() or not QDesktopServices.openUrl(QUrl.fromLocalFile(str(path))):
            self.status.setText(f"{path} lässt sich nicht öffnen")

    # Zustand der Bedienelemente
    def refresh(self) -> None:
        g, idle = self.game, self.process is None
        text = self.folder_edit.text().strip()
        g.folder = Path(text).expanduser().absolute() if text else Path()
        ready = bool(g.module and text and not self.problem)
        built = ready and g.exe.is_file()
        if not g.module:
            info = "Noch kein Modul ausgewählt."
        elif self.problem:
            info = f"Nicht lesbar: {self.problem}"
        elif g.profile:
            info = f"Erkannt: <b>{self.info.get('name', g.profile.stem)}</b><br>{self.info.get('info', '')}"
        else:
            info = "Kein Profil für dieses Modul. Ob das Spiel läuft, zeigt ein Versuch."
        self.game_info.setText(info)

        for w in (self.add_button, self.remove_button, self.list, self.folder_edit, self.folder_button):
            w.setEnabled(idle)
        n = g.runs if ready else 0
        state = g.translated if built else ""
        self.learn_state.setText(f"Bisherige Läufe: {n}" + (f", davon {g.useful_runs} mit neuem Code" if n else "") + ". " + {
            "ja": "<b>Übersetzt</b>, alles Gelernte ist enthalten.", "alt": "<b>Neues gelernt, aber noch nicht übersetzt.</b>", "": "<b>Noch nicht übersetzt.</b>"}[state])
        self.translate_button.setEnabled(idle and ready)
        self.learn_button.setEnabled(idle and ready)
        self.alone_button.setEnabled(idle and ready)
        self.seconds.setEnabled(idle and ready)

        has_pack = ready and g.pack.is_file()
        self.use_pack.setEnabled(has_pack)
        self.play_button.setEnabled(idle and built)
        self.film_button.setEnabled(idle and built)
        self.bundle_button.setEnabled(idle and built and n > 0)

        orig = ready and g.dump.is_file()
        hd = ready and any((g.pack_dir / "hd").glob("*.png"))
        self.pack_state.setText("Zuerst das Spiel übersetzen." if not built
                                else f"Paket vorhanden: {g.pack}" if has_pack else "Mitschnitt vorhanden, noch kein Paket gebaut." if orig else "Noch kein Paket gebaut.")
        self.dump_button.setEnabled(idle and built)
        self.auto_button.setEnabled(idle and orig)
        self.pack_open.setEnabled(hd)
        self.pack_button.setEnabled(idle and hd)

        disk = ready
        for cmd, b in self.analysis_buttons.items():
            b.setEnabled(idle and disk and (cmd != "decompile" or self.ghidra))
        self.folder_open.setEnabled(bool(text) and g.folder.is_dir())
        folder = self.analysis_dir()
        found = disk and folder.is_dir()
        self.results.setVisible(found)
        self.result_open.setEnabled(found)
        self.view_button.setEnabled(idle and disk)
        self.extern_button.setEnabled(found)
        if found and self.files.rootPath() != str(folder):
            self.results.setRootIndex(self.files.setRootPath(str(folder)))
            self.preview.message("Links eine Datei auswählen.")
        elif not found:
            self.preview.path = None
            self.preview.message("Noch nichts herausgeholt. Oben auswählen, was gesucht wird.")
        self.cancel_button.setEnabled(not idle)
        self.progress.setVisible(not idle)

    def options(self) -> Options:
        return Options(self.hd.currentData(), self.aa.currentData(), self.blend.isChecked(), self.lcd.isChecked(), self.raster.isChecked(), self.autofire.value(),
                       self.fps.currentData(), self.record.isChecked())

    def with_pack(self) -> bool:
        return self.use_pack.isEnabled() and self.use_pack.isChecked()

    # Aktionen
    def learn_playing(self) -> None:
        self.run([self.game.learn_playing()], "Lerne und übersetze (Spielfenster schließen, wenn du fertig bist)")

    def translate(self) -> None:
        self.run([self.game.translate()], "Übersetze")

    def learn_alone(self) -> None:
        self.run([self.game.learn_alone(self.seconds.value())], "Lerne und übersetze")

    def play(self) -> None:
        self.run([self.game.play(self.options(), self.with_pack())], "Spiel läuft")

    def film(self) -> None:
        own = Path(os.environ.get("XDG_DATA_HOME") or Path.home() / ".local/share") / "gbadecomp/aufnahmen"
        path, _ = QFileDialog.getOpenFileName(self, "Aufzeichnung wählen", str(own if own.is_dir() else Path.home()), "Aufzeichnungen (*.aufnahme)")
        if not path:
            return
        out, _ = QFileDialog.getSaveFileName(self, "Film speichern", str(self.game.folder / f"{Path(path).stem}.mp4"), "Film (*.mp4)")
        if out:
            self.run([self.game.film(Path(path), Path(out if out.endswith(".mp4") else f"{out}.mp4"), self.options(), self.with_pack())], "Mache den Film")

    def bundle(self) -> None:
        name = folder_name(self.info.get("name") or self.game.module.stem) + "_komplett"
        path, _ = QFileDialog.getSaveFileName(self, "Programmdatei speichern", str(self.game.folder / name))
        if not path:
            return
        out = Path(path)
        if out.resolve() in {self.game.exe.resolve(), self.game.module.resolve()}:
            QMessageBox.warning(self, "Anderer Name nötig", "Diese Datei wird zum Bauen gebraucht. Bitte einen anderen Namen wählen.")
            return
        self.run([self.game.bundle(out, self.options(), self.with_pack(), self.target.currentData())], "Baue Programmdatei")

    def dump_graphics(self) -> None:
        self.game.pack_dir.mkdir(parents=True, exist_ok=True)
        self.game.dump.unlink(missing_ok=True)
        self.run([self.game.play(self.options(), dump=True)], "Schneide Grafiken mit (danach Spielfenster schließen)")

    def pack_auto(self) -> None:
        d = self.game.pack_dir
        if any((d / "hd").glob("*.png")):
            if QMessageBox.question(self, "Bilder ersetzen?", "In hd/ liegen schon Bilder. Neu erzeugen löscht sie, auch von Hand bearbeitete. Fortfahren?") != QMessageBox.StandardButton.Yes:
                return
            shutil.rmtree(d / "hd")
        self.run([gbadecomp("pack", self.game.dump, "-o", d)], "Vergrößere Grafiken")

    def pack_build(self) -> None:
        self.run([gbadecomp("pack", "--hd", self.game.pack_dir / "hd", "-o", self.game.pack)], "Baue Grafikpaket")

    def analyse(self, cmd: str) -> None:
        out = self.analysis_dir() / {"gfx": "bilder", "sound": "klang", "snapshot": "laufend", "record": "mitschnitt", "disasm": "asm", "decompile": "c"}[cmd]
        out.mkdir(parents=True, exist_ok=True)

        def done() -> None:
            n = sum(p.is_file() for p in out.rglob("*"))
            self.status.setText(f"{self.analysis_buttons[cmd].text()} fertig: " + (f"{n} Dateien in {out}" if n else "nichts gefunden"))
            self._write(f"-> {n} Dateien in {out}\n" if n else "-> Nichts gefunden. Das ist kein Fehler: Das Modul enthaelt nichts in einem bekannten Format.\n")
            self.results.setCurrentIndex(self.files.index(str(out)))
            self.results.expand(self.files.index(str(out)))
        self.run([self.game.analyse(cmd, out, self.run_seconds.value())], f"{self.analysis_buttons[cmd].text()}: {self.game.module.name}", done)

    def view_raw(self) -> None:
        out = self.analysis_dir() / "kacheln.html"
        self.run([gbadecomp("view", self.game.module, "-o", out)], "Erzeuge Ansicht", lambda: self.open_path(out))

    # Prozesse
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


def main(modules: list[Path] | None = None, root: Path | None = None) -> int:
    app = QApplication.instance() or QApplication(sys.argv[:1])
    app.setApplicationName("gbadecomp")
    app.setDesktopFileName("gbadecomp")
    german = QTranslator(app)                       # Knoepfe und Spalten von Qt wie der Rest auf Deutsch
    if german.load(QLocale("de"), "qtbase", "_", QLibraryInfo.path(QLibraryInfo.LibraryPath.TranslationsPath)):
        app.installTranslator(german)
    settings = QSettings("gbadecomp", "gui")
    if root:
        settings.setValue("root", str(root.resolve()))
    w = Window(settings)
    w.show()
    if modules:
        w.add_modules([Path(p) for p in modules])
    return app.exec()
