#include "MainWindow.hpp"
#include "TestUi.hpp"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGroupBox>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStyleFactory>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>

#include <functional>

#if defined(Q_OS_UNIX)
#include <sys/stat.h>
#endif

using namespace p8vc;

namespace {

bool writeBytes(const QString& path, const QByteArray& bytes, bool executable = false)
{
    const QFileInfo info(path);
    if (!QDir().mkpath(info.absolutePath())) {
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    const bool ok = file.write(bytes) == bytes.size();
    file.close();
    if (executable) {
        QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner
                                        | QFileDevice::ReadGroup | QFileDevice::ExeGroup
                                        | QFileDevice::ReadOther | QFileDevice::ExeOther);
    }
    return ok;
}

bool writeCart(const QString& repoRoot, const QString& relativePath)
{
    return writeBytes(QDir(repoRoot).filePath(relativePath),
                      QByteArrayLiteral("pico-8 cartridge version 2\n__lua__\nprint(1)\n"));
}

QByteArray readBytes(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return file.readAll();
}

QFileDevice::Permissions expectedFilePermissions()
{
#if defined(Q_OS_UNIX)
    const mode_t mask = ::umask(0);
    ::umask(mask);
    const mode_t mode = static_cast<mode_t>(0666) & ~mask;
    QFileDevice::Permissions permissions;
    if (mode & S_IRUSR) permissions |= QFileDevice::ReadOwner;
    if (mode & S_IWUSR) permissions |= QFileDevice::WriteOwner;
    if (mode & S_IRGRP) permissions |= QFileDevice::ReadGroup;
    if (mode & S_IWGRP) permissions |= QFileDevice::WriteGroup;
    if (mode & S_IROTH) permissions |= QFileDevice::ReadOther;
    if (mode & S_IWOTH) permissions |= QFileDevice::WriteOther;
    return permissions;
#else
    return {};
#endif
}

void verifySavedPermissions(const QString& path)
{
#if defined(Q_OS_UNIX)
    const QFileDevice::Permissions mask = QFileDevice::ReadOwner | QFileDevice::WriteOwner
        | QFileDevice::ReadGroup | QFileDevice::WriteGroup
        | QFileDevice::ReadOther | QFileDevice::WriteOther;
    const QFileDevice::Permissions actual = QFileInfo(path).permissions() & mask;
    QCOMPARE(static_cast<int>(actual), static_cast<int>(expectedFilePermissions() & mask));
    const QFileDevice::Permissions ownerOnly = QFileDevice::ReadOwner | QFileDevice::WriteOwner;
    if ((expectedFilePermissions() & mask) != ownerOnly) {
        QVERIFY2(actual != ownerOnly, qPrintable(QStringLiteral("Saved file is owner-only: %1").arg(path)));
    }
#else
    Q_UNUSED(path);
#endif
}

QString expectedInitialSaveDir()
{
    QString dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    if (dir.isEmpty()) {
        dir = QDir::homePath();
    }
    return QDir::cleanPath(dir);
}

bool makeIconPngColor(const QString& path, const QColor& color)
{
    const QFileInfo info(path);
    QDir().mkpath(info.absolutePath());
    QImage image(48, 48, QImage::Format_ARGB32);
    image.fill(color);
    return image.save(path, "PNG");
}

bool makeIconPng(const QString& path)
{
    return makeIconPngColor(path, QColor(220, 40, 60));
}

bool writeFakeCartInfoScript(const QString& repoRoot)
{
    const QString path = QDir(repoRoot).filePath(QStringLiteral("builder/standalone/cart_info.py"));
    const QByteArray script = QByteArrayLiteral(R"P8VCINFO(import json, os, struct, sys, time, zlib

args = sys.argv[1:]
def option(name):
    if name in args:
        return args[args.index(name) + 1]
    return ""
cart = option("--cart")
icon_out = option("--icon-out")
log_path = os.environ.get("FAKE_CART_INFO_LOG")
if log_path:
    try:
        with open(log_path, "a", encoding="utf-8") as handle:
            handle.write(json.dumps({
                "argv": sys.argv,
                "dont_write_bytecode": bool(sys.flags.dont_write_bytecode),
                "isolated": bool(sys.flags.isolated),
                "pythonpath": os.environ.get("PYTHONPATH", ""),
            }) + "\n")
    except OSError:
        pass
stem = os.path.basename(cart).lower()
if "slow" in stem:
    time.sleep(float(os.environ.get("FAKE_CART_INFO_SLEEP", "0.5")))
try:
    with open(cart, "r", encoding="utf-8", errors="replace") as handle:
        lines = handle.read().splitlines()
except OSError:
    print("fake cart_info: cannot read cartridge", file=sys.stderr)
    sys.exit(1)
if "fail" in stem or any("FAIL_METADATA" in line for line in lines):
    print("fake cart_info: failed to parse\nsecond line", file=sys.stderr)
    sys.exit(1)
title = ""
developer = ""
has_icon = False
for line in lines:
    text = line.strip()
    if text.startswith("-- title:"):
        title = text[len("-- title:"):].strip()
    elif text.startswith("-- developer:"):
        developer = text[len("-- developer:"):].strip()
    elif text == "-- icon":
        has_icon = True
if has_icon and icon_out:
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xffffffff)
    if "celeste" in stem:
        color = bytes([20, 120, 220, 255])
    elif "other" in stem:
        color = bytes([200, 200, 20, 255])
    else:
        color = bytes([220, 40, 60, 255])
    raw = b"".join(b"\x00" + color * 48 for _ in range(48))
    png = (b"\x89PNG\r\n\x1a\n"
           + chunk(b"IHDR", struct.pack(">IIBBBBB", 48, 48, 8, 6, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(raw))
           + chunk(b"IEND", b""))
    with open(icon_out, "wb") as handle:
        handle.write(png)
internal = title.replace(" ", "") or "P8VCGame"
json.dump({"title": title, "developer": developer, "internal_title": internal,
           "product_code": internal[:4].upper(),
           "unique_id": "0x%05X" % (0xF9000 + zlib.crc32(title.encode()) % 0x1000),
           "icon": has_icon, "icon_source": "label" if has_icon else "none"},
          sys.stdout)
sys.stdout.write("\n")
)P8VCINFO");
    return writeBytes(path, script);
}

bool writeMetadataCart(const QString& repoRoot,
                       const QString& relativePath,
                       const QString& title,
                       const QString& developer,
                       bool icon,
                       bool fail = false)
{
    QByteArray cart = QByteArrayLiteral(
        "pico-8 cartridge // http://www.pico-8.com\nversion 42\n__lua__\n");
    if (!title.isEmpty()) {
        cart += "-- title: " + title.toUtf8() + "\n";
    }
    if (!developer.isEmpty()) {
        cart += "-- developer: " + developer.toUtf8() + "\n";
    }
    if (icon) {
        cart += "-- icon\n";
    }
    if (fail) {
        cart += "-- FAIL_METADATA\n";
    }
    cart += "print(1)\n";
    return writeBytes(QDir(repoRoot).filePath(relativePath), cart);
}

QColor previewCenterColor(MainWindow& window)
{
    auto* label = window.findChild<QLabel*>(QStringLiteral("iconPreview"));
    if (!label) {
        return {};
    }
    const QPixmap pixmap = label->pixmap();
    if (pixmap.isNull()) {
        return {};
    }
    const QImage image = pixmap.toImage();
    return image.pixelColor(image.width() / 2, image.height() / 2);
}

int logLineCount(MainWindow& window, const QString& needle)
{
    int count = 0;
    auto* log = window.findChild<QPlainTextEdit*>(QStringLiteral("logEdit"));
    const QString text = log ? log->toPlainText() : QString();
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (const QString& line : lines) {
        if (line.contains(needle)) {
            ++count;
        }
    }
    return count;
}

void makeBclim(const QString& path, int size)
{
    QByteArray bytes(size * size, '\0');
    QByteArray footer(40, '\0');
    footer.replace(0, 4, QByteArrayLiteral("CLIM"));
    footer[28] = static_cast<char>(size);
    footer[30] = static_cast<char>(size);
    footer[32] = static_cast<char>(2);
    bytes.append(footer);
    writeBytes(path, bytes);
}

void writePcm(const QString& path, int size)
{
    writeBytes(path, QByteArray(size, '\0'));
}

QString writeFakeMesonScript(const QString& directory)
{
    const QString path = QDir(directory).filePath(QStringLiteral("fake meson.sh"));
    const QByteArray script = QByteArrayLiteral(R"P8VCSCRIPT(#!/usr/bin/env bash
set -u
log="${FAKE_MESON_LOG:-}"
if [ -n "$log" ]; then
    printf '%s\n' "$*" >> "$log"
fi
cmd="${1:-}"
shift || true
if [ "$cmd" = "--version" ]; then
    echo "1.7.0"
    exit 0
fi
if [ "$cmd" = "setup" ] || [ "$cmd" = "configure" ]; then
    if [ "$cmd" = "setup" ]; then
        build_dir="${1:-}"
        source_dir="${2:-}"
        shift 2 || shift
    else
        build_dir="${1:-}"
        source_dir="$(pwd)"
        shift || true
    fi
    mkdir -p "$build_dir/meson-info"
    {
        echo "# This is the build file for project \"pico8-virtual-console\""
        echo "command = /usr/bin/meson --internal regenerate $source_dir ."
        echo "build p8vc-game.cia: CUSTOM_COMMAND"
        echo "build p8vc-runtime.cia: CUSTOM_COMMAND"
        echo "build p8vc-game.3dsx: CUSTOM_COMMAND"
        echo "build p8vc-runtime.3dsx: CUSTOM_COMMAND"
    } > "$build_dir/build.ninja"
    printf '{"descriptive_name":"pico8-virtual-console","version":"undefined"}\n' > "$build_dir/meson-info/intro-projectinfo.json"
    printf '{"directories":{"source":"%s","build":"%s"}}\n' "$source_dir" "$build_dir" > "$build_dir/meson-info/meson-info.json"
    python3 - "$build_dir/meson-info/intro-buildoptions.json" "$@" <<'PY'
import json
import os
import sys
path = sys.argv[1]
values = {}
if os.path.exists(path):
    try:
        with open(path, encoding="utf-8") as handle:
            for item in json.load(handle):
                if isinstance(item, dict) and "name" in item:
                    values[item["name"]] = item.get("value")
    except Exception:
        values = {}
for arg in sys.argv[2:]:
    if arg.startswith("-D") and "=" in arg:
        name, value = arg[2:].split("=", 1)
        values[name] = value
options = [{"name": name, "value": value} for name, value in values.items()]
with open(path, "w", encoding="utf-8") as handle:
    json.dump(options, handle)
PY
    echo "P8VC_PROGRESS: configuring"
    echo "[1/2] Configuring"
    exit 0
fi
if [ "$cmd" = "compile" ]; then
    build_dir=""
    targets=()
    while [ "$#" -gt 0 ]; do
        case "$1" in
            -C) build_dir="${2:-}"; shift 2 ;;
            *) targets+=("$1"); shift ;;
        esac
    done
    mkdir -p "$build_dir"
    for target in "${targets[@]}"; do
        if [ "${FAKE_MESON_SLOW_TARGET:-}" = "$target" ]; then
            if [ -n "${FAKE_MESON_SLOW_PID_FILE:-}" ]; then
                echo "$$" > "$FAKE_MESON_SLOW_PID_FILE"
            fi
            trap 'exit 143' TERM
            sleep 30
        fi
        case "$target" in
            game-cart) echo "cart compiled" ;;
            native) echo "runtime compiled" ;;
            cia) printf 'dummy-cia-content' > "$build_dir/p8vc-game.cia" ;;
            game) printf 'dummy-3dsx-content' > "$build_dir/p8vc-game.3dsx" ;;
            *) echo "unknown target: $target" >&2; exit 1 ;;
        esac
    done
    exit 0
fi
echo "unknown command: $cmd" >&2
exit 1
)P8VCSCRIPT");
    return writeBytes(path, script, true) ? path : QString();
}

bool waitFor(const std::function<bool()>& predicate, int timeoutMs = 8000)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        if (predicate()) {
            return true;
        }
        QTest::qWait(20);
    }
    return predicate();
}

QString textOf(MainWindow& window, const char* name)
{
    auto* edit = window.findChild<QLineEdit*>(QString::fromLatin1(name));
    return edit ? edit->text() : QString();
}

void setTextOf(MainWindow& window, const char* name, const QString& text)
{
    auto* edit = window.findChild<QLineEdit*>(QString::fromLatin1(name));
    if (edit) {
        edit->setText(text);
    }
}

QString logOf(MainWindow& window)
{
    auto* log = window.findChild<QPlainTextEdit*>(QStringLiteral("logEdit"));
    return log ? log->toPlainText() : QString();
}

bool clickButton(MainWindow& window, const char* name)
{
    auto* button = window.findChild<QPushButton*>(QString::fromLatin1(name));
    if (!button || !button->isEnabled()) {
        return false;
    }
    button->click();
    return true;
}

} // namespace

void TestUi::init()
{
    qunsetenv("FAKE_MESON_LOG");
    qunsetenv("FAKE_MESON_FAIL_AT");
    qunsetenv("FAKE_MESON_FAIL_MESSAGE");
    qunsetenv("FAKE_MESON_SLOW_TARGET");
    qunsetenv("FAKE_MESON_SLOW_PID_FILE");
    qunsetenv("FAKE_CART_INFO_LOG");
    qunsetenv("FAKE_CART_INFO_SLEEP");
    QSettings settings;
    settings.clear();
    settings.sync();
}

void TestUi::cleanup()
{
    qunsetenv("FAKE_MESON_LOG");
    qunsetenv("FAKE_MESON_FAIL_AT");
    qunsetenv("FAKE_MESON_FAIL_MESSAGE");
    qunsetenv("FAKE_MESON_SLOW_TARGET");
    qunsetenv("FAKE_MESON_SLOW_PID_FILE");
    qunsetenv("FAKE_CART_INFO_LOG");
    qunsetenv("FAKE_CART_INFO_SLEEP");
}

void TestUi::initialFormAndPrototypeBehaviors()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    QVERIFY(writeCart(repoRoot, QStringLiteral("carts/stdlib.p8")));
    QVERIFY(writeCart(repoRoot, QStringLiteral("carts/other_game.p8")));

    BuilderArgs args;
    args.repoRoot = repoRoot;
    args.cart = QStringLiteral("carts/stdlib.p8");
    args.format = QStringLiteral("cia");
    MainWindow window(args);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QCOMPARE(window.windowTitle(), QStringLiteral("P8VC Builder - Nintendo 3DS"));
    QCOMPARE(window.size(), QSize(680, 515));
    QCOMPARE(window.findChild<QGroupBox*>(QStringLiteral("filesGroup"))->title(), QStringLiteral("Files"));
    QCOMPARE(window.findChild<QGroupBox*>(QStringLiteral("gameGroup"))->title(), QStringLiteral("Game information"));
    QCOMPARE(window.findChild<QGroupBox*>(QStringLiteral("packageGroup"))->title(), QStringLiteral("Package"));
    QCOMPARE(textOf(window, "titleEdit"), QStringLiteral("Stdlib"));
    QCOMPARE(textOf(window, "publisherEdit"), QStringLiteral("P8VC"));
    QCOMPARE(textOf(window, "internalTitleEdit"), QStringLiteral("P8VCGame"));
    QCOMPARE(textOf(window, "productCodeEdit"), QStringLiteral("P8VG"));
    QCOMPARE(textOf(window, "uniqueIdEdit"), QStringLiteral("0xF8C73"));
    QVERIFY(window.findChild<QCheckBox*>(QStringLiteral("ciaCheck"))->isChecked());
    QVERIFY(!window.findChild<QCheckBox*>(QStringLiteral("homebrewCheck"))->isChecked());
    QVERIFY(window.findChild<QPushButton*>(QStringLiteral("buildButton"))->isEnabled());
    QVERIFY(!window.findChild<QPushButton*>(QStringLiteral("cancelButton"))->isEnabled());
    QVERIFY(window.findChild<QLineEdit*>(QStringLiteral("buildDirEdit")) == nullptr);
    QVERIFY(window.findChild<QPushButton*>(QStringLiteral("browseBuildDirButton")) == nullptr);
    QVERIFY(window.findChild<QPushButton*>(QStringLiteral("openFolderButton")) == nullptr);
    QVERIFY(window.findChild<QAction*>(QStringLiteral("openFolderAction")) == nullptr);
    auto* saveAsButton = window.findChild<QPushButton*>(QStringLiteral("saveAsButton"));
    QVERIFY(saveAsButton != nullptr);
    QCOMPARE(saveAsButton->text(), QStringLiteral("Save as..."));
    QVERIFY(!saveAsButton->isEnabled());
    auto* saveAsAction = window.findChild<QAction*>(QStringLiteral("saveAsAction"));
    QVERIFY(saveAsAction != nullptr);
    QVERIFY(!saveAsAction->isEnabled());
    QCOMPARE(window.findChild<QProgressBar*>(QStringLiteral("progressBar"))->value(), 0);
    QCOMPARE(window.statusBar()->currentMessage(), QStringLiteral("Ready"));
    QCOMPARE(window.findChild<QLabel*>(QStringLiteral("elapsedLabel"))->text(), QStringLiteral("Elapsed  00:00"));
    QVERIFY(logOf(window).contains(QStringLiteral("Project: %1").arg(repoRoot)));
    QVERIFY(logOf(window).contains(QStringLiteral("Build engine: standalone")));
    QVERIFY(logOf(window).contains(QStringLiteral("no Meson or Toolbx required")));

    QCOMPARE(window.findChild<QAction*>(QStringLiteral("openCartAction"))->shortcut(), QKeySequence(QStringLiteral("Ctrl+O")));
    QCOMPARE(window.findChild<QAction*>(QStringLiteral("buildAction"))->shortcut(), QKeySequence(Qt::Key_F5));
    QCOMPARE(window.findChild<QAction*>(QStringLiteral("cancelAction"))->shortcut(), QKeySequence(Qt::Key_Escape));
    QCOMPARE(window.findChild<QAction*>(QStringLiteral("saveLogAction"))->shortcut(), QKeySequence(QStringLiteral("Ctrl+S")));
    QCOMPARE(window.findChild<QAction*>(QStringLiteral("clearLogAction"))->shortcut(), QKeySequence(QStringLiteral("Ctrl+L")));

    setTextOf(window, "cartEdit", QStringLiteral("carts/other_game.p8"));
    QCOMPARE(textOf(window, "titleEdit"), QStringLiteral("Other Game"));
    auto* titleEdit = window.findChild<QLineEdit*>(QStringLiteral("titleEdit"));
    titleEdit->setFocus();
    titleEdit->selectAll();
    QTest::keyClicks(titleEdit, QStringLiteral("Manual Title"));
    QCOMPARE(textOf(window, "titleEdit"), QStringLiteral("Manual Title"));
    setTextOf(window, "cartEdit", QStringLiteral("carts/stdlib.p8"));
    QCOMPARE(textOf(window, "titleEdit"), QStringLiteral("Manual Title"));

    window.findChild<QCheckBox*>(QStringLiteral("ciaCheck"))->setChecked(false);
    window.findChild<QCheckBox*>(QStringLiteral("homebrewCheck"))->setChecked(false);
    QVERIFY(clickButton(window, "buildButton"));
    QVERIFY(logOf(window).contains(QStringLiteral("Select CIA or 3DSX.")));
    QVERIFY(!window.isRunning());
    QVERIFY(window.findChild<QPushButton*>(QStringLiteral("buildButton"))->isEnabled());

    window.findChild<QCheckBox*>(QStringLiteral("ciaCheck"))->setChecked(true);
    setTextOf(window, "cartEdit", QStringLiteral("carts/missing.p8"));
    QVERIFY(clickButton(window, "buildButton"));
    QVERIFY(logOf(window).contains(QStringLiteral("Select an existing .p8 or .png cartridge.")));
    QVERIFY(!window.isRunning());

    window.findChild<QAction*>(QStringLiteral("clearLogAction"))->trigger();
    QVERIFY(window.findChild<QPlainTextEdit*>(QStringLiteral("logEdit"))->toPlainText().isEmpty());
}

void TestUi::customAssetsBuildAndExportIntegration()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    QVERIFY(writeCart(repoRoot, QStringLiteral("carts/demo.p8")));
    const QString fakeMeson = writeFakeMesonScript(temp.path());
    QVERIFY(!fakeMeson.isEmpty());
    const QString mesonLog = QDir(temp.path()).filePath(QStringLiteral("fake-meson.log"));
    qputenv("FAKE_MESON_LOG", mesonLog.toUtf8());

    QVERIFY(makeIconPng(repoRoot + QStringLiteral("/assets/icon.png")));
    const QString iconsDir = repoRoot + QStringLiteral("/assets/icons");
    makeBclim(iconsDir + QStringLiteral("/icon_resume_00.bclim"), 32);
    makeBclim(iconsDir + QStringLiteral("/icon_reset_00.bclim"), 64);
    makeBclim(iconsDir + QStringLiteral("/icon_save_00.bclim"), 64);
    const QString audioDir = repoRoot + QStringLiteral("/assets/audio");
    const QStringList audioNames = { QStringLiteral("menu_open.pcm"), QStringLiteral("menu_move.pcm"),
                                     QStringLiteral("menu_accept.pcm"), QStringLiteral("menu_back.pcm"),
                                     QStringLiteral("menu_dialog.pcm") };
    for (const QString& name : audioNames) {
        writePcm(audioDir + QLatin1Char('/') + name, 128);
    }

    QTemporaryDir saveTemp;
    QVERIFY(saveTemp.isValid());
    const QString saveDir = saveTemp.path();

    BuilderArgs args;
    args.repoRoot = repoRoot;
    args.cart = QStringLiteral("carts/demo.p8");
    args.format = QStringLiteral("both");
    args.buildOptions.standalone = false;
    args.buildOptions.mesonProgram = fakeMeson;
    args.buildOptions.runEnvironmentPreflight = false;
    MainWindow window(args);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QStringList suggestedPaths;
    QStringList pendingSaves;
    pendingSaves << QDir(saveDir).filePath(QStringLiteral("Demo CIA.cia"))
                 << QDir(saveDir).filePath(QStringLiteral("Demo DSX.3dsx"));
    window.setSaveFilePrompt([&](const QString&, const QString& suggestedPath, const QString&) {
        suggestedPaths.append(suggestedPath);
        return pendingSaves.isEmpty() ? QString() : pendingSaves.takeFirst();
    });

    bool dialogHandled = false;
    QTimer::singleShot(0, &window, [&]() {
        auto* dialog = QApplication::activeModalWidget();
        if (!dialog || !dialog->findChild<QLineEdit*>(QStringLiteral("assetIconEdit"))) {
            return;
        }
        dialog->findChild<QLineEdit*>(QStringLiteral("assetIconEdit"))
            ->setText(QStringLiteral("assets/icon.png"));
        dialog->findChild<QLineEdit*>(QStringLiteral("assetMenuIconsEdit"))
            ->setText(QStringLiteral("assets/icons"));
        dialog->findChild<QLineEdit*>(QStringLiteral("assetMenuAudioEdit"))
            ->setText(QStringLiteral("assets/audio"));
        dialog->findChild<QCheckBox*>(QStringLiteral("vcBannerCheck"))->setChecked(true);
        auto* box = dialog->findChild<QDialogButtonBox*>();
        if (box) {
            box->button(QDialogButtonBox::Ok)->click();
        }
        dialogHandled = true;
    });
    window.findChild<QPushButton*>(QStringLiteral("customAssetsButton"))->click();
    QVERIFY(dialogHandled);

    QSignalSpy finishedSpy(window.controller(), &BuildController::finished);
    QVERIFY(clickButton(window, "buildButton"));
    QVERIFY(window.isRunning());
    QVERIFY(!window.findChild<QGroupBox*>(QStringLiteral("filesGroup"))->isEnabled());
    QVERIFY(!window.findChild<QPushButton*>(QStringLiteral("customAssetsButton"))->isEnabled());
    QVERIFY(window.findChild<QPushButton*>(QStringLiteral("cancelButton"))->isEnabled());
    QVERIFY(waitFor([&]() { return finishedSpy.count() >= 1 && !window.isRunning(); }));
    QCOMPARE(finishedSpy.count(), 1);
    const BuildResult result = window.controller()->lastResult();
    QVERIFY2(result.success, qPrintable(result.errorSummary));

    const QString log = logOf(window);
    QVERIFY2(log.contains(QStringLiteral("Build complete. Demo.cia, Demo.3dsx")), qPrintable(log));
    QVERIFY(log.contains(QStringLiteral("Saved:")));
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("Build complete.")));
    QCOMPARE(window.findChild<QProgressBar*>(QStringLiteral("progressBar"))->value(), 7);
    QVERIFY(window.findChild<QPushButton*>(QStringLiteral("buildButton"))->isEnabled());
    QVERIFY(!window.findChild<QPushButton*>(QStringLiteral("cancelButton"))->isEnabled());
    QVERIFY(window.findChild<QGroupBox*>(QStringLiteral("filesGroup"))->isEnabled());
    QVERIFY(window.findChild<QPushButton*>(QStringLiteral("saveAsButton"))->isEnabled());
    QVERIFY(window.findChild<QAction*>(QStringLiteral("saveAsAction"))->isEnabled());

    QCOMPARE(suggestedPaths.size(), 2);
    QCOMPARE(QFileInfo(suggestedPaths.at(0)).fileName(), QStringLiteral("Demo.cia"));
    QCOMPARE(QFileInfo(suggestedPaths.at(1)).fileName(), QStringLiteral("Demo.3dsx"));
    const QString savedCia = QDir(saveDir).filePath(QStringLiteral("Demo CIA.cia"));
    const QString savedDsx = QDir(saveDir).filePath(QStringLiteral("Demo DSX.3dsx"));
    QCOMPARE(readBytes(savedCia), QByteArrayLiteral("dummy-cia-content"));
    QCOMPARE(readBytes(savedDsx), QByteArrayLiteral("dummy-3dsx-content"));
    verifySavedPermissions(savedCia);
    verifySavedPermissions(savedDsx);

    const QString exportedCia = QDir(result.outputDirectory).filePath(QStringLiteral("Demo.cia"));
    const QString exportedDsx = QDir(result.outputDirectory).filePath(QStringLiteral("Demo.3dsx"));
    QVERIFY2(QFileInfo(exportedCia).isFile() && QFileInfo(exportedCia).size() > 0, qPrintable(exportedCia));
    QVERIFY2(QFileInfo(exportedDsx).isFile() && QFileInfo(exportedDsx).size() > 0, qPrintable(exportedDsx));
    QVERIFY(QFileInfo(QDir(result.buildDirectory).filePath(QStringLiteral("p8vc-game.cia"))).isFile());
    QVERIFY(QFileInfo(QDir(result.buildDirectory).filePath(QStringLiteral("p8vc-game.3dsx"))).isFile());
    QVERIFY(QFileInfo(result.buildDirectory).isDir());

    QFile mesonFile(mesonLog);
    QVERIFY(mesonFile.open(QIODevice::ReadOnly));
    const QStringList calls = QString::fromUtf8(mesonFile.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    mesonFile.close();
    QCOMPARE(calls.size(), 4);
    QVERIFY2(calls.at(0).contains(QStringLiteral("-Dcart=carts/demo.p8")), qPrintable(calls.at(0)));
    QVERIFY(calls.at(0).contains(QStringLiteral("-Dgame_title=Demo")));
    QVERIFY(calls.at(0).contains(QStringLiteral("-Dgame_publisher=P8VC")));
    QVERIFY(calls.at(0).contains(QStringLiteral("-Dgame_internal_title=P8VCGame")));
    QVERIFY(calls.at(0).contains(QStringLiteral("-Dgame_product_code=P8VG")));
    QVERIFY(calls.at(0).contains(QStringLiteral("-Dgame_unique_id=0xF8C73")));
    QVERIFY(calls.at(0).contains(QStringLiteral("-Dgame_icon=assets/icon.png")));
    QVERIFY(calls.at(0).contains(QStringLiteral("-Dmenu_icons=assets/icons")));
    QVERIFY(calls.at(0).contains(QStringLiteral("-Dmenu_audio=assets/audio")));
    QVERIFY(calls.at(0).contains(QStringLiteral("-Dvc_candidate=true")));
    QVERIFY(calls.at(0).contains(QStringLiteral("-Dcia_title=")));
    QVERIFY(calls.at(1).endsWith(QStringLiteral("game-cart")));
    QVERIFY(calls.at(2).endsWith(QStringLiteral("native")));
    QVERIFY(calls.at(3).contains(QStringLiteral("cia")));
    QVERIFY(calls.at(3).contains(QStringLiteral("game")));
    QVERIFY(window.findChild<QLabel*>(QStringLiteral("elapsedLabel"))->text().startsWith(QStringLiteral("Elapsed  ")));
}

void TestUi::savePromptSuggestsTitleAndRemembersFolder()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    QVERIFY(writeCart(repoRoot, QStringLiteral("carts/demo.p8")));
    const QString fakeMeson = writeFakeMesonScript(temp.path());
    QVERIFY(!fakeMeson.isEmpty());
    QTemporaryDir saveTemp;
    QVERIFY(saveTemp.isValid());
    const QString saveDir = QDir(saveTemp.path()).absolutePath();

    BuilderArgs args;
    args.repoRoot = repoRoot;
    args.cart = QStringLiteral("carts/demo.p8");
    args.format = QStringLiteral("cia");
    args.buildOptions.standalone = false;
    args.buildOptions.mesonProgram = fakeMeson;
    args.buildOptions.runEnvironmentPreflight = false;
    MainWindow window(args);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    setTextOf(window, "titleEdit", QStringLiteral("A/B:C"));

    QStringList suggestedPaths;
    QString destination = QDir(saveDir).filePath(QStringLiteral("chosen without extension"));
    window.setSaveFilePrompt([&](const QString&, const QString& suggestedPath, const QString&) {
        suggestedPaths.append(suggestedPath);
        return destination;
    });

    QSignalSpy finishedSpy(window.controller(), &BuildController::finished);
    QVERIFY(clickButton(window, "buildButton"));
    QVERIFY(waitFor([&]() { return finishedSpy.count() >= 1 && !window.isRunning(); }));
    const BuildResult firstResult = window.controller()->lastResult();
    QVERIFY2(firstResult.success, qPrintable(firstResult.errorSummary));
    QCOMPARE(suggestedPaths.size(), 1);
    BuildProfile expectedProfile = BuildProfile::create(PackageMode::SelectedCart);
    expectedProfile.displayTitle = QStringLiteral("A/B:C");
    const QString expectedName = ArtifactExporter::suggestedFileName(expectedProfile, QStringLiteral("cia"));
    const QFileInfo firstSuggestion(suggestedPaths.at(0));
    QCOMPARE(firstSuggestion.fileName(), expectedName);
    QVERIFY(firstSuggestion.fileName().endsWith(QStringLiteral(".cia")));
    QCOMPARE(QDir(firstSuggestion.absolutePath()).absolutePath(), expectedInitialSaveDir());
    const QString savedFirst = destination + QStringLiteral(".cia");
    QVERIFY(QFileInfo(savedFirst).isFile());
    QCOMPARE(readBytes(savedFirst), QByteArrayLiteral("dummy-cia-content"));
    verifySavedPermissions(savedFirst);

    QSettings settings;
    QCOMPARE(settings.value(QStringLiteral("lastSaveFolder")).toString(), QDir(saveDir).absolutePath());

    finishedSpy.clear();
    destination = QDir(saveDir).filePath(QStringLiteral("second.cia"));
    QVERIFY(clickButton(window, "buildButton"));
    QVERIFY(waitFor([&]() { return finishedSpy.count() >= 1 && !window.isRunning(); }));
    QCOMPARE(suggestedPaths.size(), 2);
    const QFileInfo secondSuggestion(suggestedPaths.at(1));
    QCOMPARE(secondSuggestion.fileName(), expectedName);
    QCOMPARE(QDir(secondSuggestion.absolutePath()).absolutePath(), QDir(saveDir).absolutePath());
    QVERIFY(QFileInfo(destination).isFile());
    QCOMPARE(readBytes(destination), QByteArrayLiteral("dummy-cia-content"));
}

void TestUi::cancelSaveKeepsPackageAndSaveAsSaves()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    QVERIFY(writeCart(repoRoot, QStringLiteral("carts/demo.p8")));
    const QString fakeMeson = writeFakeMesonScript(temp.path());
    QVERIFY(!fakeMeson.isEmpty());
    QTemporaryDir destTemp;
    QVERIFY(destTemp.isValid());
    const QString destDir = QDir(destTemp.path()).absolutePath();

    BuilderArgs args;
    args.repoRoot = repoRoot;
    args.cart = QStringLiteral("carts/demo.p8");
    args.format = QStringLiteral("cia");
    args.buildOptions.standalone = false;
    args.buildOptions.mesonProgram = fakeMeson;
    args.buildOptions.runEnvironmentPreflight = false;
    MainWindow window(args);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    int promptCount = 0;
    QString promptResult;
    QStringList suggestions;
    window.setSaveFilePrompt([&](const QString&, const QString& suggestedPath, const QString&) {
        ++promptCount;
        suggestions.append(suggestedPath);
        return promptResult;
    });

    QSignalSpy finishedSpy(window.controller(), &BuildController::finished);
    QVERIFY(clickButton(window, "buildButton"));
    QVERIFY(waitFor([&]() { return finishedSpy.count() >= 1 && !window.isRunning(); }));
    const BuildResult result = window.controller()->lastResult();
    QVERIFY2(result.success, qPrintable(result.errorSummary));
    QCOMPARE(result.artifacts.size(), 1);
    const QString sourcePath = result.artifacts.first().outputPath;
    QVERIFY(QFileInfo(sourcePath).isFile());
    QCOMPARE(readBytes(sourcePath), QByteArrayLiteral("dummy-cia-content"));
    QCOMPARE(promptCount, 1);
    QVERIFY(!window.isRunning());
    const QString log = logOf(window);
    QVERIFY2(log.contains(QStringLiteral("Build complete.")), qPrintable(log));
    QVERIFY2(log.contains(QStringLiteral("Save canceled")), qPrintable(log));
    auto* saveAsButton = window.findChild<QPushButton*>(QStringLiteral("saveAsButton"));
    QVERIFY(saveAsButton != nullptr);
    QVERIFY(saveAsButton->isEnabled());
    auto* saveAsAction = window.findChild<QAction*>(QStringLiteral("saveAsAction"));
    QVERIFY(saveAsAction != nullptr);
    QVERIFY(saveAsAction->isEnabled());

    promptResult = QDir(destDir).filePath(QStringLiteral("saved by button"));
    QVERIFY(clickButton(window, "saveAsButton"));
    QCOMPARE(promptCount, 2);
    QCOMPARE(QFileInfo(suggestions.at(1)).fileName(), QStringLiteral("Demo.cia"));
    const QString savedByButton = QDir(destDir).filePath(QStringLiteral("saved by button.cia"));
    QVERIFY(QFileInfo(savedByButton).isFile());
    QCOMPARE(readBytes(savedByButton), QByteArrayLiteral("dummy-cia-content"));
    verifySavedPermissions(savedByButton);
    QVERIFY(logOf(window).contains(QStringLiteral("Saved:")));
    QVERIFY(QFileInfo(sourcePath).isFile());
    QVERIFY(saveAsButton->isEnabled());
    QVERIFY(saveAsAction->isEnabled());

    // Adding the extension must not silently replace an existing file.
    QVERIFY(writeBytes(savedByButton, QByteArrayLiteral("precious")));
    int replaceQuestions = 0;
    QString replacePath;
    window.setReplacePrompt([&](const QString& path) {
        ++replaceQuestions;
        replacePath = path;
        promptResult.clear(); // The user then cancels the reopened dialog.
        return false;
    });
    QVERIFY(clickButton(window, "saveAsButton"));
    QCOMPARE(replaceQuestions, 1);
    QCOMPARE(replacePath, savedByButton);
    QCOMPARE(promptCount, 4);
    QCOMPARE(readBytes(savedByButton), QByteArrayLiteral("precious"));
    promptResult = QDir(destDir).filePath(QStringLiteral("saved by button"));
    window.setReplacePrompt([](const QString&) { return true; });
    QVERIFY(clickButton(window, "saveAsButton"));
    QCOMPARE(promptCount, 5);
    QCOMPARE(readBytes(savedByButton), QByteArrayLiteral("dummy-cia-content"));

    promptResult = QDir(destDir).filePath(QStringLiteral("from action.cia"));
    saveAsAction->trigger();
    QCOMPARE(promptCount, 6);
    QCOMPARE(QDir(QFileInfo(suggestions.last()).absolutePath()).absolutePath(), QDir(destDir).absolutePath());
    const QString savedByAction = QDir(destDir).filePath(QStringLiteral("from action.cia"));
    QVERIFY(QFileInfo(savedByAction).isFile());
    QCOMPARE(readBytes(savedByAction), QByteArrayLiteral("dummy-cia-content"));
    verifySavedPermissions(savedByAction);
}

void TestUi::bothFormatsPromptAndSaveSeparately()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    QVERIFY(writeCart(repoRoot, QStringLiteral("carts/demo.p8")));
    const QString fakeMeson = writeFakeMesonScript(temp.path());
    QVERIFY(!fakeMeson.isEmpty());
    QTemporaryDir saveTemp;
    QVERIFY(saveTemp.isValid());
    const QString saveDir = QDir(saveTemp.path()).absolutePath();

    BuilderArgs args;
    args.repoRoot = repoRoot;
    args.cart = QStringLiteral("carts/demo.p8");
    args.format = QStringLiteral("both");
    args.buildOptions.standalone = false;
    args.buildOptions.mesonProgram = fakeMeson;
    args.buildOptions.runEnvironmentPreflight = false;
    MainWindow window(args);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QStringList suggestions;
    QStringList responses;
    responses << QDir(saveDir).filePath(QStringLiteral("Saved CIA"))
              << QDir(saveDir).filePath(QStringLiteral("Saved DSX.3dsx"));
    window.setSaveFilePrompt([&](const QString&, const QString& suggestedPath, const QString&) {
        suggestions.append(suggestedPath);
        return responses.isEmpty() ? QString() : responses.takeFirst();
    });

    QSignalSpy finishedSpy(window.controller(), &BuildController::finished);
    QVERIFY(clickButton(window, "buildButton"));
    QVERIFY(waitFor([&]() { return finishedSpy.count() >= 1 && !window.isRunning(); }));
    const BuildResult result = window.controller()->lastResult();
    QVERIFY2(result.success, qPrintable(result.errorSummary));
    QCOMPARE(suggestions.size(), 2);
    QCOMPARE(QFileInfo(suggestions.at(0)).fileName(), QStringLiteral("Demo.cia"));
    QCOMPARE(QFileInfo(suggestions.at(1)).fileName(), QStringLiteral("Demo.3dsx"));
    const QString savedCia = QDir(saveDir).filePath(QStringLiteral("Saved CIA.cia"));
    const QString savedDsx = QDir(saveDir).filePath(QStringLiteral("Saved DSX.3dsx"));
    QVERIFY(QFileInfo(savedCia).isFile());
    QVERIFY(QFileInfo(savedDsx).isFile());
    QCOMPARE(readBytes(savedCia), QByteArrayLiteral("dummy-cia-content"));
    QCOMPARE(readBytes(savedDsx), QByteArrayLiteral("dummy-3dsx-content"));
    verifySavedPermissions(savedCia);
    verifySavedPermissions(savedDsx);
    QVERIFY(window.findChild<QPushButton*>(QStringLiteral("saveAsButton"))->isEnabled());
}

void TestUi::saveFailureReportsAndKeepsPackageForRetry()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    QVERIFY(writeCart(repoRoot, QStringLiteral("carts/demo.p8")));
    const QString fakeMeson = writeFakeMesonScript(temp.path());
    QVERIFY(!fakeMeson.isEmpty());
    QTemporaryDir destTemp;
    QVERIFY(destTemp.isValid());
    const QString destDir = QDir(destTemp.path()).absolutePath();

    BuilderArgs args;
    args.repoRoot = repoRoot;
    args.cart = QStringLiteral("carts/demo.p8");
    args.format = QStringLiteral("cia");
    args.buildOptions.standalone = false;
    args.buildOptions.mesonProgram = fakeMeson;
    args.buildOptions.runEnvironmentPreflight = false;
    MainWindow window(args);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    const QString badDestination = QDir(destDir).filePath(QStringLiteral("missing/subdir/Game.cia"));
    QString promptResult = badDestination;
    QStringList messages;
    window.setSaveFilePrompt([&](const QString&, const QString&, const QString&) {
        return promptResult;
    });
    window.setMessageReporter([&](const QString& title, const QString& text) {
        messages.append(title + QStringLiteral(": ") + text);
    });

    QSignalSpy finishedSpy(window.controller(), &BuildController::finished);
    QVERIFY(clickButton(window, "buildButton"));
    QVERIFY(waitFor([&]() { return finishedSpy.count() >= 1 && !window.isRunning(); }));
    const BuildResult result = window.controller()->lastResult();
    QVERIFY2(result.success, qPrintable(result.errorSummary));
    QCOMPARE(result.artifacts.size(), 1);
    const QString sourcePath = result.artifacts.first().outputPath;
    QVERIFY(QFileInfo(sourcePath).isFile());
    QCOMPARE(readBytes(sourcePath), QByteArrayLiteral("dummy-cia-content"));
    QVERIFY(!QFileInfo(badDestination).exists());
    QCOMPARE(messages.size(), 1);
    QVERIFY2(messages.first().contains(QStringLiteral("Could not save")), qPrintable(messages.first()));
    QVERIFY2(messages.first().contains(badDestination), qPrintable(messages.first()));
    const QString log = logOf(window);
    QVERIFY2(log.contains(QStringLiteral("Could not save")), qPrintable(log));
    QVERIFY(log.contains(badDestination));
    auto* saveAsButton = window.findChild<QPushButton*>(QStringLiteral("saveAsButton"));
    QVERIFY(saveAsButton != nullptr);
    QVERIFY(saveAsButton->isEnabled());
    QVERIFY(QFileInfo(sourcePath).isFile());

    const QString retryDestination = QDir(destDir).filePath(QStringLiteral("Retry.cia"));
    QVERIFY(writeBytes(retryDestination, QByteArrayLiteral("previous contents")));
    promptResult = retryDestination;
    QVERIFY(clickButton(window, "saveAsButton"));
    QCOMPARE(messages.size(), 1);
    QVERIFY(QFileInfo(retryDestination).isFile());
    QCOMPARE(readBytes(retryDestination), QByteArrayLiteral("dummy-cia-content"));
    verifySavedPermissions(retryDestination);
    QVERIFY(logOf(window).contains(QStringLiteral("Saved:")));
    QVERIFY(saveAsButton->isEnabled());
}

void TestUi::temporaryBuildDirectoryLifecycle()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    QVERIFY(writeCart(repoRoot, QStringLiteral("carts/life.p8")));
    const QString fakeMeson = writeFakeMesonScript(temp.path());
    QVERIFY(!fakeMeson.isEmpty());
    QTemporaryDir saveTemp;
    QVERIFY(saveTemp.isValid());
    const QString saveDir = QDir(saveTemp.path()).absolutePath();

    QString tempRoot;
    {
        BuilderArgs args;
        args.repoRoot = repoRoot;
        args.cart = QStringLiteral("carts/life.p8");
        args.format = QStringLiteral("cia");
        args.buildOptions.standalone = false;
        args.buildOptions.mesonProgram = fakeMeson;
        args.buildOptions.runEnvironmentPreflight = false;
        MainWindow window(args);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QString promptResult;
        window.setSaveFilePrompt([&](const QString&, const QString&, const QString&) {
            return promptResult;
        });

        QSignalSpy finishedSpy(window.controller(), &BuildController::finished);
        QVERIFY(clickButton(window, "buildButton"));
        QVERIFY(waitFor([&]() { return finishedSpy.count() >= 1 && !window.isRunning(); }));
        const BuildResult firstResult = window.controller()->lastResult();
        QVERIFY2(firstResult.success, qPrintable(firstResult.errorSummary));
        const QString firstBuildDir = firstResult.buildDirectory;
        tempRoot = QFileInfo(firstBuildDir).absolutePath();
        QVERIFY2(QDir(tempRoot).dirName().startsWith(QStringLiteral("p8vc-builder-")),
                 qPrintable(tempRoot));
        QVERIFY(QFileInfo(firstBuildDir).isDir());
        QVERIFY(QFileInfo(QDir(tempRoot).filePath(QStringLiteral("output"))).isDir());

        finishedSpy.clear();
        promptResult = QDir(saveDir).filePath(QStringLiteral("Life.cia"));
        QVERIFY(clickButton(window, "buildButton"));
        const QString secondBuildDir = window.controller()->currentBuildDir();
        QVERIFY2(!QFileInfo::exists(tempRoot), qPrintable(tempRoot));
        QVERIFY(secondBuildDir != firstBuildDir);
        tempRoot = QFileInfo(secondBuildDir).absolutePath();
        QVERIFY(QDir(tempRoot).dirName().startsWith(QStringLiteral("p8vc-builder-")));
        QVERIFY(QFileInfo(tempRoot).isDir());
        QVERIFY(waitFor([&]() { return finishedSpy.count() >= 1 && !window.isRunning(); }));
        QVERIFY(window.controller()->lastResult().success);
        QVERIFY(QFileInfo(QDir(saveDir).filePath(QStringLiteral("Life.cia"))).isFile());
    }
    QVERIFY2(!QFileInfo::exists(tempRoot), qPrintable(tempRoot));

    QString failedRoot;
    {
        BuilderArgs args;
        args.repoRoot = repoRoot;
        args.cart = QStringLiteral("carts/life.p8");
        args.format = QStringLiteral("cia");
        MainWindow window(args);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.setSaveFilePrompt([](const QString&, const QString&, const QString&) {
            return QString();
        });
        QSignalSpy finishedSpy(window.controller(), &BuildController::finished);
        QVERIFY(clickButton(window, "buildButton"));
        QVERIFY(waitFor([&]() { return finishedSpy.count() >= 1 && !window.isRunning(); }));
        const BuildResult failedResult = window.controller()->lastResult();
        QVERIFY(!failedResult.success);
        QVERIFY(failedResult.finalPhase == BuildPhase::Failed);
        failedRoot = QFileInfo(failedResult.buildDirectory).absolutePath();
        QVERIFY2(QDir(failedRoot).dirName().startsWith(QStringLiteral("p8vc-builder-")),
                 qPrintable(failedRoot));
        QVERIFY2(!QFileInfo::exists(failedRoot), qPrintable(failedRoot));
        QVERIFY(!window.findChild<QPushButton*>(QStringLiteral("saveAsButton"))->isEnabled());
    }
    QVERIFY(!QFileInfo::exists(failedRoot));
}

void TestUi::closingDuringBuildCancelsCleanly()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    QVERIFY(writeCart(repoRoot, QStringLiteral("carts/slowclose.p8")));
    const QString fakeMeson = writeFakeMesonScript(temp.path());
    QVERIFY(!fakeMeson.isEmpty());
    const QString slowPid = QDir(temp.path()).filePath(QStringLiteral("slow-close.pid"));
    qputenv("FAKE_MESON_SLOW_TARGET", "game-cart");
    qputenv("FAKE_MESON_SLOW_PID_FILE", slowPid.toUtf8());

    BuilderArgs args;
    args.repoRoot = repoRoot;
    args.cart = QStringLiteral("carts/slowclose.p8");
    args.format = QStringLiteral("cia");
    args.buildOptions.standalone = false;
    args.buildOptions.mesonProgram = fakeMeson;
    args.buildOptions.runEnvironmentPreflight = false;
    args.buildOptions.cancelGraceMs = 300;
    MainWindow window(args);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    int promptCount = 0;
    window.setSaveFilePrompt([&](const QString&, const QString&, const QString&) {
        ++promptCount;
        return QString();
    });

    QSignalSpy finishedSpy(window.controller(), &BuildController::finished);
    QVERIFY(clickButton(window, "buildButton"));
    QVERIFY(window.isRunning());
    QVERIFY(waitFor([&]() {
        return QFileInfo(slowPid).size() > 0 && window.controller()->isRunning();
    }, 5000));
    const QString buildDir = window.controller()->currentBuildDir();
    const QString tempRoot = QFileInfo(buildDir).absolutePath();
    window.close();
    QVERIFY(waitFor([&]() {
        return finishedSpy.count() >= 1 && !window.isRunning() && !window.isVisible();
    }, 6000));
    QVERIFY(window.controller()->lastResult().finalPhase == BuildPhase::Canceled);
    QCOMPARE(promptCount, 0);
    QVERIFY(!QFileInfo::exists(buildDir + QStringLiteral(".p8vc-builder.lock")));
    QVERIFY(!QFileInfo::exists(tempRoot));
}

void TestUi::explicitBuildDirStillExportsToOutput()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    QVERIFY(writeCart(repoRoot, QStringLiteral("carts/demo.p8")));
    const QString fakeMeson = writeFakeMesonScript(temp.path());
    QVERIFY(!fakeMeson.isEmpty());

    BuilderArgs args;
    args.repoRoot = repoRoot;
    args.cart = QStringLiteral("carts/demo.p8");
    args.buildDir = QStringLiteral("build/explicit");
    args.format = QStringLiteral("cia");
    args.buildOptions.standalone = false;
    args.buildOptions.mesonProgram = fakeMeson;
    args.buildOptions.runEnvironmentPreflight = false;
    MainWindow window(args);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QStringList suggestions;
    window.setSaveFilePrompt([&](const QString&, const QString& suggestedPath, const QString&) {
        suggestions.append(suggestedPath);
        return QString();
    });

    QSignalSpy finishedSpy(window.controller(), &BuildController::finished);
    QVERIFY(clickButton(window, "buildButton"));
    QVERIFY(waitFor([&]() { return finishedSpy.count() >= 1 && !window.isRunning(); }));
    const BuildResult result = window.controller()->lastResult();
    QVERIFY2(result.success, qPrintable(result.errorSummary));
    const QString expectedBuildDir = QDir::cleanPath(QDir(repoRoot).filePath(QStringLiteral("build/explicit")));
    const QString expectedOutputDir = QDir::cleanPath(QDir(expectedBuildDir).filePath(QStringLiteral("output")));
    QCOMPARE(QDir(result.buildDirectory).absolutePath(), QDir(expectedBuildDir).absolutePath());
    QCOMPARE(QDir(result.outputDirectory).absolutePath(), QDir(expectedOutputDir).absolutePath());
    const QString exportedCia = QDir(expectedOutputDir).filePath(QStringLiteral("Demo.cia"));
    QVERIFY(QFileInfo(exportedCia).isFile());
    QCOMPARE(readBytes(exportedCia), QByteArrayLiteral("dummy-cia-content"));
    verifySavedPermissions(exportedCia);
    QCOMPARE(suggestions.size(), 1);
    QVERIFY(logOf(window).contains(QStringLiteral("Output folder: %1").arg(result.outputDirectory)));
    QVERIFY(window.findChild<QPushButton*>(QStringLiteral("saveAsButton"))->isEnabled());

    // Rebuilding replaces the staged package instead of failing.
    finishedSpy.clear();
    QVERIFY(clickButton(window, "buildButton"));
    QVERIFY(waitFor([&]() { return finishedSpy.count() >= 1 && !window.isRunning(); }));
    QVERIFY2(window.controller()->lastResult().success,
             qPrintable(window.controller()->lastResult().errorSummary));
    QCOMPARE(suggestions.size(), 2);
}

void TestUi::cancellationAndRetryAfterCancel()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    QVERIFY(writeCart(repoRoot, QStringLiteral("carts/slow.p8")));
    const QString fakeMeson = writeFakeMesonScript(temp.path());
    QVERIFY(!fakeMeson.isEmpty());
    const QString mesonLog = QDir(temp.path()).filePath(QStringLiteral("fake-meson.log"));
    const QString slowPid = QDir(temp.path()).filePath(QStringLiteral("slow.pid"));
    qputenv("FAKE_MESON_LOG", mesonLog.toUtf8());
    qputenv("FAKE_MESON_SLOW_TARGET", "game-cart");
    qputenv("FAKE_MESON_SLOW_PID_FILE", slowPid.toUtf8());

    QTemporaryDir saveTemp;
    QVERIFY(saveTemp.isValid());
    const QString saveDir = QDir(saveTemp.path()).absolutePath();

    BuilderArgs args;
    args.repoRoot = repoRoot;
    args.cart = QStringLiteral("carts/slow.p8");
    args.format = QStringLiteral("cia");
    args.buildOptions.standalone = false;
    args.buildOptions.mesonProgram = fakeMeson;
    args.buildOptions.runEnvironmentPreflight = false;
    args.buildOptions.cancelGraceMs = 300;
    MainWindow window(args);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QStringList suggestions;
    window.setSaveFilePrompt([&](const QString&, const QString& suggestedPath, const QString&) {
        suggestions.append(suggestedPath);
        return QDir(saveDir).filePath(QStringLiteral("Slow.cia"));
    });

    QSignalSpy finishedSpy(window.controller(), &BuildController::finished);
    QVERIFY(clickButton(window, "buildButton"));
    QVERIFY(window.isRunning());
    QVERIFY(waitFor([&]() { return QFileInfo(slowPid).size() > 0 && window.controller()->isRunning(); }, 5000));
    QVERIFY(clickButton(window, "cancelButton"));
    QVERIFY(!window.findChild<QPushButton*>(QStringLiteral("cancelButton"))->isEnabled());
    QCOMPARE(window.statusBar()->currentMessage(), QStringLiteral("Canceling..."));
    QVERIFY(waitFor([&]() { return finishedSpy.count() >= 1 && !window.isRunning(); }, 6000));
    QVERIFY(window.controller()->lastResult().finalPhase == BuildPhase::Canceled);
    QVERIFY(logOf(window).contains(QStringLiteral("Build canceled.")));
    QCOMPARE(window.statusBar()->currentMessage(), QStringLiteral("Build canceled."));
    QVERIFY(window.findChild<QPushButton*>(QStringLiteral("buildButton"))->isEnabled());
    QVERIFY(!window.findChild<QPushButton*>(QStringLiteral("cancelButton"))->isEnabled());
    QVERIFY(window.findChild<QGroupBox*>(QStringLiteral("filesGroup"))->isEnabled());
    const QString buildDir = window.controller()->currentBuildDir();
    const QString canceledTempRoot = QFileInfo(buildDir).absolutePath();
    QVERIFY(!QFileInfo::exists(buildDir + QStringLiteral(".p8vc-builder.lock")));
    QVERIFY2(!QFileInfo::exists(canceledTempRoot), qPrintable(canceledTempRoot));
    QVERIFY(!window.findChild<QPushButton*>(QStringLiteral("saveAsButton"))->isEnabled());

    qunsetenv("FAKE_MESON_SLOW_TARGET");
    qunsetenv("FAKE_MESON_SLOW_PID_FILE");
    finishedSpy.clear();
    QVERIFY(clickButton(window, "buildButton"));
    QVERIFY(waitFor([&]() { return finishedSpy.count() >= 1 && !window.isRunning(); }, 8000));
    const BuildResult result = window.controller()->lastResult();
    QVERIFY2(result.success, qPrintable(result.errorSummary));
    const QString savedPath = QDir(saveDir).filePath(QStringLiteral("Slow.cia"));
    QVERIFY(QFileInfo(savedPath).isFile());
    QCOMPARE(readBytes(savedPath), QByteArrayLiteral("dummy-cia-content"));
    verifySavedPermissions(savedPath);
    QCOMPARE(suggestions.size(), 1);
    QCOMPARE(QFileInfo(suggestions.first()).fileName(), QStringLiteral("Slow.cia"));
}

void TestUi::controllerValidationFailureIsReportedInUi()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    QVERIFY(writeCart(repoRoot, QStringLiteral("carts/invalid.p8")));
    const QString fakeMeson = writeFakeMesonScript(temp.path());
    QVERIFY(!fakeMeson.isEmpty());
    const QString mesonLog = QDir(temp.path()).filePath(QStringLiteral("fake-meson.log"));
    qputenv("FAKE_MESON_LOG", mesonLog.toUtf8());

    BuilderArgs args;
    args.repoRoot = repoRoot;
    args.cart = QStringLiteral("carts/invalid.p8");
    args.format = QStringLiteral("cia");
    args.buildOptions.standalone = false;
    args.buildOptions.mesonProgram = fakeMeson;
    args.buildOptions.runEnvironmentPreflight = false;
    MainWindow window(args);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    setTextOf(window, "uniqueIdEdit", QStringLiteral("nope"));

    QSignalSpy finishedSpy(window.controller(), &BuildController::finished);
    QVERIFY(clickButton(window, "buildButton"));
    QVERIFY(waitFor([&]() { return finishedSpy.count() >= 1 && !window.isRunning(); }));
    const BuildResult result = window.controller()->lastResult();
    QVERIFY(!result.success);
    QVERIFY(result.finalPhase == BuildPhase::Failed);
    const QString log = logOf(window);
    QVERIFY2(log.contains(QStringLiteral("Validation failed")), qPrintable(log));
    QVERIFY(log.contains(QStringLiteral("Unique ID must be a hex value")));
    QVERIFY(!QFileInfo::exists(mesonLog));
    QVERIFY(window.findChild<QPushButton*>(QStringLiteral("buildButton"))->isEnabled());
    QVERIFY(window.findChild<QGroupBox*>(QStringLiteral("filesGroup"))->isEnabled());
}

void TestUi::environmentPreflightRunsOffUiThreadAndCanBeCanceled()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    QVERIFY(writeCart(repoRoot, QStringLiteral("carts/preflight.p8")));
    const QString fakeMeson = writeFakeMesonScript(temp.path());
    QVERIFY(!fakeMeson.isEmpty());
    QVERIFY(writeBytes(QDir(repoRoot).filePath(QStringLiteral("aux/ctr/probe.sh")),
                       QByteArrayLiteral("#!/usr/bin/env bash\nexit 0\n"), true));
    const QString fakeToolbox = QDir(temp.path()).filePath(QStringLiteral("slow toolbox.sh"));
    const QByteArray toolboxScript = QByteArrayLiteral(R"P8VCSLOW(#!/usr/bin/env bash
set -u
cat >/dev/null || true
sleep 0.8
printf 'P8VC_CHECK ok|DEVKITPRO|/opt/devkitpro|\n'
printf 'P8VC_CHECK ok|Pillow|ok|\n'
printf 'P8VC_CHECK ok|makerom|cached|\n'
printf 'P8VC_CHECK ok|bannertool|cached|\n'
printf 'P8VC_PROBE_DONE\n'
exit 0
)P8VCSLOW");
    QVERIFY(writeBytes(fakeToolbox, toolboxScript, true));

    BuilderArgs args;
    args.repoRoot = repoRoot;
    args.cart = QStringLiteral("carts/preflight.p8");
    args.format = QStringLiteral("cia");
    args.buildOptions.standalone = false;
    args.buildOptions.mesonProgram = fakeMeson;
    args.buildOptions.toolboxProgram = fakeToolbox;
    args.buildOptions.runEnvironmentPreflight = true;
    MainWindow window(args);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QSignalSpy finishedSpy(window.controller(), &BuildController::finished);
    QElapsedTimer clickTimer;
    clickTimer.start();
    QVERIFY(clickButton(window, "buildButton"));
    QVERIFY2(clickTimer.elapsed() < 600, "startBuild blocked the UI thread during preflight");
    QVERIFY(window.isRunning());
    QVERIFY(window.controller()->phase() == BuildPhase::Environment);
    const QString buildDir = window.controller()->currentBuildDir();
    const QString tempRoot = QFileInfo(buildDir).absolutePath();
    QTest::qWait(100);
    QVERIFY(window.controller()->phase() == BuildPhase::Environment);
    QVERIFY(window.isRunning());
    QVERIFY(clickButton(window, "cancelButton"));
    QVERIFY(waitFor([&]() { return finishedSpy.count() >= 1 && !window.isRunning(); }, 3000));
    QVERIFY(window.controller()->lastResult().finalPhase == BuildPhase::Canceled);
    QVERIFY(logOf(window).contains(QStringLiteral("Build canceled.")));
    QVERIFY(!QFileInfo::exists(buildDir + QStringLiteral(".p8vc-builder.lock")));
    QVERIFY2(!QFileInfo::exists(tempRoot), qPrintable(tempRoot));
    QTest::qWait(850);
}


void TestUi::cartAutofillAndManualEdits()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    QVERIFY(writeMetadataCart(repoRoot, QStringLiteral("carts/celeste.p8"),
                              QStringLiteral("Celeste"),
                              QStringLiteral("matt thorson + noel berry"), true));
    QVERIFY(writeMetadataCart(repoRoot, QStringLiteral("carts/other.p8"),
                              QStringLiteral("Other Game"), QStringLiteral("Other Dev"), true));
    QVERIFY(writeFakeCartInfoScript(repoRoot));
    const QString infoLog = QDir(temp.path()).filePath(QStringLiteral("cart-info.log"));
    qputenv("FAKE_CART_INFO_LOG", infoLog.toUtf8());
    const bool hadPythonPath = qEnvironmentVariableIsSet("PYTHONPATH");
    const QByteArray oldPythonPath = qgetenv("PYTHONPATH");
    qputenv("PYTHONPATH", QByteArrayLiteral("fake-pythonpath"));
    auto restorePythonPath = qScopeGuard([&]() {
        if (hadPythonPath) {
            qputenv("PYTHONPATH", oldPythonPath);
        } else {
            qunsetenv("PYTHONPATH");
        }
    });
    Q_UNUSED(restorePythonPath);

    BuilderArgs args;
    args.repoRoot = repoRoot;
    args.cart = QStringLiteral("carts/celeste.p8");
    args.format = QStringLiteral("cia");
    args.buildOptions.standalone = false;
    MainWindow window(args);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(waitFor([&]() { return !window.isCartInfoLoading()
                                   && textOf(window, "titleEdit") == QLatin1String("Celeste"); }));
    QCOMPARE(textOf(window, "publisherEdit"), QStringLiteral("matt thorson + noel berry"));
    QCOMPARE(textOf(window, "internalTitleEdit"), QStringLiteral("Celeste"));
    QCOMPARE(textOf(window, "productCodeEdit"), QStringLiteral("CELE"));
    QVERIFY(textOf(window, "uniqueIdEdit").startsWith(QStringLiteral("0xF9")));
    QCOMPARE(previewCenterColor(window), QColor(20, 120, 220));
    QVERIFY(logOf(window).contains(QStringLiteral("matt thorson + noel berry")) == false);
    auto* resetButton = window.findChild<QPushButton*>(QStringLiteral("iconResetButton"));
    QVERIFY(resetButton != nullptr);
    QVERIFY(!resetButton->isEnabled());
    bool developerLabel = false;
    for (auto* label : window.findChildren<QLabel*>()) {
        const QString text = label->text();
        if (text == QLatin1String("Developer:") || text == QLatin1String("&Developer:")) {
            developerLabel = true;
        }
        QVERIFY2(!text.contains(QStringLiteral("Publisher:")), qPrintable(text));
    }
    QVERIFY(developerLabel);

    QVERIFY(waitFor([&]() { return QFileInfo(infoLog).size() > 0; }));
    QFile infoFile(infoLog);
    QVERIFY(infoFile.open(QIODevice::ReadOnly));
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(infoFile.readLine(), &parseError);
    QVERIFY2(parseError.error == QJsonParseError::NoError, qPrintable(parseError.errorString()));
    const QJsonObject invocation = document.object();
    QVERIFY(invocation.value(QStringLiteral("dont_write_bytecode")).toBool());
    QVERIFY(!invocation.value(QStringLiteral("isolated")).toBool());
    QCOMPARE(invocation.value(QStringLiteral("pythonpath")).toString(), QStringLiteral("fake-pythonpath"));
    QStringList loggedArgs;
    const QJsonArray argv = invocation.value(QStringLiteral("argv")).toArray();
    for (const QJsonValue& value : argv) {
        loggedArgs.append(value.toString());
    }
    QVERIFY(!loggedArgs.isEmpty());
    QCOMPARE(QDir::cleanPath(loggedArgs.first()),
             QDir(repoRoot).filePath(QStringLiteral("builder/standalone/cart_info.py")));
    const int cartIndex = loggedArgs.indexOf(QStringLiteral("--cart"));
    QVERIFY(cartIndex >= 0 && cartIndex + 1 < loggedArgs.size());
    QCOMPARE(loggedArgs.at(cartIndex + 1), QDir(repoRoot).filePath(QStringLiteral("carts/celeste.p8")));
    QVERIFY(loggedArgs.contains(QStringLiteral("--icon-out")));

    auto* titleEdit = window.findChild<QLineEdit*>(QStringLiteral("titleEdit"));
    auto* publisherEdit = window.findChild<QLineEdit*>(QStringLiteral("publisherEdit"));
    auto* internalEdit = window.findChild<QLineEdit*>(QStringLiteral("internalTitleEdit"));
    QVERIFY(titleEdit && publisherEdit && internalEdit);
    titleEdit->setFocus();
    titleEdit->selectAll();
    QTest::keyClicks(titleEdit, QStringLiteral("Manual Title"));
    publisherEdit->setFocus();
    publisherEdit->selectAll();
    QTest::keyClicks(publisherEdit, QStringLiteral("Manual Dev"));
    internalEdit->setFocus();
    internalEdit->selectAll();
    QTest::keyClicks(internalEdit, QStringLiteral("ManualInternal"));
    QCOMPARE(textOf(window, "titleEdit"), QStringLiteral("Manual Title"));
    QCOMPARE(textOf(window, "publisherEdit"), QStringLiteral("Manual Dev"));
    QCOMPARE(textOf(window, "internalTitleEdit"), QStringLiteral("ManualInternal"));
    setTextOf(window, "productCodeEdit", QStringLiteral("MANU"));
    setTextOf(window, "uniqueIdEdit", QStringLiteral("0xF8ABC"));

    setTextOf(window, "cartEdit", QStringLiteral("carts/other.p8"));
    QVERIFY(waitFor([&]() { return !window.isCartInfoLoading()
                                   && previewCenterColor(window) == QColor(200, 200, 20); }));
    QCOMPARE(textOf(window, "titleEdit"), QStringLiteral("Manual Title"));
    QCOMPARE(textOf(window, "publisherEdit"), QStringLiteral("Manual Dev"));
    QCOMPARE(textOf(window, "internalTitleEdit"), QStringLiteral("ManualInternal"));
    QCOMPARE(textOf(window, "productCodeEdit"), QStringLiteral("MANU"));
    QCOMPARE(textOf(window, "uniqueIdEdit"), QStringLiteral("0xF8ABC"));
    QVERIFY(logOf(window).isEmpty() == false);
    QVERIFY(!logOf(window).contains(QStringLiteral("Cartridge metadata unavailable")));
}

void TestUi::browseDifferentCartResetsAndRefills()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    QVERIFY(writeMetadataCart(repoRoot, QStringLiteral("carts/first.p8"),
                              QStringLiteral("First Game"), QStringLiteral("First Dev"), true));
    QVERIFY(writeMetadataCart(repoRoot, QStringLiteral("carts/second.p8"),
                              QStringLiteral("Second Game"), QStringLiteral("Second Dev"), false));
    QVERIFY(writeFakeCartInfoScript(repoRoot));
    const QString greenPath = QDir(repoRoot).filePath(QStringLiteral("assets/green.png"));
    QVERIFY(makeIconPngColor(greenPath, QColor(40, 200, 80)));

    BuilderArgs args;
    args.repoRoot = repoRoot;
    args.cart = QStringLiteral("carts/first.p8");
    args.format = QStringLiteral("cia");
    args.buildOptions.standalone = false;
    MainWindow window(args);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(waitFor([&]() { return !window.isCartInfoLoading()
                                   && textOf(window, "titleEdit") == QLatin1String("First Game"); }));
    QCOMPARE(previewCenterColor(window), QColor(220, 40, 60));

    window.setOpenFilePrompt([&](const QString&, const QString&, const QString&) {
        return greenPath;
    });
    QVERIFY(clickButton(window, "iconChangeButton"));
    QCOMPARE(previewCenterColor(window), QColor(40, 200, 80));
    auto* resetButton = window.findChild<QPushButton*>(QStringLiteral("iconResetButton"));
    QVERIFY(resetButton && resetButton->isEnabled());

    auto* titleEdit = window.findChild<QLineEdit*>(QStringLiteral("titleEdit"));
    auto* publisherEdit = window.findChild<QLineEdit*>(QStringLiteral("publisherEdit"));
    QVERIFY(titleEdit && publisherEdit);
    titleEdit->setFocus();
    titleEdit->selectAll();
    QTest::keyClicks(titleEdit, QStringLiteral("Old Manual Title"));
    publisherEdit->setFocus();
    publisherEdit->selectAll();
    QTest::keyClicks(publisherEdit, QStringLiteral("Old Manual Dev"));
    setTextOf(window, "productCodeEdit", QStringLiteral("OLDM"));
    setTextOf(window, "uniqueIdEdit", QStringLiteral("0xF8ABC"));

    const QString secondPath = QDir(repoRoot).filePath(QStringLiteral("carts/second.p8"));
    window.setOpenFilePrompt([&](const QString&, const QString&, const QString&) {
        return secondPath;
    });
    QVERIFY(clickButton(window, "browseCartButton"));
    QVERIFY(waitFor([&]() { return !window.isCartInfoLoading()
                                   && textOf(window, "titleEdit") == QLatin1String("Second Game"); }));
    QCOMPARE(textOf(window, "publisherEdit"), QStringLiteral("Second Dev"));
    QCOMPARE(textOf(window, "internalTitleEdit"), QStringLiteral("SecondGame"));
    QCOMPARE(textOf(window, "productCodeEdit"), QStringLiteral("SECO"));
    QVERIFY(textOf(window, "uniqueIdEdit").startsWith(QStringLiteral("0xF9")));
    auto* preview = window.findChild<QLabel*>(QStringLiteral("iconPreview"));
    QVERIFY(preview != nullptr);
    QVERIFY(preview->pixmap().isNull());
    QCOMPARE(window.findChild<QLabel*>(QStringLiteral("iconStatus"))->text(), QStringLiteral("From gameplay"));
    QVERIFY(preview->pixmap().isNull());
    QVERIFY(!resetButton->isEnabled());

    titleEdit->setFocus();
    titleEdit->selectAll();
    QTest::keyClicks(titleEdit, QStringLiteral("Same Cart Manual"));
    publisherEdit->setFocus();
    publisherEdit->selectAll();
    QTest::keyClicks(publisherEdit, QStringLiteral("Same Cart Dev"));
    QTest::qWait(50);

    // Browsing the same cart again keeps the hand-edited values.
    QVERIFY(clickButton(window, "browseCartButton"));
    QTest::qWait(100);
    QCOMPARE(textOf(window, "titleEdit"), QStringLiteral("Same Cart Manual"));
    QCOMPARE(textOf(window, "publisherEdit"), QStringLiteral("Same Cart Dev"));
}

void TestUi::staleCartInfoResultsIgnored()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    QVERIFY(writeMetadataCart(repoRoot, QStringLiteral("carts/slow_first.p8"),
                              QStringLiteral("Slow Game"), QStringLiteral("Slow Dev"), false));
    QVERIFY(writeMetadataCart(repoRoot, QStringLiteral("carts/fast_second.p8"),
                              QStringLiteral("Fast Game"), QStringLiteral("Fast Dev"), false));
    QVERIFY(writeFakeCartInfoScript(repoRoot));
    const QString infoLog = QDir(temp.path()).filePath(QStringLiteral("cart-info.log"));
    qputenv("FAKE_CART_INFO_LOG", infoLog.toUtf8());
    qputenv("FAKE_CART_INFO_SLEEP", QByteArrayLiteral("0.6"));

    BuilderArgs args;
    args.repoRoot = repoRoot;
    args.cart = QStringLiteral("carts/slow_first.p8");
    args.format = QStringLiteral("cia");
    args.buildOptions.standalone = false;
    MainWindow window(args);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(waitFor([&]() { return QFileInfo(infoLog).size() > 0; }));
    QCOMPARE(textOf(window, "titleEdit"), QStringLiteral("Slow First"));

    setTextOf(window, "cartEdit", QStringLiteral("carts/fast_second.p8"));
    QVERIFY(waitFor([&]() { return !window.isCartInfoLoading()
                                   && textOf(window, "titleEdit") == QLatin1String("Fast Game"); },
                    4000));
    QCOMPARE(textOf(window, "publisherEdit"), QStringLiteral("Fast Dev"));
    QCOMPARE(textOf(window, "internalTitleEdit"), QStringLiteral("FastGame"));

    // The slower helper would have finished by now; its results must not land.
    QTest::qWait(900);
    QCOMPARE(textOf(window, "titleEdit"), QStringLiteral("Fast Game"));
    QCOMPARE(textOf(window, "publisherEdit"), QStringLiteral("Fast Dev"));
    QCOMPARE(textOf(window, "internalTitleEdit"), QStringLiteral("FastGame"));
}

void TestUi::cartInfoFailureFallsBackAndBuilds()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    QVERIFY(writeMetadataCart(repoRoot, QStringLiteral("carts/bad_cart.p8"),
                              QStringLiteral("Bad Cart"), QStringLiteral("Bad Dev"), true, true));
    QVERIFY(writeFakeCartInfoScript(repoRoot));
    const QString fakeMeson = writeFakeMesonScript(temp.path());
    QVERIFY(!fakeMeson.isEmpty());
    const QString mesonLog = QDir(temp.path()).filePath(QStringLiteral("fake-meson.log"));
    qputenv("FAKE_MESON_LOG", mesonLog.toUtf8());
    const QString infoLog = QDir(temp.path()).filePath(QStringLiteral("cart-info.log"));
    qputenv("FAKE_CART_INFO_LOG", infoLog.toUtf8());

    BuilderArgs args;
    args.repoRoot = repoRoot;
    args.cart = QStringLiteral("carts/bad_cart.p8");
    args.format = QStringLiteral("cia");
    args.buildOptions.standalone = false;
    args.buildOptions.mesonProgram = fakeMeson;
    args.buildOptions.runEnvironmentPreflight = false;
    MainWindow window(args);
    QStringList reportedMessages;
    window.setMessageReporter([&](const QString& title, const QString& text) {
        reportedMessages.append(title + QStringLiteral(": ") + text);
    });
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(waitFor([&]() { return !window.isCartInfoLoading()
                                   && textOf(window, "titleEdit") == QLatin1String("Bad Cart"); }));
    QCOMPARE(textOf(window, "publisherEdit"), QStringLiteral("P8VC"));
    QCOMPARE(textOf(window, "internalTitleEdit"), QStringLiteral("P8VCGame"));
    QCOMPARE(textOf(window, "productCodeEdit"), QStringLiteral("P8VG"));
    QCOMPARE(textOf(window, "uniqueIdEdit"), QStringLiteral("0xF8C73"));
    auto* preview = window.findChild<QLabel*>(QStringLiteral("iconPreview"));
    QVERIFY(preview && preview->pixmap().isNull());
    QVERIFY(preview->pixmap().isNull());
    QVERIFY(reportedMessages.isEmpty());
    const QString failureLog = logOf(window);
    QVERIFY2(failureLog.contains(QStringLiteral("Cartridge metadata unavailable for")), qPrintable(failureLog));
    QCOMPARE(logLineCount(window, QStringLiteral("Cartridge metadata unavailable")), 1);
    QVERIFY(failureLog.contains(QStringLiteral("fake cart_info: failed to parse second line")));
    QVERIFY(!failureLog.contains(QStringLiteral("second line\n")));

    window.setSaveFilePrompt([](const QString&, const QString&, const QString&) {
        return QString();
    });
    QSignalSpy finishedSpy(window.controller(), &BuildController::finished);
    QVERIFY(clickButton(window, "buildButton"));
    QVERIFY(waitFor([&]() { return finishedSpy.count() >= 1 && !window.isRunning(); }));
    const BuildResult result = window.controller()->lastResult();
    QVERIFY2(result.success, qPrintable(result.errorSummary));
    const QString mesonText = QString::fromUtf8(readBytes(mesonLog));
    QVERIFY2(mesonText.contains(QStringLiteral("-Dgame_title=Bad Cart")), qPrintable(mesonText));
    QVERIFY2(mesonText.contains(QStringLiteral("-Dgame_publisher=P8VC")), qPrintable(mesonText));
    QVERIFY2(mesonText.contains(QStringLiteral("-Dgame_internal_title=P8VCGame")), qPrintable(mesonText));

    // A repository without the helper also falls back synchronously and builds.
    QTemporaryDir missingTemp;
    QVERIFY(missingTemp.isValid());
    const QString missingRepo = missingTemp.path();
    QVERIFY(writeMetadataCart(missingRepo, QStringLiteral("carts/demo_game.p8"),
                              QStringLiteral("Ignored"), QStringLiteral("Ignored"), true));
    const QString missingMeson = writeFakeMesonScript(missingTemp.path());
    QVERIFY(!missingMeson.isEmpty());
    const QString missingLog = QDir(missingTemp.path()).filePath(QStringLiteral("fake-meson.log"));
    qputenv("FAKE_MESON_LOG", missingLog.toUtf8());
    BuilderArgs missingArgs;
    missingArgs.repoRoot = missingRepo;
    missingArgs.cart = QStringLiteral("carts/demo_game.p8");
    missingArgs.format = QStringLiteral("cia");
    missingArgs.buildOptions.standalone = false;
    missingArgs.buildOptions.mesonProgram = missingMeson;
    missingArgs.buildOptions.runEnvironmentPreflight = false;
    MainWindow missingWindow(missingArgs);
    QStringList missingMessages;
    missingWindow.setMessageReporter([&](const QString& title, const QString& text) {
        missingMessages.append(title + QStringLiteral(": ") + text);
    });
    missingWindow.show();
    QVERIFY(QTest::qWaitForWindowExposed(&missingWindow));
    QCOMPARE(textOf(missingWindow, "titleEdit"), QStringLiteral("Demo Game"));
    QCOMPARE(textOf(missingWindow, "publisherEdit"), QStringLiteral("P8VC"));
    QCOMPARE(textOf(missingWindow, "internalTitleEdit"), QStringLiteral("P8VCGame"));
    QVERIFY(!missingWindow.isCartInfoLoading());
    QVERIFY(missingMessages.isEmpty());
    QVERIFY(logOf(missingWindow).contains(QStringLiteral("metadata helper is missing")));
    QCOMPARE(logLineCount(missingWindow, QStringLiteral("Cartridge metadata unavailable")), 1);

    missingWindow.setSaveFilePrompt([](const QString&, const QString&, const QString&) {
        return QString();
    });
    QSignalSpy missingSpy(missingWindow.controller(), &BuildController::finished);
    QVERIFY(clickButton(missingWindow, "buildButton"));
    QVERIFY(waitFor([&]() { return missingSpy.count() >= 1 && !missingWindow.isRunning(); }));
    const BuildResult missingResult = missingWindow.controller()->lastResult();
    QVERIFY2(missingResult.success, qPrintable(missingResult.errorSummary));
    const QString missingMesonText = QString::fromUtf8(readBytes(missingLog));
    QVERIFY2(missingMesonText.contains(QStringLiteral("-Dgame_title=Demo Game")), qPrintable(missingMesonText));
    QVERIFY2(missingMesonText.contains(QStringLiteral("-Dgame_internal_title=P8VCGame")), qPrintable(missingMesonText));
}

void TestUi::buildWaitsForCartInfo()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    QVERIFY(writeMetadataCart(repoRoot, QStringLiteral("carts/slow_start.p8"),
                              QStringLiteral("Slow Title"), QStringLiteral("Slow Dev"), false));
    QVERIFY(writeFakeCartInfoScript(repoRoot));
    const QString fakeMeson = writeFakeMesonScript(temp.path());
    QVERIFY(!fakeMeson.isEmpty());
    const QString mesonLog = QDir(temp.path()).filePath(QStringLiteral("fake-meson.log"));
    const QString infoLog = QDir(temp.path()).filePath(QStringLiteral("cart-info.log"));
    qputenv("FAKE_MESON_LOG", mesonLog.toUtf8());
    qputenv("FAKE_CART_INFO_LOG", infoLog.toUtf8());
    qputenv("FAKE_CART_INFO_SLEEP", QByteArrayLiteral("1.2"));

    BuilderArgs args;
    args.repoRoot = repoRoot;
    args.cart = QStringLiteral("carts/slow_start.p8");
    args.format = QStringLiteral("cia");
    args.buildOptions.standalone = false;
    args.buildOptions.mesonProgram = fakeMeson;
    args.buildOptions.runEnvironmentPreflight = false;
    MainWindow window(args);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(waitFor([&]() { return QFileInfo(infoLog).size() > 0; }));
    QCOMPARE(textOf(window, "titleEdit"), QStringLiteral("Slow Start"));
    QVERIFY(window.isCartInfoLoading());

    window.setSaveFilePrompt([](const QString&, const QString&, const QString&) {
        return QString();
    });
    QSignalSpy finishedSpy(window.controller(), &BuildController::finished);
    QVERIFY(clickButton(window, "buildButton"));
    QVERIFY(window.isRunning());
    QVERIFY(window.isCartInfoLoading());
    QVERIFY(!window.controller()->isRunning());
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("Reading cartridge")));

    QVERIFY(waitFor([&]() { return finishedSpy.count() >= 1 && !window.isRunning(); }, 10000));
    const BuildResult result = window.controller()->lastResult();
    QVERIFY2(result.success, qPrintable(result.errorSummary));
    QCOMPARE(finishedSpy.count(), 1);
    QCOMPARE(textOf(window, "titleEdit"), QStringLiteral("Slow Title"));
    QCOMPARE(textOf(window, "publisherEdit"), QStringLiteral("Slow Dev"));
    QCOMPARE(textOf(window, "internalTitleEdit"), QStringLiteral("SlowTitle"));
    const QString mesonText = QString::fromUtf8(readBytes(mesonLog));
    QVERIFY2(mesonText.contains(QStringLiteral("-Dgame_title=Slow Title")), qPrintable(mesonText));
    QVERIFY2(mesonText.contains(QStringLiteral("-Dgame_publisher=Slow Dev")), qPrintable(mesonText));
    QVERIFY2(mesonText.contains(QStringLiteral("-Dgame_internal_title=SlowTitle")), qPrintable(mesonText));
}

void TestUi::iconChangeResetAndCustomAssetsSync()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    QVERIFY(writeMetadataCart(repoRoot, QStringLiteral("carts/celeste.p8"),
                              QStringLiteral("Celeste"),
                              QStringLiteral("matt thorson + noel berry"), true));
    QVERIFY(writeMetadataCart(repoRoot, QStringLiteral("carts/other.p8"),
                              QStringLiteral("Other Game"), QStringLiteral("Other Dev"), true));
    QVERIFY(writeFakeCartInfoScript(repoRoot));
    const QString greenPath = QDir(repoRoot).filePath(QStringLiteral("assets/green.png"));
    const QString redPath = QDir(repoRoot).filePath(QStringLiteral("assets/red.png"));
    QVERIFY(makeIconPngColor(greenPath, QColor(40, 200, 80)));
    QVERIFY(makeIconPngColor(redPath, QColor(220, 40, 60)));
    const QString fakeMeson = writeFakeMesonScript(temp.path());
    QVERIFY(!fakeMeson.isEmpty());
    const QString mesonLog = QDir(temp.path()).filePath(QStringLiteral("fake-meson.log"));
    qputenv("FAKE_MESON_LOG", mesonLog.toUtf8());

    BuilderArgs args;
    args.repoRoot = repoRoot;
    args.cart = QStringLiteral("carts/celeste.p8");
    args.format = QStringLiteral("cia");
    args.buildOptions.standalone = false;
    args.buildOptions.mesonProgram = fakeMeson;
    args.buildOptions.runEnvironmentPreflight = false;
    MainWindow window(args);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(waitFor([&]() { return !window.isCartInfoLoading()
                                   && previewCenterColor(window) == QColor(20, 120, 220); }));
    auto* resetButton = window.findChild<QPushButton*>(QStringLiteral("iconResetButton"));
    QVERIFY(resetButton && !resetButton->isEnabled());

    auto runAssetsDialog = [&](const QString& textToEnter, bool accept, QString* seen) {
        bool handled = false;
        QTimer::singleShot(0, &window, [&]() {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog) {
                return;
            }
            auto* edit = dialog->findChild<QLineEdit*>(QStringLiteral("assetIconEdit"));
            auto* buttons = dialog->findChild<QDialogButtonBox*>();
            if (!edit || !buttons) {
                dialog->reject();
                return;
            }
            if (seen) {
                *seen = edit->text();
            }
            if (!textToEnter.isNull()) {
                edit->setText(textToEnter);
            }
            if (accept) {
                buttons->button(QDialogButtonBox::Ok)->click();
            } else {
                buttons->button(QDialogButtonBox::Cancel)->click();
            }
            handled = true;
        });
        QVERIFY(clickButton(window, "customAssetsButton"));
        QVERIFY(waitFor([&]() { return handled; }, 2000));
    };

    QString dialogText;
    runAssetsDialog(QString(), false, &dialogText);
    QVERIFY(dialogText.isEmpty());

    window.setOpenFilePrompt([&](const QString&, const QString&, const QString&) {
        return greenPath;
    });
    QVERIFY(clickButton(window, "iconChangeButton"));
    QCOMPARE(previewCenterColor(window), QColor(40, 200, 80));
    QVERIFY(resetButton->isEnabled());
    runAssetsDialog(QString(), false, &dialogText);
    QCOMPARE(dialogText, greenPath);

    runAssetsDialog(redPath, true, &dialogText);
    QCOMPARE(dialogText, greenPath);
    QCOMPARE(previewCenterColor(window), QColor(220, 40, 60));
    QVERIFY(resetButton->isEnabled());

    // Typing another cart path must not replace a custom icon with its cart icon.
    setTextOf(window, "cartEdit", QStringLiteral("carts/other.p8"));
    QVERIFY(waitFor([&]() { return !window.isCartInfoLoading()
                                   && textOf(window, "titleEdit") == QLatin1String("Other Game"); }));
    QCOMPARE(previewCenterColor(window), QColor(220, 40, 60));
    QVERIFY(resetButton->isEnabled());

    QVERIFY(clickButton(window, "iconResetButton"));
    QVERIFY(!resetButton->isEnabled());
    QCOMPARE(previewCenterColor(window), QColor(200, 200, 20));
    runAssetsDialog(QString(), false, &dialogText);
    QVERIFY(dialogText.isEmpty());

    // A cart-provided icon is passed as an empty custom icon to the build.
    window.setSaveFilePrompt([](const QString&, const QString&, const QString&) {
        return QString();
    });
    QSignalSpy finishedSpy(window.controller(), &BuildController::finished);
    QVERIFY(clickButton(window, "buildButton"));
    QVERIFY(waitFor([&]() { return finishedSpy.count() >= 1 && !window.isRunning(); }));
    const BuildResult result = window.controller()->lastResult();
    QVERIFY2(result.success, qPrintable(result.errorSummary));
    const QString mesonText = QString::fromUtf8(readBytes(mesonLog));
    QVERIFY2(mesonText.contains(QStringLiteral("-Dgame_icon=")), qPrintable(mesonText));
    QVERIFY(!mesonText.contains(greenPath));
    QVERIFY(!mesonText.contains(redPath));
    QVERIFY2(mesonText.contains(QStringLiteral("-Dgame_title=Other Game")), qPrintable(mesonText));
}

int main(int argc, char** argv)
{
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }
    QApplication app(argc, argv);
    if (QStyleFactory::keys().contains(QStringLiteral("Windows"))) {
        app.setStyle(QStringLiteral("Windows"));
    }
    QCoreApplication::setOrganizationName(QStringLiteral("P8VC"));
    QCoreApplication::setApplicationName(QStringLiteral("p8vc-builder"));
    QTemporaryDir settingsDir;
    if (settingsDir.isValid()) {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsDir.path());
    }
    TestUi test;
    return QTest::qExec(&test, argc, argv);
}
