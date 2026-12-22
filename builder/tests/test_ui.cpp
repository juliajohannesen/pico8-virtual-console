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
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalSpy>
#include <QStatusBar>
#include <QStyleFactory>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>

#include <functional>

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

bool makeIconPng(const QString& path)
{
    const QFileInfo info(path);
    QDir().mkpath(info.absolutePath());
    QImage image(48, 48, QImage::Format_ARGB32);
    image.fill(qRgba(220, 40, 60, 255));
    return image.save(path, "PNG");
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
}

void TestUi::cleanup()
{
    qunsetenv("FAKE_MESON_LOG");
    qunsetenv("FAKE_MESON_FAIL_AT");
    qunsetenv("FAKE_MESON_FAIL_MESSAGE");
    qunsetenv("FAKE_MESON_SLOW_TARGET");
    qunsetenv("FAKE_MESON_SLOW_PID_FILE");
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
    args.buildDir = QStringLiteral("build/missing");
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
    QVERIFY(!window.findChild<QPushButton*>(QStringLiteral("openFolderButton"))->isEnabled());
    QCOMPARE(window.findChild<QProgressBar*>(QStringLiteral("progressBar"))->value(), 0);
    QCOMPARE(window.statusBar()->currentMessage(), QStringLiteral("Ready"));
    QCOMPARE(window.findChild<QLabel*>(QStringLiteral("elapsedLabel"))->text(), QStringLiteral("Elapsed  00:00"));
    QVERIFY(logOf(window).contains(QStringLiteral("Project: %1").arg(repoRoot)));
    QVERIFY(logOf(window).contains(QStringLiteral("Build engine: standalone")));
    QVERIFY(logOf(window).contains(QStringLiteral("no Meson or Toolbx required")));

    QCOMPARE(window.findChild<QAction*>(QStringLiteral("openCartAction"))->shortcut(), QKeySequence(QStringLiteral("Ctrl+O")));
    QCOMPARE(window.findChild<QAction*>(QStringLiteral("buildAction"))->shortcut(), QKeySequence(Qt::Key_F5));
    QCOMPARE(window.findChild<QAction*>(QStringLiteral("cancelAction"))->shortcut(), QKeySequence(Qt::Key_Escape));
    QCOMPARE(window.findChild<QAction*>(QStringLiteral("openFolderAction"))->shortcut(), QKeySequence(QStringLiteral("Ctrl+Shift+O")));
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

    setTextOf(window, "buildDirEdit", repoRoot);
    QVERIFY(window.findChild<QPushButton*>(QStringLiteral("openFolderButton"))->isEnabled());
    setTextOf(window, "buildDirEdit", QStringLiteral("build/missing"));
    QVERIFY(!window.findChild<QPushButton*>(QStringLiteral("openFolderButton"))->isEnabled());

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

    BuilderArgs args;
    args.repoRoot = repoRoot;
    args.cart = QStringLiteral("carts/demo.p8");
    args.buildDir = QStringLiteral("build/demo dir");
    args.format = QStringLiteral("both");
    args.buildOptions.standalone = false;
    args.buildOptions.mesonProgram = fakeMeson;
    args.buildOptions.runEnvironmentPreflight = false;
    MainWindow window(args);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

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
    QVERIFY(log.contains(QStringLiteral("Output folder: %1").arg(result.outputDirectory)));
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("Build complete.")));
    QCOMPARE(window.findChild<QProgressBar*>(QStringLiteral("progressBar"))->value(), 7);
    QVERIFY(window.findChild<QPushButton*>(QStringLiteral("buildButton"))->isEnabled());
    QVERIFY(!window.findChild<QPushButton*>(QStringLiteral("cancelButton"))->isEnabled());
    QVERIFY(window.findChild<QGroupBox*>(QStringLiteral("filesGroup"))->isEnabled());

    const QString exportedCia = QDir(result.outputDirectory).filePath(QStringLiteral("Demo.cia"));
    const QString exportedDsx = QDir(result.outputDirectory).filePath(QStringLiteral("Demo.3dsx"));
    QVERIFY2(QFileInfo(exportedCia).isFile() && QFileInfo(exportedCia).size() > 0, qPrintable(exportedCia));
    QVERIFY2(QFileInfo(exportedDsx).isFile() && QFileInfo(exportedDsx).size() > 0, qPrintable(exportedDsx));
    QVERIFY(QFileInfo(QDir(result.buildDirectory).filePath(QStringLiteral("p8vc-game.cia"))).isFile());
    QVERIFY(QFileInfo(QDir(result.buildDirectory).filePath(QStringLiteral("p8vc-game.3dsx"))).isFile());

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

void TestUi::overwritePromptRetriesExportWithoutRebuilding()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    QVERIFY(writeCart(repoRoot, QStringLiteral("carts/demo.p8")));
    const QString fakeMeson = writeFakeMesonScript(temp.path());
    QVERIFY(!fakeMeson.isEmpty());
    const QString mesonLog = QDir(temp.path()).filePath(QStringLiteral("fake-meson.log"));
    qputenv("FAKE_MESON_LOG", mesonLog.toUtf8());

    BuilderArgs args;
    args.repoRoot = repoRoot;
    args.cart = QStringLiteral("carts/demo.p8");
    args.buildDir = QStringLiteral("build/overwrite");
    args.format = QStringLiteral("cia");
    args.buildOptions.standalone = false;
    args.buildOptions.mesonProgram = fakeMeson;
    args.buildOptions.runEnvironmentPreflight = false;
    MainWindow window(args);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QSignalSpy finishedSpy(window.controller(), &BuildController::finished);
    QVERIFY(clickButton(window, "buildButton"));
    QVERIFY(waitFor([&]() { return finishedSpy.count() >= 1 && !window.isRunning(); }));
    QVERIFY(window.controller()->lastResult().success);
    QVERIFY(logOf(window).contains(QStringLiteral("Build complete.")));

    finishedSpy.clear();
    bool promptAccepted = false;
    QTimer promptTimer;
    promptTimer.setInterval(20);
    QObject::connect(&promptTimer, &QTimer::timeout, &promptTimer, [&]() {
        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        if (!box || !box->text().contains(QStringLiteral("Overwrite the existing files"))) {
            return;
        }
        auto* yes = box->button(QMessageBox::Yes);
        if (yes) {
            promptAccepted = true;
            yes->click();
        }
        promptTimer.stop();
    });
    promptTimer.start();
    QVERIFY(clickButton(window, "buildButton"));
    QVERIFY(waitFor([&]() { return finishedSpy.count() >= 2 && !window.isRunning(); }, 10000));
    promptTimer.stop();
    QVERIFY(promptAccepted);
    QVERIFY(window.controller()->lastResult().success);
    const QString log = logOf(window);
    QVERIFY2(log.contains(QStringLiteral("Retrying export with overwrite enabled...")), qPrintable(log));
    QVERIFY(log.count(QStringLiteral("Build complete.")) >= 1);
    QVERIFY(window.controller()->options().overwriteExisting);

    QFile mesonFile(mesonLog);
    QVERIFY(mesonFile.open(QIODevice::ReadOnly));
    const QStringList calls = QString::fromUtf8(mesonFile.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    mesonFile.close();
    QCOMPARE(calls.size(), 8);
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

    BuilderArgs args;
    args.repoRoot = repoRoot;
    args.cart = QStringLiteral("carts/slow.p8");
    args.buildDir = QStringLiteral("build/cancel");
    args.format = QStringLiteral("cia");
    args.buildOptions.standalone = false;
    args.buildOptions.mesonProgram = fakeMeson;
    args.buildOptions.runEnvironmentPreflight = false;
    args.buildOptions.cancelGraceMs = 300;
    MainWindow window(args);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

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
    QVERIFY(!QFileInfo::exists(buildDir + QStringLiteral(".p8vc-builder.lock")));

    qunsetenv("FAKE_MESON_SLOW_TARGET");
    qunsetenv("FAKE_MESON_SLOW_PID_FILE");
    finishedSpy.clear();
    QVERIFY(clickButton(window, "buildButton"));
    QVERIFY(waitFor([&]() { return finishedSpy.count() >= 1 && !window.isRunning(); }, 8000));
    const BuildResult result = window.controller()->lastResult();
    QVERIFY2(result.success, qPrintable(result.errorSummary));
    QVERIFY(QFileInfo(QDir(result.outputDirectory).filePath(QStringLiteral("Slow.cia"))).isFile());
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
    args.buildDir = QStringLiteral("build/invalid");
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
    args.buildDir = QStringLiteral("build/preflight");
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
    QTest::qWait(100);
    QVERIFY(window.controller()->phase() == BuildPhase::Environment);
    QVERIFY(window.isRunning());
    QVERIFY(clickButton(window, "cancelButton"));
    QVERIFY(waitFor([&]() { return finishedSpy.count() >= 1 && !window.isRunning(); }, 3000));
    QVERIFY(window.controller()->lastResult().finalPhase == BuildPhase::Canceled);
    QVERIFY(logOf(window).contains(QStringLiteral("Build canceled.")));
    QVERIFY(!QFileInfo::exists(QDir(repoRoot).filePath(args.buildDir) + QStringLiteral(".p8vc-builder.lock")));
    QTest::qWait(850);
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
    TestUi test;
    return QTest::qExec(&test, argc, argv);
}
