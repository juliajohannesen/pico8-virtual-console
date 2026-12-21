"""Qt for Python prototype for the selected-cartridge Meson targets."""

import argparse
import json
import os
from pathlib import Path
import shlex
import shutil
import signal
import sys

from PySide6.QtCore import QElapsedTimer, QLockFile, QProcess, QTimer, QUrl
from PySide6.QtGui import QDesktopServices, QFontDatabase
from PySide6.QtWidgets import (
    QApplication, QCheckBox, QDialog, QDialogButtonBox, QFileDialog, QFormLayout,
    QGridLayout, QGroupBox, QHBoxLayout, QLabel, QLineEdit, QMainWindow,
    QMessageBox, QPlainTextEdit, QProgressBar, QPushButton, QStyle, QStyleFactory,
    QVBoxLayout, QWidget,
)

ROOT = Path(__file__).resolve().parents[2]
CARTS = "PICO-8 cartridges (*.p8)"
ASSETS = {
    "game_icon": ("CIA &icon", "PNG images (*.png)"),
    "menu_icons": ("&Menu icons folder", None),
    "menu_audio": ("Menu &audio folder", None),
}


def resolve(text):
    return (ROOT / os.path.expanduser(text.strip())).resolve()


def add_path(grid, caption, value, file_filter=None):
    row = grid.rowCount() if grid.count() else 0
    edit = QLineEdit(value)
    label = QLabel(caption + ":")
    label.setBuddy(edit)
    button = QPushButton("Browse...")
    button.setAccessibleName("Browse for " + caption.replace("&", ""))

    def browse():
        path = str(resolve(edit.text()))
        if file_filter:
            chosen, _ = QFileDialog.getOpenFileName(edit, label.text().replace("&", ""), path, file_filter)
        else:
            chosen = QFileDialog.getExistingDirectory(edit, "Select folder", path)
        if chosen:
            edit.setText(chosen)

    button.clicked.connect(browse)
    grid.addWidget(label, row, 0)
    grid.addWidget(edit, row, 1)
    grid.addWidget(button, row, 2)
    grid.setColumnStretch(1, 1)
    return edit, button


class Builder(QMainWindow):
    def __init__(self, args):
        super().__init__()
        self.setWindowTitle("P8VC Builder - Nintendo 3DS")
        self.resize(680, 515)
        self.batch = args.build
        self.vc_banner = args.vc_banner
        self.assets = dict.fromkeys(ASSETS, "")
        self.lock = None
        self.closing = False
        self.process = QProcess(self)
        self.process.setWorkingDirectory(str(ROOT))
        self.process.setProcessChannelMode(QProcess.ProcessChannelMode.MergedChannels)
        if os.name == "posix":
            self.process.setUnixProcessParameters(QProcess.UnixProcessFlag.CreateNewSession)
        self.process.readyReadStandardOutput.connect(self.read_output)
        self.process.finished.connect(self.step_done)
        self.process.errorOccurred.connect(self.process_error)
        self.process.started.connect(self.on_started)
        self.kill_timer = QTimer(self, singleShot=True)
        self.kill_timer.timeout.connect(self.force_stop)
        self.clock = QElapsedTimer()
        self.timer = QTimer(self, interval=500)
        self.timer.timeout.connect(self.update_time)

        central = QWidget()
        self.setCentralWidget(central)
        layout = QVBoxLayout(central)
        self.files = QGroupBox("Files")
        paths = QGridLayout(self.files)
        self.cart, browse_cart = add_path(paths, "&Cartridge", args.cart, CARTS)
        self.directory, _ = add_path(paths, "Build fol&der", args.build_dir)
        layout.addWidget(self.files)

        groups = QHBoxLayout()
        self.game = QGroupBox("Game information")
        info = QFormLayout(self.game)
        self.title = QLineEdit(Path(args.cart).stem.capitalize())
        self.publisher = QLineEdit("P8VC")
        self.internal = QLineEdit("P8VCGame")
        info.addRow("&Title:", self.title)
        info.addRow("&Publisher:", self.publisher)
        info.addRow("&Internal title:", self.internal)
        self.cart.textChanged.connect(self.suggest_title)
        groups.addWidget(self.game, 6)

        self.package = QGroupBox("Package")
        package = QFormLayout(self.package)
        formats = QHBoxLayout()
        self.cia = QCheckBox("CI&A")
        self.homebrew = QCheckBox("&3DSX")
        self.cia.setChecked(args.format != "3dsx")
        self.homebrew.setChecked(args.format != "cia")
        formats.addWidget(self.cia)
        formats.addWidget(self.homebrew)
        package.addRow("Format:", formats)
        self.product = QLineEdit("P8VG")
        self.product.setToolTip("Four letters or digits. The build adds CTR-H- automatically.")
        self.unique = QLineEdit("0xF8C73")
        self.unique.setToolTip("Installing a CIA with the same ID replaces the installed title.")
        package.addRow("Product c&ode:", self.product)
        package.addRow("&Unique ID:", self.unique)
        groups.addWidget(self.package, 5)
        layout.addLayout(groups)

        buttons = QHBoxLayout()
        self.options = QPushButton("Custom ass&ets...")
        self.options.clicked.connect(self.edit_assets)
        buttons.addWidget(self.options)
        buttons.addStretch()
        self.folder = QPushButton(self.style().standardIcon(QStyle.StandardPixmap.SP_DirOpenIcon),
                                  "Open folder")
        self.folder.clicked.connect(self.open_folder)
        self.build = QPushButton("Build (F5)")
        self.build.clicked.connect(self.start)
        self.cancel = QPushButton("Cancel")
        self.cancel.clicked.connect(self.stop)
        for button in (self.folder, self.build, self.cancel):
            buttons.addWidget(button)
        layout.addLayout(buttons)

        log_group = QGroupBox("Build log")
        log_layout = QVBoxLayout(log_group)
        self.log = QPlainTextEdit(readOnly=True)
        self.log.setFont(QFontDatabase.systemFont(QFontDatabase.SystemFont.FixedFont))
        self.log.setLineWrapMode(QPlainTextEdit.LineWrapMode.NoWrap)
        self.log.setMaximumBlockCount(10000)
        log_layout.addWidget(self.log)
        layout.addWidget(log_group, 1)
        self.progress = QProgressBar()
        self.progress.setValue(0)
        layout.addWidget(self.progress)
        self.elapsed = QLabel("Elapsed  00:00")
        self.statusBar().addPermanentWidget(self.elapsed)
        self.statusBar().showMessage("Ready")

        file_menu = self.menuBar().addMenu("&File")
        self.open_action = file_menu.addAction("&Open cartridge...", "Ctrl+O", browse_cart.click)
        self.folder_action = file_menu.addAction("Open build &folder", "Ctrl+Shift+O", self.open_folder)
        file_menu.addSeparator()
        file_menu.addAction("E&xit", "Ctrl+Q", self.close)
        build_menu = self.menuBar().addMenu("&Build")
        self.build_action = build_menu.addAction("&Build", "F5", self.start)
        self.cancel_action = build_menu.addAction("&Cancel", "Esc", self.stop)
        log_menu = self.menuBar().addMenu("&Log")
        log_menu.addAction("&Save log...", "Ctrl+S", self.save_log)
        log_menu.addAction("&Clear", "Ctrl+L", self.log.clear)
        self.directory.textChanged.connect(self.update_folder)
        self.set_running(False)
        self.write(f"Project: {ROOT}")
        for program in ("meson", "ninja", "toolbox"):
            self.write(f"{program}: {shutil.which(program) or 'not found in PATH'}")
        self.cart.setFocus()

    def suggest_title(self, path):
        if not self.title.isModified():
            self.title.setText(Path(path).stem.capitalize())

    def edit_assets(self):
        dialog = QDialog(self)
        dialog.setWindowTitle("Custom assets")
        dialog.setMinimumWidth(545)
        layout = QVBoxLayout(dialog)
        layout.addWidget(QLabel("Leave a field blank to use the default."))
        paths = QGridLayout()
        fields = {key: add_path(paths, name, self.assets[key], pattern)[0]
                  for key, (name, pattern) in ASSETS.items()}
        layout.addLayout(paths)
        banner = QCheckBox("&Virtual Console banner with cart credit and startup sound (experimental)")
        banner.setChecked(self.vc_banner)
        layout.addWidget(banner)
        buttons = QDialogButtonBox(QDialogButtonBox.StandardButton.Ok |
                                   QDialogButtonBox.StandardButton.Cancel)
        buttons.accepted.connect(dialog.accept)
        buttons.rejected.connect(dialog.reject)
        layout.addWidget(buttons)
        if dialog.exec():
            self.assets = {key: field.text().strip() for key, field in fields.items()}
            self.vc_banner = banner.isChecked()
        dialog.deleteLater()

    def update_folder(self):
        try:
            available = bool(self.directory.text().strip()) and resolve(self.directory.text()).is_dir()
        except OSError:
            available = False
        self.folder.setEnabled(available)
        self.folder_action.setEnabled(available)

    def open_folder(self):
        if not QDesktopServices.openUrl(QUrl.fromLocalFile(str(resolve(self.directory.text())))):
            self.write("Could not open the build folder.")

    def save_log(self):
        path, _ = QFileDialog.getSaveFileName(self, "Save build log", "build.log", "Log files (*.log)")
        if path:
            try:
                Path(path).write_text(self.log.toPlainText() + "\n", encoding="utf-8")
            except OSError as exc:
                QMessageBox.warning(self, "Save build log", str(exc))

    def write(self, line):
        scroll = self.log.verticalScrollBar()
        follow = scroll.value() == scroll.maximum()
        self.log.appendPlainText(line)
        if follow:
            scroll.setValue(scroll.maximum())
        if self.batch:
            print(line, flush=True)

    def set_running(self, running):
        self.running = running
        self.canceling = False
        for control in (self.files, self.game, self.package, self.options,
                        self.open_action, self.build, self.build_action):
            control.setEnabled(not running)
        self.cancel.setEnabled(running)
        self.cancel_action.setEnabled(running)
        self.update_folder()

    def start(self):
        if self.running:
            return
        self.log.clear()
        self.progress.setValue(0)
        self.clock.start()
        self.timer.start()
        self.set_running(True)
        try:
            self.prepare()
        except (OSError, ValueError) as exc:
            self.finish(str(exc), 1)
            return
        self.run_step()

    def prepare(self):
        cart = resolve(self.cart.text())
        if cart.suffix.lower() != ".p8" or not cart.is_file():
            raise ValueError("Select an existing text .p8 cartridge.")
        targets = []
        self.outputs = []
        if self.cia.isChecked():
            targets.append("cia")
            self.outputs.append("p8vc-game.cia")
            self.write("Installing a CIA with a matching title ID replaces the installed game.")
        if self.homebrew.isChecked():
            targets.append("game")
            self.outputs.append("p8vc-game.3dsx")
        if not targets:
            raise ValueError("Select CIA or 3DSX.")
        if not self.directory.text().strip():
            raise ValueError("Choose a build folder.")
        self.dest = resolve(self.directory.text())
        self.dest.parent.mkdir(parents=True, exist_ok=True)
        self.lock = QLockFile(str(self.dest) + ".p8vc-builder.lock")
        if not self.lock.tryLock(0):
            raise ValueError("Cannot lock the build folder. Check for another running build.")
        dest = str(self.dest)
        setup = ["setup", dest, str(ROOT)]
        if self.dest.exists() and any(self.dest.iterdir()):
            info = self.dest / "meson-info/meson-info.json"
            if not info.is_file() or not (self.dest / "build.ninja").is_file():
                raise ValueError("Choose an empty folder or an existing P8VC Meson build.")
            try:
                dirs = json.loads(info.read_text(encoding="utf-8"))["directories"]
                matches = dirs["source"] == str(ROOT) and dirs["build"] == dest
            except (ValueError, TypeError, KeyError):
                matches = False
            if not matches:
                raise ValueError("This build belongs to another project or folder.")
            setup.append("--reconfigure")
        options = {
            "cart": cart, "game_title": self.title.text(), "game_publisher": self.publisher.text(),
            "game_internal_title": self.internal.text(), "game_product_code": self.product.text(),
            "game_unique_id": self.unique.text(), "cia_title": "",
            "vc_candidate": "true" if self.vc_banner else "false",
        }
        for key, path in self.assets.items():
            options[key] = resolve(path) if path else ""
        setup.extend(f"-D{key}={value}" for key, value in options.items())
        compile_args = ["compile", "-C", dest]
        self.steps = [
            ("Configuring", setup),
            ("Preparing cartridge", compile_args + ["game-cart"]),
            ("Building runtime", compile_args + ["native"]),
            ("Packaging", compile_args + targets),
        ]
        self.progress.setMaximum(len(self.steps))

    def run_step(self):
        index = self.progress.value()
        label, command = self.steps[index]
        self.statusBar().showMessage(f"{label} ({index + 1}/{len(self.steps)})")
        self.write("$ " + shlex.join(["meson", *command]))
        self.process.start("meson", command)

    def read_output(self, flush=False):
        while self.process.canReadLine():
            self.write(bytes(self.process.readLine()).decode(errors="replace").rstrip())
        if flush and self.process.bytesAvailable():
            self.write(bytes(self.process.readAllStandardOutput()).decode(errors="replace").rstrip())

    def process_error(self, error):
        if error == QProcess.ProcessError.FailedToStart:
            self.finish("Cannot run Meson. " + self.process.errorString(), 1)

    def step_done(self, code, status):
        self.kill_timer.stop()
        self.read_output(True)
        if self.canceling:
            self.finish("Build canceled.", 2)
        elif code or status != QProcess.ExitStatus.NormalExit:
            self.finish(f"Build failed (exit code {code}). See build log.", 1)
        elif self.progress.value() + 1 < len(self.steps):
            self.progress.setValue(self.progress.value() + 1)
            self.update_folder()
            self.run_step()
        else:
            self.write(f"Output folder: {self.dest}")
            for name in self.outputs:
                path = self.dest / name
                try:
                    size = path.stat().st_size if path.is_file() else 0
                except OSError as exc:
                    self.finish(str(exc), 1)
                    return
                if not size:
                    self.finish(f"Missing or empty output: {name}", 1)
                    return
                self.write(f"  {name} ({size:,} bytes)")
            self.progress.setValue(len(self.steps))
            self.finish("Build complete. " + ", ".join(self.outputs), 0)

    def update_time(self):
        minutes, seconds = divmod(self.clock.elapsed() // 1000, 60)
        self.elapsed.setText(f"Elapsed  {minutes:02}:{seconds:02}")

    def finish(self, message, code):
        self.timer.stop()
        self.update_time()
        if self.lock and self.lock.isLocked():
            self.lock.unlock()
        self.lock = None
        self.write(message)
        self.log.verticalScrollBar().setValue(self.log.verticalScrollBar().maximum())
        self.statusBar().showMessage(message)
        self.set_running(False)
        if self.batch:
            QApplication.exit(code)
        elif self.closing:
            self.close()

    def stop(self):
        self.canceling = True
        self.cancel.setEnabled(False)
        self.cancel_action.setEnabled(False)
        self.statusBar().showMessage("Canceling...")
        if self.process.state() == QProcess.ProcessState.Running:
            self.on_started()

    def on_started(self):
        if self.canceling:
            if os.name == "posix":
                self.signal_group(signal.SIGTERM)
            else:
                self.process.terminate()
            self.kill_timer.start(2000)

    def signal_group(self, sig):
        pid = self.process.processId()
        if pid > 0:
            try:
                os.killpg(pid, sig)
            except ProcessLookupError:
                pass

    def force_stop(self):
        if os.name == "posix":
            self.signal_group(signal.SIGKILL)
        else:
            self.process.kill()

    def closeEvent(self, event):
        if self.running:
            event.ignore()
            self.closing = True
            self.stop()
        else:
            event.accept()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--cart", default="carts/starfall.p8")
    parser.add_argument("--build-dir", default="build/rom")
    parser.add_argument("--format", choices=("cia", "3dsx", "both"), default="cia")
    parser.add_argument("--vc-banner", action="store_true", help="Enable the experimental VC CIA banner")
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--screenshot", metavar="PNG")
    modes.add_argument("--build", action="store_true", help="Run the form once, print the log and exit")
    args = parser.parse_args()
    if args.screenshot or args.build:
        os.environ["QT_QPA_PLATFORM"] = "offscreen"
    app = QApplication([sys.argv[0]])
    if "Windows" in QStyleFactory.keys():
        app.setStyle("Windows")
    window = Builder(args)
    window.show()
    if args.screenshot:
        app.processEvents()
        return 0 if window.grab().save(args.screenshot) else 1
    if args.build:
        QTimer.singleShot(0, window.start)
    return app.exec()


if __name__ == "__main__":
    sys.exit(main())
