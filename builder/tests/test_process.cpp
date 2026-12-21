#include <QtTest/QtTest>

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>

#include <cerrno>
#include <csignal>
#include <functional>
#include <unistd.h>

#include "ArtifactExporter.hpp"
#include "BuildController.hpp"
#include "BuildProfile.hpp"
#include "EnvironmentProbe.hpp"
#include "InputValidator.hpp"
#include "MesonDriver.hpp"
#include "ProfileStore.hpp"

using namespace p8vc;

#ifndef P8VC_REPO_ROOT
#define P8VC_REPO_ROOT "."
#endif

namespace {

QString sourceRepoRoot()
{
    return qEnvironmentVariable("P8VC_REPO_ROOT", QStringLiteral(P8VC_REPO_ROOT));
}

bool writeTextFile(const QString& path, const QByteArray& content, bool executable = false)
{
    const QFileInfo info(path);
    if (!QDir().mkpath(info.absolutePath())) {
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    if (file.write(content) != content.size()) {
        return false;
    }
    file.close();
    if (executable) {
        QFile::setPermissions(path,
                              QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner
                                  | QFileDevice::ReadGroup | QFileDevice::ExeGroup
                                  | QFileDevice::ReadOther | QFileDevice::ExeOther);
    }
    return true;
}

QString writeCart(const QString& repoRoot, const QString& relativePath = QStringLiteral("cart.p8"))
{
    const QString path = QDir(repoRoot).filePath(relativePath);
    if (!writeTextFile(path, "-- test cartridge\n__lua__\nprint(\"hello\")\n")) {
        return {};
    }
    return relativePath;
}

bool waitFor(const std::function<bool()>& predicate, int timeoutMs = 5000)
{
    QElapsedTimer timer;
    timer.start();
    while (!predicate()) {
        if (timer.elapsed() > timeoutMs) {
            return false;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QTest::qWait(10);
    }
    return true;
}

bool processIsAlive(qint64 pid)
{
    if (pid <= 0) {
        return false;
    }
    QFile statFile(QStringLiteral("/proc/%1/stat").arg(pid));
    if (!statFile.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QByteArray data = statFile.readAll();
    statFile.close();
    const int closeParen = data.lastIndexOf(')');
    if (closeParen < 0 || closeParen + 2 >= data.size()) {
        return false;
    }
    const char state = data.at(closeParen + 2);
    return state != 'Z' && state != 'X';
}

QStringList readLines(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QString text = QString::fromUtf8(file.readAll());
    return text.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
}

const EnvironmentCheck* findCheck(const EnvironmentReport& report, const QString& name)
{
    for (const EnvironmentCheck& check : report.checks) {
        if (check.name == name) {
            return &check;
        }
    }
    return nullptr;
}

int indexOfPhase(const QSignalSpy& phaseSpy, BuildPhase phase)
{
    for (int i = 0; i < phaseSpy.count(); ++i) {
        if (phaseSpy.at(i).at(0).value<BuildPhase>() == phase) {
            return i;
        }
    }
    return -1;
}

QList<BuildPhase> phasesFromSpy(const QSignalSpy& phaseSpy)
{
    QList<BuildPhase> phases;
    for (int i = 0; i < phaseSpy.count(); ++i) {
        phases.append(phaseSpy.at(i).at(0).value<BuildPhase>());
    }
    return phases;
}

void clearFakeEnvironment()
{
    qunsetenv("FAKE_MESON_LOG");
    qunsetenv("FAKE_MESON_FAIL_AT");
    qunsetenv("FAKE_MESON_FAIL_MESSAGE");
    qunsetenv("FAKE_MESON_SLOW_TARGET");
    qunsetenv("FAKE_MESON_SLOW_PID_FILE");
    qunsetenv("FAKE_TOOLBOX_ARGS_LOG");
    qunsetenv("FAKE_TOOLBOX_STDIN_LOG");
}

const char* const kFakeMesonScript = R"P8VCSCRIPT(
#!/usr/bin/env bash
set -u
log="${FAKE_MESON_LOG:-}"
if [ -n "$log" ]; then
    printf '%s\n' "$*" >> "$log"
fi
cmd="${1:-}"
shift || true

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
    if [ "${FAKE_MESON_FAIL_AT:-}" = "configure" ] || [ "${FAKE_MESON_FAIL_AT:-}" = "$cmd" ]; then
        printf '%s\n' "${FAKE_MESON_FAIL_MESSAGE:-simulated configure failure}" >&2
        exit 1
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
    printf '{"directories":{"source":"%s"}}\n' "$source_dir" > "$build_dir/meson-info/meson-info.json"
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
    echo "[2/2] Generating targets"
    exit 0
fi

if [ "$cmd" = "compile" ]; then
    build_dir=""
    targets=()
    while [ "$#" -gt 0 ]; do
        case "$1" in
            -C)
                build_dir="${2:-}"
                shift 2 || shift
                ;;
            *)
                targets+=("$1")
                shift
                ;;
        esac
    done
    mkdir -p "$build_dir"
    for target in "${targets[@]}"; do
        case "$target" in
            game-cart|runtime-cart)
                if [ "${FAKE_MESON_FAIL_AT:-}" = "prepare" ]; then
                    printf '%s\n' "${FAKE_MESON_FAIL_MESSAGE:-simulated cartridge failure}" >&2
                    exit 1
                fi
                printf 'partial line without newline'
                printf '\rP8VC_PROGRESS: preparing cartridge\r\n'
                printf 'cart compiled\n'
                ;;
            native)
                if [ -n "${FAKE_MESON_SLOW_TARGET:-}" ] && [ "${FAKE_MESON_SLOW_TARGET:-}" = "native" ]; then
                    trap '' TERM
                    (
                        trap '' TERM
                        while true; do sleep 1; done
                    ) &
                    child=$!
                    printf '%s\n' "$child" > "${FAKE_MESON_SLOW_PID_FILE:?}"
                    printf 'P8VC_PROGRESS: slow native started\n'
                    wait "$child"
                    exit 0
                fi
                if [ "${FAKE_MESON_FAIL_AT:-}" = "native" ]; then
                    printf '%s\n' "${FAKE_MESON_FAIL_MESSAGE:-simulated runtime failure}" >&2
                    exit 1
                fi
                printf 'P8VC_PROGRESS: building native runtime\n'
                printf 'native leftover\n'
                ;;
            cia|runtime-cia|game|runtime)
                if [ "${FAKE_MESON_FAIL_AT:-}" = "package" ]; then
                    printf '%s\n' "${FAKE_MESON_FAIL_MESSAGE:-simulated package failure}" >&2
                    exit 1
                fi
                case "$target" in
                    cia)
                        printf 'dummy-cia-content' > "$build_dir/p8vc-game.cia"
                        echo "[1/2] Linking CIA"
                        ;;
                    runtime-cia)
                        printf 'dummy-cia-content' > "$build_dir/p8vc-runtime.cia"
                        echo "[1/2] Linking CIA"
                        ;;
                    game)
                        printf 'dummy-3dsx-content' > "$build_dir/p8vc-game.3dsx"
                        echo "[2/2] Linking 3DSX"
                        ;;
                    runtime)
                        printf 'dummy-3dsx-content' > "$build_dir/p8vc-runtime.3dsx"
                        echo "[2/2] Linking 3DSX"
                        ;;
                esac
                ;;
            *)
                printf 'unknown target: %s\n' "$target" >&2
                exit 1
                ;;
        esac
    done
    echo "P8VC_PROGRESS: done"
    exit 0
fi

printf 'unknown command: %s\n' "$cmd" >&2
exit 1
)P8VCSCRIPT";

QString writeFakeMesonScript(const QString& directory)
{
    const QString path = QDir(directory).filePath(QStringLiteral("fake meson.sh"));
    if (!writeTextFile(path, QByteArray(kFakeMesonScript).trimmed() + '\n', true)) {
        return {};
    }
    return path;
}

BuildProfile makeValidProfile(const QString& repoRoot,
                              const QString& id,
                              const QString& cartRelative = QStringLiteral("cart.p8"),
                              const QString& buildRelative = QStringLiteral("build"),
                              const QString& outputRelative = QStringLiteral("out"))
{
    Q_UNUSED(repoRoot);
    BuildProfile profile = BuildProfile::create(PackageMode::SelectedCart, id);
    profile.name = QStringLiteral("Game %1").arg(id);
    profile.cartPath = cartRelative;
    profile.buildDir = buildRelative;
    profile.outputDir = outputRelative;
    profile.buildCia = true;
    profile.build3dsx = false;
    return profile;
}

QString makeFakeBuildDir(const QString& parentDir,
                         const QString& name,
                         const QString& sourceRoot,
                         const QJsonObject& options,
                         const QString& descriptiveName = QStringLiteral("pico8-virtual-console"),
                         bool writeMesonInfoJson = true,
                         bool writeBuildNinjaSource = true,
                         bool minimalBuildNinja = false)
{
    const QString dir = QDir(parentDir).filePath(name);
    QDir().mkpath(QDir(dir).filePath(QStringLiteral("meson-info")));

    QString ninja;
    if (minimalBuildNinja) {
        ninja = QStringLiteral("# pico8-virtual-console build tree\n"
                               "build p8vc-game.cia: CUSTOM_COMMAND\n"
                               "build p8vc-game.3dsx: CUSTOM_COMMAND\n");
    } else {
        ninja = QStringLiteral("# This is the build file for project \"pico8-virtual-console\"\n");
        if (writeBuildNinjaSource) {
            ninja += QStringLiteral("command = /usr/bin/meson --internal regenerate %1 .\n").arg(sourceRoot);
        }
        ninja += QStringLiteral("build p8vc-game.cia: CUSTOM_COMMAND\n"
                                "build p8vc-runtime.cia: CUSTOM_COMMAND\n"
                                "build p8vc-game.3dsx: CUSTOM_COMMAND\n"
                                "build p8vc-runtime.3dsx: CUSTOM_COMMAND\n");
    }
    writeTextFile(QDir(dir).filePath(QStringLiteral("build.ninja")), ninja.toUtf8());

    QJsonObject projectInfo;
    projectInfo.insert(QStringLiteral("descriptive_name"), descriptiveName);
    projectInfo.insert(QStringLiteral("version"), QStringLiteral("undefined"));
    writeTextFile(QDir(dir).filePath(QStringLiteral("meson-info/intro-projectinfo.json")),
                  QJsonDocument(projectInfo).toJson(QJsonDocument::Indented));

    if (writeMesonInfoJson) {
        QJsonObject directories;
        directories.insert(QStringLiteral("source"), sourceRoot);
        QJsonObject mesonInfo;
        mesonInfo.insert(QStringLiteral("directories"), directories);
        writeTextFile(QDir(dir).filePath(QStringLiteral("meson-info/meson-info.json")),
                      QJsonDocument(mesonInfo).toJson(QJsonDocument::Indented));
    }

    QJsonArray buildOptions;
    for (auto it = options.begin(); it != options.end(); ++it) {
        QJsonObject entry;
        entry.insert(QStringLiteral("name"), it.key());
        entry.insert(QStringLiteral("value"), it.value());
        buildOptions.append(entry);
    }
    writeTextFile(QDir(dir).filePath(QStringLiteral("meson-info/intro-buildoptions.json")),
                  QJsonDocument(buildOptions).toJson(QJsonDocument::Indented));

    return dir;
}

QMap<QString, QString> optionMap(const QStringList& arguments)
{
    QMap<QString, QString> map;
    for (const QString& argument : arguments) {
        if (!argument.startsWith(QStringLiteral("-D"))) {
            continue;
        }
        const QString body = argument.mid(2);
        const int equals = body.indexOf(QLatin1Char('='));
        if (equals < 0) {
            continue;
        }
        map.insert(body.left(equals), body.mid(equals + 1));
    }
    return map;
}

} // namespace

class TestProcess : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        clearFakeEnvironment();
    }

    void cleanup()
    {
        clearFakeEnvironment();
    }

    void targetSelectionAndConfigureArguments();
    void commandPlanAndExpectedArtifacts();
    void importExistingBuildDirectoryOptions();
    void environmentProbeParsingAndFakeToolbox();
    void environmentProbeHostFallbackWithoutToolbox();
    void environmentProbeContainerFailureDiagnostics();
    void environmentProbeHostFailureDiagnostics();
    void probeScriptEmitsStructuredMarkers();
    void environmentPreflightFailureBlocksBuild();
    void successfulMultiPhaseBuildAndReconfigure();
    void successfulThreeDsxOnlyBuild();
    void successfulRuntimeBuild();
    void failedBuildErrorSummaryMapping();
    void validationFailureStopsBeforeProcesses();
    void cancellationKillsProcessGroupAndReleasesLock();
    void destructorKillsRunningProcessAndReleasesLock();
    void exportFailureThenRetryWithoutRebuild();
    void saveLogWritesTimestampedLog();
};

void TestProcess::targetSelectionAndConfigureArguments()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    QVERIFY(QDir().mkpath(QDir(repoRoot).filePath(QStringLiteral("carts"))));

    QCOMPARE(MesonDriver::cartTarget(PackageMode::SelectedCart), QStringLiteral("game-cart"));
    QCOMPARE(MesonDriver::ciaTarget(PackageMode::SelectedCart), QStringLiteral("cia"));
    QCOMPARE(MesonDriver::threeDsxTarget(PackageMode::SelectedCart), QStringLiteral("game"));
    QCOMPARE(MesonDriver::cartTarget(PackageMode::StarfallRuntime), QStringLiteral("runtime-cart"));
    QCOMPARE(MesonDriver::ciaTarget(PackageMode::StarfallRuntime), QStringLiteral("runtime-cia"));
    QCOMPARE(MesonDriver::threeDsxTarget(PackageMode::StarfallRuntime), QStringLiteral("runtime"));

    MesonDriver driver(repoRoot, QStringLiteral("/custom/meson"));
    QCOMPARE(driver.repoRoot(), QDir::cleanPath(QDir(repoRoot).absolutePath()));
    QCOMPARE(driver.mesonProgram(), QStringLiteral("/custom/meson"));

    BuildProfile game = BuildProfile::create(PackageMode::SelectedCart, QStringLiteral("game-1"));
    game.name = QStringLiteral("Game One");
    game.cartPath = QStringLiteral("cart with space ü;#$.p8");
    game.menuIconsDir = QStringLiteral("menu icons");
    game.menuAudioDir = QStringLiteral("/tmp/audio dir;$");
    game.customIconPath = QDir(repoRoot).filePath(QStringLiteral("icons/icon é.png"));
    game.displayTitle = QStringLiteral("My Game");
    game.publisher = QStringLiteral("P8VC");
    game.internalTitle = QStringLiteral("MyGame");
    game.productCode = QStringLiteral("mg01");
    game.uniqueId = QStringLiteral("0xf8c90");
    game.buildDir = QStringLiteral("rel/build dir");
    game.outputDir = QStringLiteral("out");

    const QMap<QString, QString> values = optionMap(driver.configureArguments(game));
    QCOMPARE(values.value(QStringLiteral("cart")), QStringLiteral("cart with space ü;#$.p8"));
    QCOMPARE(values.value(QStringLiteral("menu_icons")), QStringLiteral("menu icons"));
    QCOMPARE(values.value(QStringLiteral("menu_audio")), QStringLiteral("/tmp/audio dir;$"));
    QCOMPARE(values.value(QStringLiteral("game_title")), QStringLiteral("My Game"));
    QCOMPARE(values.value(QStringLiteral("game_publisher")), QStringLiteral("P8VC"));
    QCOMPARE(values.value(QStringLiteral("game_internal_title")), QStringLiteral("MyGame"));
    QCOMPARE(values.value(QStringLiteral("game_product_code")), QStringLiteral("MG01"));
    QCOMPARE(values.value(QStringLiteral("game_unique_id")), QStringLiteral("0xF8C90"));
    QCOMPARE(values.value(QStringLiteral("game_icon")), QStringLiteral("icons/icon é.png"));
    QVERIFY(values.contains(QStringLiteral("cia_title")));
    QCOMPARE(values.value(QStringLiteral("cia_title")), QString());
    // No shell interpolation or quoting is placed into the option values.
    const QStringList rawArgs = driver.configureArguments(game);
    QVERIFY(rawArgs.contains(QStringLiteral("-Dcart=cart with space ü;#$.p8")));
    QVERIFY(rawArgs.contains(QStringLiteral("-Dmenu_audio=/tmp/audio dir;$")));

    // Disabled optional features are explicitly cleared.
    BuildProfile cleared = BuildProfile::create(PackageMode::SelectedCart, QStringLiteral("game-2"));
    cleared.cartPath = QDir(repoRoot).filePath(QStringLiteral("carts/c.p8"));
    cleared.menuIconsDir.clear();
    cleared.menuAudioDir.clear();
    cleared.customIconPath.clear();
    cleared.displayTitle = QStringLiteral("Clear");
    const QStringList clearedArgs = driver.configureArguments(cleared);
    QVERIFY(clearedArgs.contains(QStringLiteral("-Dmenu_icons=")));
    QVERIFY(clearedArgs.contains(QStringLiteral("-Dmenu_audio=")));
    QVERIFY(clearedArgs.contains(QStringLiteral("-Dgame_icon=")));
    QVERIFY(clearedArgs.contains(QStringLiteral("-Dcia_title=")));
    QCOMPARE(optionMap(clearedArgs).value(QStringLiteral("cart")), QStringLiteral("carts/c.p8"));

    // Starfall runtime identity is fixed regardless of editable-looking profile fields.
    BuildProfile runtime = BuildProfile::create(PackageMode::StarfallRuntime, QStringLiteral("rt-1"));
    runtime.cartPath = QStringLiteral("other.p8");
    runtime.displayTitle = QStringLiteral("Custom Title");
    runtime.publisher = QStringLiteral("Other Publisher");
    runtime.internalTitle = QStringLiteral("OtherInternal");
    runtime.productCode = QStringLiteral("OTHR");
    runtime.uniqueId = QStringLiteral("0xF8C90");
    runtime.customIconPath = QStringLiteral("custom.png");
    runtime.menuIconsDir = QStringLiteral("menus");
    runtime.menuAudioDir.clear();
    const QStringList runtimeArgs = driver.configureArguments(runtime);
    const QMap<QString, QString> runtimeMap = optionMap(runtimeArgs);
    QCOMPARE(runtimeMap.value(QStringLiteral("cart")), QStringLiteral("carts/starfall.p8"));
    QCOMPARE(runtimeMap.value(QStringLiteral("game_title")), QStringLiteral("P8VC Starfall"));
    QCOMPARE(runtimeMap.value(QStringLiteral("game_publisher")), QStringLiteral("P8VC"));
    QCOMPARE(runtimeMap.value(QStringLiteral("game_internal_title")), QStringLiteral("P8VCRun"));
    QCOMPARE(runtimeMap.value(QStringLiteral("game_product_code")), QStringLiteral("P8VR"));
    QCOMPARE(runtimeMap.value(QStringLiteral("game_unique_id")), QStringLiteral("0xF8C72"));
    QCOMPARE(runtimeMap.value(QStringLiteral("game_icon")), QString());
    QCOMPARE(runtimeMap.value(QStringLiteral("menu_icons")), QStringLiteral("menus"));
    QCOMPARE(runtimeMap.value(QStringLiteral("menu_audio")), QString());
    QCOMPARE(runtimeMap.value(QStringLiteral("cia_title")), QString());

    // Build directory resolution.
    QCOMPARE(driver.resolvedBuildDir(game), QDir::cleanPath(QDir(repoRoot).filePath(QStringLiteral("rel/build dir"))));
    BuildProfile absoluteBuild = game;
    absoluteBuild.buildDir = QStringLiteral("/tmp/absolute build dir");
    QCOMPARE(driver.resolvedBuildDir(absoluteBuild), QStringLiteral("/tmp/absolute build dir"));
    BuildProfile defaultBuild = game;
    defaultBuild.buildDir.clear();
    defaultBuild.id = QStringLiteral("abc-123");
    defaultBuild.name = QStringLiteral("My Game!");
    ProfileStore store(repoRoot);
    const QString expectedDefault = store.defaultBuildDir(defaultBuild);
    QVERIFY(expectedDefault.contains(QStringLiteral("build/builder/My-Game-")));
    QCOMPARE(driver.resolvedBuildDir(defaultBuild), expectedDefault);
    QCOMPARE(driver.resolvedBuildDir(defaultBuild, &store), expectedDefault);
}

void TestProcess::commandPlanAndExpectedArtifacts()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    MesonDriver driver(repoRoot, QStringLiteral("/usr/bin/meson"));

    BuildProfile profile = BuildProfile::create(PackageMode::SelectedCart, QStringLiteral("game-plan"));
    profile.name = QStringLiteral("Plan");
    profile.cartPath = QStringLiteral("cart.p8");
    profile.menuIconsDir = QStringLiteral("menus");
    profile.menuAudioDir.clear();
    profile.customIconPath.clear();
    profile.buildDir = QStringLiteral("build dir");
    profile.outputDir = QStringLiteral("out");
    profile.buildCia = true;
    profile.build3dsx = false;

    const QString buildDir = QDir::cleanPath(QDir(repoRoot).filePath(QStringLiteral("build dir")));
    const QStringList configureArgs = driver.configureArguments(profile);

    const ProcessCommand setup = driver.setupCommand(profile);
    QCOMPARE(setup.program, QStringLiteral("/usr/bin/meson"));
    QCOMPARE(setup.workingDirectory, QDir::cleanPath(QDir(repoRoot).absolutePath()));
    QCOMPARE(setup.arguments.value(0), QStringLiteral("setup"));
    QCOMPARE(setup.arguments.value(1), buildDir);
    QCOMPARE(setup.arguments.value(2), QDir::cleanPath(QDir(repoRoot).absolutePath()));
    QCOMPARE(setup.arguments.mid(3), configureArgs);

    const ProcessCommand reconfigure = driver.reconfigureCommand(profile);
    QCOMPARE(reconfigure.arguments.value(0), QStringLiteral("configure"));
    QCOMPARE(reconfigure.arguments.value(1), buildDir);
    QCOMPARE(reconfigure.arguments.mid(2), configureArgs);
    QVERIFY(!reconfigure.arguments.contains(QDir::cleanPath(QDir(repoRoot).absolutePath())));

    const QVector<ProcessCommand> newPlan = driver.configurePlan(profile, false);
    QCOMPARE(newPlan.size(), 1);
    QCOMPARE(newPlan.first().arguments, setup.arguments);
    const QVector<ProcessCommand> existingPlan = driver.configurePlan(profile, true);
    QCOMPARE(existingPlan.size(), 1);
    QCOMPARE(existingPlan.first().arguments, reconfigure.arguments);

    const ProcessCommand prepare = driver.prepareCartCommand(profile);
    QCOMPARE(prepare.program, QStringLiteral("/usr/bin/meson"));
    QCOMPARE(prepare.arguments, QStringList({QStringLiteral("compile"), QStringLiteral("-C"), buildDir, QStringLiteral("game-cart")}));

    const ProcessCommand runtime = driver.buildRuntimeCommand(profile);
    QCOMPARE(runtime.arguments, QStringList({QStringLiteral("compile"), QStringLiteral("-C"), buildDir, QStringLiteral("native")}));

    const ProcessCommand packageCia = driver.packageCommand(profile);
    QCOMPARE(packageCia.arguments, QStringList({QStringLiteral("compile"), QStringLiteral("-C"), buildDir, QStringLiteral("cia")}));

    profile.build3dsx = true;
    const ProcessCommand packageBoth = driver.packageCommand(profile);
    QCOMPARE(packageBoth.arguments, QStringList({QStringLiteral("compile"), QStringLiteral("-C"), buildDir, QStringLiteral("cia"), QStringLiteral("game")}));
    QCOMPARE(driver.expectedMesonArtifacts(profile),
             QStringList({QDir(buildDir).filePath(QStringLiteral("p8vc-game.cia")),
                          QDir(buildDir).filePath(QStringLiteral("p8vc-game.3dsx"))}));

    profile.buildCia = false;
    profile.build3dsx = true;
    const ProcessCommand package3dsx = driver.packageCommand(profile);
    QCOMPARE(package3dsx.arguments, QStringList({QStringLiteral("compile"), QStringLiteral("-C"), buildDir, QStringLiteral("game")}));
    QCOMPARE(driver.expectedMesonArtifacts(profile),
             QStringList({QDir(buildDir).filePath(QStringLiteral("p8vc-game.3dsx"))}));

    BuildProfile runtimeProfile = BuildProfile::create(PackageMode::StarfallRuntime, QStringLiteral("rt-plan"));
    runtimeProfile.buildDir = QStringLiteral("rt build");
    runtimeProfile.outputDir = QStringLiteral("out");
    runtimeProfile.buildCia = true;
    runtimeProfile.build3dsx = true;
    const QString runtimeBuildDir = QDir::cleanPath(QDir(repoRoot).filePath(QStringLiteral("rt build")));
    QCOMPARE(driver.prepareCartCommand(runtimeProfile).arguments,
             QStringList({QStringLiteral("compile"), QStringLiteral("-C"), runtimeBuildDir, QStringLiteral("runtime-cart")}));
    QCOMPARE(driver.packageCommand(runtimeProfile).arguments,
             QStringList({QStringLiteral("compile"), QStringLiteral("-C"), runtimeBuildDir, QStringLiteral("runtime-cia"), QStringLiteral("runtime")}));
    QCOMPARE(driver.expectedMesonArtifacts(runtimeProfile),
             QStringList({QDir(runtimeBuildDir).filePath(QStringLiteral("p8vc-runtime.cia")),
                          QDir(runtimeBuildDir).filePath(QStringLiteral("p8vc-runtime.3dsx"))}));

    const QVector<BuildStep> steps = driver.buildSteps(profile);
    QCOMPARE(steps.size(), 3);
    QVERIFY(steps[0].phase == BuildPhase::PrepareCart);
    QVERIFY(steps[1].phase == BuildPhase::BuildRuntime);
    QVERIFY(steps[2].phase == BuildPhase::Package);
    QVERIFY(!steps[0].id.isEmpty());
    QVERIFY(!steps[0].label.isEmpty());
}

void TestProcess::importExistingBuildDirectoryOptions()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    const QString sourceRoot = QDir::cleanPath(QDir(repoRoot).absolutePath());
    MesonDriver driver(repoRoot);

    QJsonObject options;
    options.insert(QStringLiteral("cart"), QStringLiteral("carts/imported cart.p8"));
    options.insert(QStringLiteral("menu_icons"), QStringLiteral("assets/icons"));
    options.insert(QStringLiteral("menu_audio"), QStringLiteral("assets/audio"));
    options.insert(QStringLiteral("cia_title"), QStringLiteral("Legacy Title"));
    options.insert(QStringLiteral("game_title"), QStringLiteral("Imported Title"));
    options.insert(QStringLiteral("game_publisher"), QStringLiteral("Imported Pub"));
    options.insert(QStringLiteral("game_internal_title"), QStringLiteral("ImportedInt"));
    options.insert(QStringLiteral("game_product_code"), QStringLiteral("AB12"));
    options.insert(QStringLiteral("game_unique_id"), QStringLiteral("0xF8C88"));
    options.insert(QStringLiteral("game_icon"), QStringLiteral("assets/icon.png"));
    options.insert(QStringLiteral("buildtype"), QStringLiteral("release"));

    const QString buildDir = makeFakeBuildDir(repoRoot, QStringLiteral("existing build"), sourceRoot, options);
    QString error;
    QVERIFY2(driver.isMesonBuildDirectory(buildDir, &error), qPrintable(error));
    QVERIFY(error.isEmpty());

    QString readError;
    const QJsonObject readOptions = driver.readBuildOptions(buildDir, &readError);
    QVERIFY(readError.isEmpty());
    QCOMPARE(readOptions.value(QStringLiteral("cart")).toString(), QStringLiteral("carts/imported cart.p8"));
    QCOMPARE(readOptions.value(QStringLiteral("game_title")).toString(), QStringLiteral("Imported Title"));
    QCOMPARE(readOptions.value(QStringLiteral("game_unique_id")).toString(), QStringLiteral("0xF8C88"));

    BuildProfile matching = BuildProfile::create(PackageMode::SelectedCart, QStringLiteral("match"));
    matching.cartPath = QDir(repoRoot).filePath(QStringLiteral("carts/imported cart.p8"));
    matching.menuIconsDir = QDir(repoRoot).filePath(QStringLiteral("assets/icons"));
    matching.menuAudioDir = QDir(repoRoot).filePath(QStringLiteral("assets/audio"));
    matching.displayTitle = QStringLiteral("Imported Title");
    matching.publisher = QStringLiteral("Imported Pub");
    matching.internalTitle = QStringLiteral("ImportedInt");
    matching.productCode = QStringLiteral("AB12");
    matching.uniqueId = QStringLiteral("0xF8C88");
    matching.customIconPath = QDir(repoRoot).filePath(QStringLiteral("assets/icon.png"));
    matching.outputDir = QStringLiteral("out");
    const QStringList noDiffs = driver.differences(readOptions, matching);
    QVERIFY2(noDiffs.isEmpty(), qPrintable(noDiffs.join(QStringLiteral(" | "))));

    BuildProfile changed = matching;
    changed.cartPath = QDir(repoRoot).filePath(QStringLiteral("carts/other.p8"));
    changed.menuIconsDir.clear();
    changed.displayTitle = QStringLiteral("Different Title");
    changed.uniqueId = QStringLiteral("0xF8C99");
    const QStringList diffs = driver.differences(readOptions, changed);
    QVERIFY(!diffs.isEmpty());
    const QString diffText = diffs.join(QLatin1Char('\n'));
    QVERIFY(diffText.contains(QStringLiteral("cart:")));
    QVERIFY(diffText.contains(QStringLiteral("menu_icons:")));
    QVERIFY(diffText.contains(QStringLiteral("game_title:")));
    QVERIFY(diffText.contains(QStringLiteral("game_unique_id:")));
    QVERIFY(diffText.contains(QStringLiteral("Different Title")));
    QVERIFY(!diffText.contains(QStringLiteral("game_internal_title:")));
    QVERIFY(!diffText.contains(QStringLiteral("game_publisher:")));

    // Legacy build directories only have cart/menu/cia_title options.
    QJsonObject legacyOptions;
    legacyOptions.insert(QStringLiteral("cart"), QStringLiteral("carts/imported cart.p8"));
    legacyOptions.insert(QStringLiteral("menu_icons"), QStringLiteral("assets/icons"));
    legacyOptions.insert(QStringLiteral("menu_audio"), QStringLiteral("assets/audio"));
    legacyOptions.insert(QStringLiteral("cia_title"), QStringLiteral("Legacy Only"));
    BuildProfile legacyProfile = BuildProfile::create(PackageMode::SelectedCart, QStringLiteral("legacy"));
    legacyProfile.displayTitle = QStringLiteral("Legacy Only");
    legacyProfile.cartPath = QDir(repoRoot).filePath(QStringLiteral("carts/imported cart.p8"));
    legacyProfile.menuIconsDir = QDir(repoRoot).filePath(QStringLiteral("assets/icons"));
    legacyProfile.menuAudioDir = QDir(repoRoot).filePath(QStringLiteral("assets/audio"));
    legacyProfile.outputDir = QStringLiteral("out");
    const QStringList legacyDiffs = driver.differences(legacyOptions, legacyProfile);
    QVERIFY2(legacyDiffs.isEmpty(), qPrintable(legacyDiffs.join(QStringLiteral(" | "))));

    QString legacyDir = makeFakeBuildDir(repoRoot, QStringLiteral("legacy build"), sourceRoot, legacyOptions);
    auto importedLegacy = driver.importProfile(legacyDir, QStringLiteral("legacy-id"));
    QVERIFY(importedLegacy.has_value());
    QCOMPARE(importedLegacy->id, QStringLiteral("legacy-id"));
    QVERIFY(importedLegacy->mode == PackageMode::SelectedCart);
    QCOMPARE(importedLegacy->displayTitle, QStringLiteral("Legacy Only"));
    QCOMPARE(importedLegacy->cartPath, QDir::cleanPath(QDir(repoRoot).filePath(QStringLiteral("carts/imported cart.p8"))));
    QCOMPARE(importedLegacy->menuIconsDir, QDir::cleanPath(QDir(repoRoot).filePath(QStringLiteral("assets/icons"))));
    QCOMPARE(importedLegacy->menuAudioDir, QDir::cleanPath(QDir(repoRoot).filePath(QStringLiteral("assets/audio"))));
    QCOMPARE(importedLegacy->publisher, QStringLiteral("P8VC"));
    QCOMPARE(importedLegacy->internalTitle, QStringLiteral("P8VCGame"));
    QCOMPARE(importedLegacy->productCode, QStringLiteral("P8VG"));
    QCOMPARE(importedLegacy->uniqueId, QStringLiteral("0xF8C73"));
    QVERIFY(importedLegacy->customIconPath.isEmpty());
    QCOMPARE(importedLegacy->buildDir, QDir::cleanPath(legacyDir));

    auto imported = driver.importProfile(buildDir, QStringLiteral("imported-id"));
    QVERIFY(imported.has_value());
    QCOMPARE(imported->id, QStringLiteral("imported-id"));
    QVERIFY(imported->mode == PackageMode::SelectedCart);
    QCOMPARE(imported->cartPath, QDir::cleanPath(QDir(repoRoot).filePath(QStringLiteral("carts/imported cart.p8"))));
    QCOMPARE(imported->displayTitle, QStringLiteral("Imported Title"));
    QCOMPARE(imported->publisher, QStringLiteral("Imported Pub"));
    QCOMPARE(imported->internalTitle, QStringLiteral("ImportedInt"));
    QCOMPARE(imported->productCode, QStringLiteral("AB12"));
    QCOMPARE(imported->uniqueId, QStringLiteral("0xF8C88"));
    QCOMPARE(imported->customIconPath, QDir::cleanPath(QDir(repoRoot).filePath(QStringLiteral("assets/icon.png"))));
    QCOMPARE(imported->buildDir, QDir::cleanPath(buildDir));

    // Runtime build options infer StarfallRuntime and keep fixed identity.
    QJsonObject runtimeOptions;
    runtimeOptions.insert(QStringLiteral("cart"), QStringLiteral("carts/starfall.p8"));
    runtimeOptions.insert(QStringLiteral("game_title"), QStringLiteral("P8VC Starfall"));
    runtimeOptions.insert(QStringLiteral("game_publisher"), QStringLiteral("P8VC"));
    runtimeOptions.insert(QStringLiteral("game_internal_title"), QStringLiteral("P8VCRun"));
    runtimeOptions.insert(QStringLiteral("game_product_code"), QStringLiteral("P8VR"));
    runtimeOptions.insert(QStringLiteral("game_unique_id"), QStringLiteral("0xF8C72"));
    runtimeOptions.insert(QStringLiteral("menu_icons"), QString());
    runtimeOptions.insert(QStringLiteral("menu_audio"), QString());
    runtimeOptions.insert(QStringLiteral("game_icon"), QString());
    runtimeOptions.insert(QStringLiteral("cia_title"), QString());
    const QString runtimeDir = makeFakeBuildDir(repoRoot, QStringLiteral("runtime build"), sourceRoot, runtimeOptions);
    auto importedRuntime = driver.importProfile(runtimeDir, QStringLiteral("rt-import"));
    QVERIFY(importedRuntime.has_value());
    QVERIFY(importedRuntime->mode == PackageMode::StarfallRuntime);
    QCOMPARE(importedRuntime->displayTitle, QStringLiteral("P8VC Starfall"));
    QCOMPARE(importedRuntime->internalTitle, QStringLiteral("P8VCRun"));
    QCOMPARE(importedRuntime->productCode, QStringLiteral("P8VR"));
    QCOMPARE(importedRuntime->uniqueId, QStringLiteral("0xF8C72"));
    QCOMPARE(importedRuntime->buildDir, QDir::cleanPath(runtimeDir));

    // importOptions fills a profile in place.
    BuildProfile direct = BuildProfile::create(PackageMode::SelectedCart, QStringLiteral("direct"));
    driver.importOptions(readOptions, &direct);
    QCOMPARE(direct.displayTitle, QStringLiteral("Imported Title"));
    QCOMPARE(direct.uniqueId, QStringLiteral("0xF8C88"));
    QCOMPARE(direct.productCode, QStringLiteral("AB12"));

    // Minimal build.ninja with target ownership and no source metadata is accepted.
    const QString minimalDir = makeFakeBuildDir(repoRoot, QStringLiteral("minimal build"), sourceRoot, options,
                                                QStringLiteral("pico8-virtual-console"), false, false, true);
    QString minimalError;
    QVERIFY2(driver.isMesonBuildDirectory(minimalDir, &minimalError), qPrintable(minimalError));
    auto importedMinimal = driver.importProfile(minimalDir);
    QVERIFY(importedMinimal.has_value());
    QVERIFY(!importedMinimal->id.isEmpty());

    // Ownership failures.
    const QString wrongProjectDir = makeFakeBuildDir(repoRoot, QStringLiteral("wrong project"), sourceRoot, options,
                                                     QStringLiteral("other-project"));
    QVERIFY(!driver.isMesonBuildDirectory(wrongProjectDir, &error));
    QVERIFY(error.contains(QStringLiteral("different Meson project")));

    const QString otherSource = QStringLiteral("/tmp/definitely-not-this-repo");
    const QString wrongSourceDir = makeFakeBuildDir(repoRoot, QStringLiteral("wrong source"), otherSource, options);
    QVERIFY(!driver.isMesonBuildDirectory(wrongSourceDir, &error));
    QVERIFY(error.contains(QStringLiteral("different source tree")));

    const QString noNinjaDir = QDir(repoRoot).filePath(QStringLiteral("no ninja"));
    QDir().mkpath(QDir(noNinjaDir).filePath(QStringLiteral("meson-info")));
    writeTextFile(QDir(noNinjaDir).filePath(QStringLiteral("meson-info/intro-projectinfo.json")),
                  QByteArrayLiteral("{\"descriptive_name\":\"pico8-virtual-console\"}"));
    QVERIFY(!driver.isMesonBuildDirectory(noNinjaDir, &error));
    QVERIFY(error.contains(QStringLiteral("build.ninja")));

    QVERIFY(!driver.isMesonBuildDirectory(QDir(repoRoot).filePath(QStringLiteral("does-not-exist")), &error));
    QVERIFY(!error.isEmpty());
    QVERIFY(!driver.importProfile(wrongProjectDir).has_value());
    QVERIFY(!driver.importProfile(QDir(repoRoot).filePath(QStringLiteral("does-not-exist"))).has_value());

    // Missing/invalid introspection files.
    QJsonObject noOptions = driver.readBuildOptions(QDir(repoRoot).filePath(QStringLiteral("does-not-exist")), &readError);
    QVERIFY(!readError.isEmpty());
    QVERIFY(noOptions.isEmpty());
    QFile::remove(QDir(buildDir).filePath(QStringLiteral("meson-info/intro-buildoptions.json")));
    writeTextFile(QDir(buildDir).filePath(QStringLiteral("meson-info/intro-buildoptions.json")),
                  QByteArrayLiteral("not json"));
    readError.clear();
    QVERIFY(driver.readBuildOptions(buildDir, &readError).isEmpty());
    QVERIFY(!readError.isEmpty());

    // A build directory is relative to repoRoot when not absolute.
    QJsonObject relativeOptions = options;
    const QString relDirName = QStringLiteral("relative build");
    makeFakeBuildDir(repoRoot, relDirName, sourceRoot, relativeOptions);
    QString relativeError;
    QVERIFY2(driver.isMesonBuildDirectory(relDirName, &relativeError), qPrintable(relativeError));
    QVERIFY(!driver.readBuildOptions(relDirName, &relativeError).isEmpty());
    QVERIFY(!readOptions.isEmpty());
}

void TestProcess::environmentProbeParsingAndFakeToolbox()
{
    const QString repoRoot = sourceRepoRoot();
    QVERIFY2(QFileInfo(QDir(repoRoot).filePath(QStringLiteral("meson.build"))).exists(), qPrintable(repoRoot));

    // EnvironmentReport::ok is false only on Error.
    {
        EnvironmentReport report;
        report.checks.append(EnvironmentCheck{QStringLiteral("a"), CheckStatus::Ok, QStringLiteral("ok"), QString()});
        report.checks.append(EnvironmentCheck{QStringLiteral("b"), CheckStatus::Info, QStringLiteral("info"), QString()});
        report.checks.append(EnvironmentCheck{QStringLiteral("c"), CheckStatus::Warning, QStringLiteral("warn"), QString()});
        QVERIFY(report.ok());
        report.checks.append(EnvironmentCheck{QStringLiteral("d"), CheckStatus::Error, QStringLiteral("err"), QStringLiteral("fix")});
        QVERIFY(!report.ok());
    }

    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString toolboxArgsLog = QDir(temp.path()).filePath(QStringLiteral("toolbox-args.txt"));
    const QString toolboxStdinLog = QDir(temp.path()).filePath(QStringLiteral("toolbox-stdin.txt"));
    qputenv("FAKE_TOOLBOX_ARGS_LOG", toolboxArgsLog.toUtf8());
    qputenv("FAKE_TOOLBOX_STDIN_LOG", toolboxStdinLog.toUtf8());

    const QString fakeToolbox = QDir(temp.path()).filePath(QStringLiteral("fake toolbox.sh"));
    const QByteArray fakeToolboxScript = QByteArrayLiteral(R"SH(#!/usr/bin/env bash
set -u
if [ -n "${FAKE_TOOLBOX_ARGS_LOG:-}" ]; then
    printf '%s\n' "$@" > "$FAKE_TOOLBOX_ARGS_LOG"
fi
if [ -n "${FAKE_TOOLBOX_STDIN_LOG:-}" ]; then
    cat > "$FAKE_TOOLBOX_STDIN_LOG"
else
    cat >/dev/null
fi
cat <<'EOF'
P8VC_CHECK ok|DEVKITPRO|/opt/devkitpro|
P8VC_CHECK ok|arm-none-eabi-cmake|/opt/devkitpro/portlibs/3ds/bin/arm-none-eabi-cmake|
P8VC_CHECK ok|cmake|/usr/bin/cmake (3.28)|
P8VC_CHECK ok|ninja|/usr/bin/ninja (1.11)|
P8VC_CHECK ok|python|/usr/bin/python (3.12)|
P8VC_CHECK error|Pillow|Pillow missing|Install Pillow in devkitpro
P8VC_CHECK warn|repository visibility|visible with warning|
P8VC_CHECK info|makerom|cached archive|cache note
P8VC_CHECK ok|bannertool|cached archive|
P8VC_CHECK bogus|ignored|line|
malformed line
P8VC_CHECK ok|skippedline
P8VC_PROBE_DONE
EOF
exit 0
)SH");
    QVERIFY(writeTextFile(fakeToolbox, fakeToolboxScript, true));

    EnvironmentProbe probe(repoRoot, fakeToolbox, QStringLiteral("meson"), QStringLiteral("python3"));
    const EnvironmentReport report = probe.probeAll();

    const EnvironmentCheck* devkitpro = findCheck(report, QStringLiteral("DEVKITPRO"));
    QVERIFY(devkitpro);
    QVERIFY(devkitpro->status == CheckStatus::Ok);
    QCOMPARE(devkitpro->detail, QStringLiteral("/opt/devkitpro"));

    const EnvironmentCheck* armCmake = findCheck(report, QStringLiteral("arm-none-eabi-cmake"));
    QVERIFY(armCmake);
    QVERIFY(armCmake->status == CheckStatus::Ok);

    const EnvironmentCheck* pillow = findCheck(report, QStringLiteral("Pillow"));
    QVERIFY(pillow);
    QVERIFY(pillow->status == CheckStatus::Error);
    QCOMPARE(pillow->detail, QStringLiteral("Pillow missing"));
    QCOMPARE(pillow->remedy, QStringLiteral("Install Pillow in devkitpro"));

    const EnvironmentCheck* visibility = findCheck(report, QStringLiteral("repository visibility"));
    QVERIFY(visibility);
    QVERIFY(visibility->status == CheckStatus::Warning);

    const EnvironmentCheck* makerom = findCheck(report, QStringLiteral("makerom"));
    QVERIFY(makerom);
    QVERIFY(makerom->status == CheckStatus::Info);
    QCOMPARE(makerom->remedy, QStringLiteral("cache note"));

    const EnvironmentCheck* bannertool = findCheck(report, QStringLiteral("bannertool"));
    QVERIFY(bannertool);
    QVERIFY(bannertool->status == CheckStatus::Ok);
    QVERIFY(bannertool->remedy.isEmpty());

    QVERIFY(!findCheck(report, QStringLiteral("ignored")));
    QVERIFY(!findCheck(report, QStringLiteral("skippedline")));
    QVERIFY(!report.ok());

    // Host checks are present and pass on the supported host.
    const EnvironmentCheck* hostMeson = findCheck(report, QStringLiteral("meson"));
    QVERIFY(hostMeson);
    QVERIFY(hostMeson->status == CheckStatus::Ok);
    const EnvironmentCheck* hostCheckout = findCheck(report, QStringLiteral("checkout"));
    QVERIFY(hostCheckout);
    QVERIFY(hostCheckout->status == CheckStatus::Ok);
    QVERIFY(findCheck(report, QStringLiteral("ninja")));
    QVERIFY(findCheck(report, QStringLiteral("python")));
    QVERIFY(findCheck(report, QStringLiteral("C++17 compiler")));
    QVERIFY(findCheck(report, QStringLiteral("pkg-config")));
    QVERIFY(findCheck(report, QStringLiteral("toolbox executable")));

    const QStringList toolboxArgs = readLines(toolboxArgsLog);
    QVERIFY(toolboxArgs.contains(QStringLiteral("run")));
    QVERIFY(toolboxArgs.contains(QStringLiteral("--container")));
    QVERIFY(toolboxArgs.contains(QStringLiteral("devkitpro")));
    QVERIFY(toolboxArgs.contains(QStringLiteral("bash")));
    QVERIFY(toolboxArgs.contains(QStringLiteral("-l")));
    QVERIFY(toolboxArgs.contains(QStringLiteral("-s")));
    QVERIFY(toolboxArgs.contains(QDir::cleanPath(QDir(repoRoot).absolutePath())));
    QFile stdinFile(toolboxStdinLog);
    QVERIFY(stdinFile.open(QIODevice::ReadOnly));
    const QByteArray stdinData = stdinFile.readAll();
    QVERIFY(stdinData.contains("P8VC_CHECK"));
    QVERIFY(stdinData.contains("DEVKITPRO"));

    // Host-side cache checks are appended when the container probe omits them.
    const QString cacheBuildDir = QDir(temp.path()).filePath(QStringLiteral("cache build"));
    QDir().mkpath(QDir(cacheBuildDir).filePath(QStringLiteral("p8vc-game.cia.p")));
    writeTextFile(QDir(cacheBuildDir).filePath(QStringLiteral("p8vc-game.cia.p/makerom-v0.19.0-ubuntu_x86_64.zip")),
                  QByteArrayLiteral("makerom"));
    writeTextFile(QDir(cacheBuildDir).filePath(QStringLiteral("p8vc-game.cia.p/bannertool-1.2.3-linux.tar.gz")),
                  QByteArrayLiteral("bannertool"));
    const QString okToolbox = QDir(temp.path()).filePath(QStringLiteral("fake toolbox ok.sh"));
    const QByteArray okToolboxScript = QByteArrayLiteral(R"SH(#!/usr/bin/env bash
set -u
cat >/dev/null || true
printf 'P8VC_CHECK ok|DEVKITPRO|/opt/devkitpro|\n'
printf 'P8VC_PROBE_DONE\n'
exit 0
)SH");
    QVERIFY(writeTextFile(okToolbox, okToolboxScript, true));
    EnvironmentProbe cacheProbe(repoRoot, okToolbox, QStringLiteral("meson"), QStringLiteral("python3"));
    const EnvironmentReport cacheReport = cacheProbe.probeAll(cacheBuildDir);
    QVERIFY(cacheReport.ok());
    const EnvironmentCheck* cachedMakerom = findCheck(cacheReport, QStringLiteral("makerom"));
    QVERIFY(cachedMakerom);
    QVERIFY(cachedMakerom->status == CheckStatus::Ok);
    QVERIFY(cachedMakerom->detail.contains(QStringLiteral("cached")));
    QVERIFY(cachedMakerom->detail.contains(QStringLiteral("makerom")));
    const EnvironmentCheck* cachedBanner = findCheck(cacheReport, QStringLiteral("bannertool"));
    QVERIFY(cachedBanner);
    QVERIFY(cachedBanner->status == CheckStatus::Ok);
    QVERIFY(cachedBanner->detail.contains(QStringLiteral("cached")));

    // Existing build dir without cache reports informational download status.
    const QString emptyBuildDir = QDir(temp.path()).filePath(QStringLiteral("empty build dir"));
    QDir().mkpath(emptyBuildDir);
    const EnvironmentReport uncachedReport = cacheProbe.probeAll(emptyBuildDir);
    const EnvironmentCheck* uncachedMakerom = findCheck(uncachedReport, QStringLiteral("makerom"));
    QVERIFY(uncachedMakerom);
    QVERIFY(uncachedMakerom->status == CheckStatus::Info);
    QVERIFY(uncachedMakerom->detail.contains(QStringLiteral("not cached")));

    // No buildDir supplied still yields informational cache status.
    const EnvironmentReport noBuildReport = cacheProbe.probeAll();
    const EnvironmentCheck* noBuildMakerom = findCheck(noBuildReport, QStringLiteral("makerom"));
    QVERIFY(noBuildMakerom);
    QVERIFY(noBuildMakerom->status == CheckStatus::Info);

    QVERIFY(!cacheProbe.probeHost().checks.isEmpty());
    QVERIFY(!cacheProbe.probeContainer().checks.isEmpty());
}

void TestProcess::environmentProbeHostFallbackWithoutToolbox()
{
    const QString repoRoot = sourceRepoRoot();
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString missingToolbox = QDir(temp.path()).filePath(QStringLiteral("no-such-toolbox"));
    EnvironmentProbe probe(repoRoot, missingToolbox, QStringLiteral("meson"), QStringLiteral("python3"));
    QElapsedTimer timer;
    timer.start();
    const EnvironmentReport report = probe.probeAll(QDir(temp.path()).filePath(QStringLiteral("build")));
    QVERIFY(timer.elapsed() < 10000);

    const EnvironmentCheck* toolbox = findCheck(report, QStringLiteral("toolbox executable"));
    QVERIFY(toolbox);
    QVERIFY(toolbox->status == CheckStatus::Error);
    QVERIFY(!toolbox->remedy.isEmpty());

    const EnvironmentCheck* fallback = findCheck(report, QStringLiteral("Container probe"));
    QVERIFY(fallback);
    QVERIFY(fallback->status == CheckStatus::Info);
    QVERIFY(fallback->detail.contains(QStringLiteral("host-only")));
    QVERIFY(!report.ok());

    // probeContainer itself also fails gracefully and quickly.
    const EnvironmentReport container = probe.probeContainer();
    QVERIFY(!container.checks.isEmpty());
    const EnvironmentCheck* containerError = findCheck(container, QStringLiteral("Toolbox container"));
    QVERIFY(containerError);
    QVERIFY(containerError->status == CheckStatus::Error);

    // Non-executable toolbox is reported as an error, not a crash.
    const QString badToolbox = QDir(temp.path()).filePath(QStringLiteral("not executable"));
    QVERIFY(writeTextFile(badToolbox, QByteArrayLiteral("#!/bin/sh\nexit 0\n"), false));
    EnvironmentProbe badProbe(repoRoot, badToolbox, QStringLiteral("meson"), QStringLiteral("python3"));
    const EnvironmentReport badReport = badProbe.probeHost();
    const EnvironmentCheck* badCheck = findCheck(badReport, QStringLiteral("toolbox executable"));
    QVERIFY(badCheck);
    QVERIFY(badCheck->status == CheckStatus::Error);
    QVERIFY(badCheck->detail.contains(QStringLiteral("not executable")));
}

void TestProcess::environmentProbeContainerFailureDiagnostics()
{
    const QString repoRoot = sourceRepoRoot();
    QTemporaryDir temp;
    QVERIFY(temp.isValid());

    auto writeScript = [&](const QString& name, const QByteArray& body) {
        const QString path = QDir(temp.path()).filePath(name);
        return writeTextFile(path, body, true) ? path : QString();
    };

    // Missing container: toolbox exits with a "not found" error and no checks.
    const QString missingContainerToolbox = writeScript(
        QStringLiteral("toolbox-missing-container.sh"),
        QByteArrayLiteral(R"SH(#!/usr/bin/env bash
cat >/dev/null || true
printf 'Error: container devkitpro not found\n' >&2
exit 1
)SH"));
    QVERIFY(!missingContainerToolbox.isEmpty());
    EnvironmentProbe missingProbe(repoRoot, missingContainerToolbox,
                                  QStringLiteral("meson"), QStringLiteral("python3"));
    const EnvironmentReport missingReport = missingProbe.probeContainer();
    const EnvironmentCheck* missingCheck = findCheck(missingReport, QStringLiteral("Toolbox container"));
    QVERIFY(missingCheck);
    QVERIFY(missingCheck->status == CheckStatus::Error);
    QVERIFY(missingCheck->detail.contains(QStringLiteral("not found")));
    QVERIFY(missingCheck->remedy.contains(QStringLiteral("toolbox create --container devkitpro")));
    QVERIFY(!missingCheck->remedy.contains(QStringLiteral("Install/start Toolbx")));

    // Stopped or busy container: toolbox fails to start it.
    const QString stoppedToolbox = writeScript(
        QStringLiteral("toolbox-stopped.sh"),
        QByteArrayLiteral(R"SH(#!/usr/bin/env bash
cat >/dev/null || true
printf 'Error: failed to start container devkitpro: container is busy\n' >&2
exit 125
)SH"));
    QVERIFY(!stoppedToolbox.isEmpty());
    EnvironmentProbe stoppedProbe(repoRoot, stoppedToolbox,
                                  QStringLiteral("meson"), QStringLiteral("python3"));
    const EnvironmentReport stoppedReport = stoppedProbe.probeContainer();
    const EnvironmentCheck* stoppedCheck = findCheck(stoppedReport, QStringLiteral("Toolbox container"));
    QVERIFY(stoppedCheck);
    QVERIFY(stoppedCheck->status == CheckStatus::Error);
    QVERIFY(stoppedCheck->detail.contains(QStringLiteral("stopped or busy")));
    QVERIFY(stoppedCheck->remedy.contains(QStringLiteral("toolbox run --container devkitpro true")));

    // Missing toolbox CLI is not confused with a stopped container.
    const QString absentToolbox = QDir(temp.path()).filePath(QStringLiteral("absent-toolbox"));
    EnvironmentProbe absentProbe(repoRoot, absentToolbox,
                                 QStringLiteral("meson"), QStringLiteral("python3"));
    const EnvironmentReport absentReport = absentProbe.probeContainer();
    const EnvironmentCheck* absentCheck = findCheck(absentReport, QStringLiteral("Toolbox container"));
    QVERIFY(absentCheck);
    QVERIFY(absentCheck->status == CheckStatus::Error);
    QVERIFY(absentCheck->remedy.contains(QStringLiteral("Install Toolbx")));
    QVERIFY(!absentCheck->remedy.contains(QStringLiteral("toolbox run")));

    // Non-executable toolbox points at chmod rather than installation.
    const QString badToolbox = QDir(temp.path()).filePath(QStringLiteral("bad-toolbox"));
    QVERIFY(writeTextFile(badToolbox, QByteArrayLiteral("#!/bin/sh\nexit 0\n"), false));
    EnvironmentProbe badProbe(repoRoot, badToolbox,
                              QStringLiteral("meson"), QStringLiteral("python3"));
    const EnvironmentReport badReport = badProbe.probeContainer();
    const EnvironmentCheck* badCheck = findCheck(badReport, QStringLiteral("Toolbox container"));
    QVERIFY(badCheck);
    QVERIFY(badCheck->status == CheckStatus::Error);
    QVERIFY(badCheck->remedy.contains(QStringLiteral("chmod +x")));
}

void TestProcess::environmentProbeHostFailureDiagnostics()
{
    const QString repoRoot = sourceRepoRoot();
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString missingMeson = QDir(temp.path()).filePath(QStringLiteral("no-such-meson"));
    const QString missingPython = QDir(temp.path()).filePath(QStringLiteral("no-such-python"));
    const QString missingToolbox = QDir(temp.path()).filePath(QStringLiteral("no-such-toolbox"));
    const QString emptyRepo = QDir(temp.path()).filePath(QStringLiteral("empty checkout"));
    QVERIFY(QDir().mkpath(emptyRepo));

    EnvironmentProbe probe(emptyRepo, missingToolbox, missingMeson, missingPython);
    const EnvironmentReport host = probe.probeHost();
    QVERIFY(!host.ok());

    const EnvironmentCheck* meson = findCheck(host, QStringLiteral("meson"));
    QVERIFY(meson);
    QVERIFY(meson->status == CheckStatus::Error);
    QVERIFY(meson->remedy.contains(QStringLiteral("pip install --user meson")));

    const EnvironmentCheck* python = findCheck(host, QStringLiteral("python"));
    QVERIFY(python);
    QVERIFY(python->status == CheckStatus::Error);
    QVERIFY(python->remedy.contains(QStringLiteral("python3")));

    const EnvironmentCheck* toolbox = findCheck(host, QStringLiteral("toolbox executable"));
    QVERIFY(toolbox);
    QVERIFY(toolbox->status == CheckStatus::Error);
    QVERIFY(toolbox->remedy.contains(QStringLiteral("Install Toolbx")));

    const EnvironmentCheck* checkout = findCheck(host, QStringLiteral("checkout"));
    QVERIFY(checkout);
    QVERIFY(checkout->status == CheckStatus::Error);
    QVERIFY(checkout->remedy.contains(QStringLiteral("complete pico8-virtual-console checkout")));

    const EnvironmentReport all = probe.probeAll(QDir(temp.path()).filePath(QStringLiteral("build")));
    const EnvironmentCheck* fallback = findCheck(all, QStringLiteral("Container probe"));
    QVERIFY(fallback);
    QVERIFY(fallback->status == CheckStatus::Info);
    QVERIFY(fallback->detail.contains(QStringLiteral("host-only")));
    QVERIFY(fallback->remedy.contains(QStringLiteral("Install Toolbx")));
}

void TestProcess::probeScriptEmitsStructuredMarkers()
{
    const QString repoRoot = sourceRepoRoot();
    const QString script = EnvironmentProbe::repoProbeScript(repoRoot);
    QVERIFY2(QFileInfo(script).isExecutable(), qPrintable(script));

    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString buildDir = QDir(temp.path()).filePath(QStringLiteral("cache"));
    QDir().mkpath(QDir(buildDir).filePath(QStringLiteral("p8vc-game.cia.p")));
    writeTextFile(QDir(buildDir).filePath(QStringLiteral("p8vc-game.cia.p/makerom-v0.19.0-ubuntu_x86_64.zip")),
                  QByteArrayLiteral("cached"));
    writeTextFile(QDir(buildDir).filePath(QStringLiteral("p8vc-game.cia.p/bannertool-1.2.3-linux.tar.gz")),
                  QByteArrayLiteral("cached"));

    QProcess process;
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(script, {QStringLiteral("--repo"), repoRoot, QStringLiteral("--build-dir"), buildDir});
    QVERIFY(process.waitForStarted(5000));
    QVERIFY(process.waitForFinished(15000));
    QCOMPARE(process.exitCode(), 0);
    const QString output = QString::fromUtf8(process.readAllStandardOutput());
    const QStringList lines = output.split(QRegularExpression(QStringLiteral("[\\r\\n]+")), Qt::SkipEmptyParts);
    const QStringList requiredNames = {
        QStringLiteral("DEVKITPRO"), QStringLiteral("arm-none-eabi-cmake"), QStringLiteral("cmake"),
        QStringLiteral("ninja"), QStringLiteral("python"), QStringLiteral("Pillow"),
        QStringLiteral("libctru/Citro"), QStringLiteral("curl"), QStringLiteral("sha256sum"),
        QStringLiteral("bsdtar"), QStringLiteral("smdhtool"), QStringLiteral("3dsxtool"),
        QStringLiteral("repository visibility"), QStringLiteral("makerom"), QStringLiteral("bannertool"),
    };
    QStringList seenNames;
    bool seenRepoOk = false;
    bool seenMakeromCached = false;
    bool seenBannerCached = false;
    for (const QString& line : lines) {
        if (!line.startsWith(QStringLiteral("P8VC_CHECK "))) {
            continue;
        }
        const QString payload = line.mid(QStringLiteral("P8VC_CHECK ").size());
        const QStringList fields = payload.split(QLatin1Char('|'));
        QVERIFY2(fields.size() >= 3, qPrintable(line));
        const QString status = fields.at(0).trimmed();
        QVERIFY2(status == QStringLiteral("ok") || status == QStringLiteral("info")
                     || status == QStringLiteral("warn") || status == QStringLiteral("error"),
                 qPrintable(line));
        const QString name = fields.at(1).trimmed();
        seenNames << name;
        if (name == QStringLiteral("repository visibility") && status == QStringLiteral("ok")) {
            seenRepoOk = true;
        }
        if (name == QStringLiteral("makerom") && status == QStringLiteral("ok") && fields.at(2).contains(QStringLiteral("cached"))) {
            seenMakeromCached = true;
        }
        if (name == QStringLiteral("bannertool") && status == QStringLiteral("ok") && fields.at(2).contains(QStringLiteral("cached"))) {
            seenBannerCached = true;
        }
    }
    QVERIFY(output.contains(QStringLiteral("P8VC_PROBE_DONE")));
    for (const QString& name : requiredNames) {
        QVERIFY2(seenNames.contains(name), qPrintable(name));
    }
    QVERIFY(seenRepoOk);
    QVERIFY(seenMakeromCached);
    QVERIFY(seenBannerCached);
}

void TestProcess::environmentPreflightFailureBlocksBuild()
{
    const QString repoRoot = sourceRepoRoot();
    const QString cart = QDir(repoRoot).filePath(QStringLiteral("carts/starfall.p8"));
    QVERIFY2(QFileInfo(cart).isFile(), qPrintable(cart));

    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString fakeToolbox = QDir(temp.path()).filePath(QStringLiteral("failing toolbox.sh"));
    const QByteArray script = QByteArrayLiteral(R"SH(#!/usr/bin/env bash
set -u
cat >/dev/null || true
printf 'P8VC_CHECK error|DEVKITPRO|DEVKITPRO is not set|Install devkitPro 3DS packages in the container.\n'
printf 'P8VC_CHECK ok|makerom|cached|\n'
printf 'P8VC_CHECK ok|bannertool|cached|\n'
printf 'P8VC_PROBE_DONE\n'
exit 0
)SH");
    QVERIFY(writeTextFile(fakeToolbox, script, true));

    BuildProfile profile = BuildProfile::create(PackageMode::SelectedCart, QStringLiteral("preflight-profile"));
    profile.name = QStringLiteral("Preflight");
    profile.cartPath = cart;
    profile.buildDir = QDir(temp.path()).filePath(QStringLiteral("preflight build"));
    profile.outputDir = QDir(temp.path()).filePath(QStringLiteral("preflight out"));

    BuildOptions options;
    options.standalone = false;
    options.runEnvironmentPreflight = true;
    options.toolboxProgram = fakeToolbox;
    BuildController controller(repoRoot, options);
    QSignalSpy finishedSpy(&controller, &BuildController::finished);
    QSignalSpy failedSpy(&controller, &BuildController::failed);
    QSignalSpy phaseSpy(&controller, &BuildController::phaseChanged);
    controller.start(profile);
    QVERIFY(waitFor([&] { return finishedSpy.count() >= 1 && !controller.isRunning(); }, 10000));
    QCOMPARE(finishedSpy.count(), 1);
    QCOMPARE(failedSpy.count(), 1);
    const BuildResult result = controller.lastResult();
    QVERIFY(!result.success);
    QVERIFY(result.finalPhase == BuildPhase::Failed);
    QVERIFY2(result.errorSummary.toLower().contains(QStringLiteral("devkitpro")), qPrintable(result.errorSummary));
    QVERIFY(result.errorSummary.contains(QStringLiteral("Missing devkitPro"), Qt::CaseInsensitive));
    QVERIFY(result.rawError.contains(QStringLiteral("DEVKITPRO is not set")));
    QVERIFY(controller.logText().contains(QStringLiteral("[error] DEVKITPRO")));
    QVERIFY(indexOfPhase(phaseSpy, BuildPhase::Validate) >= 0);
    QVERIFY(indexOfPhase(phaseSpy, BuildPhase::Environment) > indexOfPhase(phaseSpy, BuildPhase::Validate));
    QVERIFY(indexOfPhase(phaseSpy, BuildPhase::Failed) > indexOfPhase(phaseSpy, BuildPhase::Environment));
    QVERIFY(!QDir(profile.buildDir).exists());
    QVERIFY(!QFileInfo::exists(profile.buildDir + QStringLiteral(".p8vc-builder.lock")));
}

void TestProcess::successfulMultiPhaseBuildAndReconfigure()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    const QString cartRelative = QStringLiteral("my cart $;ü.p8");
    QVERIFY(!writeCart(repoRoot, cartRelative).isEmpty());
    const QString fakeMeson = writeFakeMesonScript(repoRoot);
    QVERIFY(!fakeMeson.isEmpty());
    const QString mesonLog = QDir(repoRoot).filePath(QStringLiteral("fake-meson.log"));
    qputenv("FAKE_MESON_LOG", mesonLog.toUtf8());

    BuildProfile profile = makeValidProfile(repoRoot,
                                            QStringLiteral("profile-game"),
                                            cartRelative,
                                            QStringLiteral("build dir ü;$"),
                                            QStringLiteral("out dir"));
    profile.displayTitle = QStringLiteral("My Game");
    profile.publisher = QStringLiteral("P8VC");
    profile.internalTitle = QStringLiteral("MyGame");
    profile.productCode = QStringLiteral("MG01");
    profile.uniqueId = QStringLiteral("0xF8C80");
    profile.buildCia = true;
    profile.build3dsx = true;

    const ValidationResult validation = InputValidator(repoRoot).validate(profile);
    QVERIFY2(!validation.hasErrors(), qPrintable(validation.errors().join(QStringLiteral("; "))));

    BuildOptions options;
    options.standalone = false;
    options.runEnvironmentPreflight = false;
    options.mesonProgram = fakeMeson;
    options.cancelGraceMs = 500;
    options.overwriteExisting = false;
    BuildController controller(repoRoot, options);

    QSignalSpy startedSpy(&controller, &BuildController::started);
    QSignalSpy finishedSpy(&controller, &BuildController::finished);
    QSignalSpy failedSpy(&controller, &BuildController::failed);
    QSignalSpy exportFailedSpy(&controller, &BuildController::exportFailed);
    QSignalSpy canceledSpy(&controller, &BuildController::canceled);
    QSignalSpy phaseSpy(&controller, &BuildController::phaseChanged);
    QSignalSpy logSpy(&controller, &BuildController::logLine);
    QSignalSpy progressSpy(&controller, &BuildController::progressText);
    QSignalSpy phaseProgressSpy(&controller, &BuildController::phaseProgress);
    QSignalSpy runningSpy(&controller, &BuildController::runningChanged);

    controller.start(profile);
    QVERIFY(waitFor([&] { return finishedSpy.count() >= 1 && !controller.isRunning(); }, 8000));
    QCOMPARE(startedSpy.count(), 1);
    QCOMPARE(finishedSpy.count(), 1);
    QCOMPARE(failedSpy.count(), 0);
    QCOMPARE(exportFailedSpy.count(), 0);
    QCOMPARE(canceledSpy.count(), 0);
    QVERIFY(!runningSpy.isEmpty());
    QCOMPARE(runningSpy.last().at(0).toBool(), false);
    QVERIFY(progressSpy.count() > 0);
    QVERIFY(phaseProgressSpy.count() > 0);
    QVERIFY(logSpy.count() > 0);

    const BuildResult result = controller.lastResult();
    QVERIFY(result.success);
    QVERIFY(result.finalPhase == BuildPhase::Complete);
    QVERIFY(controller.phase() == BuildPhase::Complete);
    QCOMPARE(result.profileId, QStringLiteral("profile-game"));
    QCOMPARE(result.displayTitle, QStringLiteral("My Game"));
    QCOMPARE(result.titleId, profile.fullTitleId());

    const QString expectedBuildDir = QDir::cleanPath(QDir(repoRoot).filePath(QStringLiteral("build dir ü;$")));
    const QString expectedOutputDir = QDir::cleanPath(QDir(repoRoot).filePath(QStringLiteral("out dir")));
    QCOMPARE(result.buildDirectory, expectedBuildDir);
    QCOMPARE(result.outputDirectory, expectedOutputDir);
    QCOMPARE(controller.currentBuildDir(), expectedBuildDir);
    QVERIFY(result.errorSummary.isEmpty());
    QVERIFY(result.rawError.isEmpty());
    QCOMPARE(result.packaged.size(), 2);
    QCOMPARE(result.artifacts.size(), 2);

    QStringList kinds;
    for (const PackagedFile& packaged : result.packaged) {
        kinds << packaged.kind;
        QVERIFY(QFileInfo::exists(packaged.path));
    }
    QVERIFY(kinds.contains(QStringLiteral("cia")));
    QVERIFY(kinds.contains(QStringLiteral("3dsx")));

    const QString expectedCiaOutput = QDir(expectedOutputDir)
                                           .filePath(ArtifactExporter::suggestedFileName(profile, QStringLiteral("cia")));
    const QString expected3dsxOutput = QDir(expectedOutputDir)
                                            .filePath(ArtifactExporter::suggestedFileName(profile, QStringLiteral("3dsx")));
    QVERIFY(QFileInfo::exists(expectedCiaOutput));
    QVERIFY(QFileInfo::exists(expected3dsxOutput));
    QStringList outputPaths;
    for (const ExportedArtifact& artifact : result.artifacts) {
        outputPaths << artifact.outputPath;
        QVERIFY(artifact.size > 0);
        QVERIFY(QFileInfo::exists(artifact.outputPath));
    }
    QVERIFY(outputPaths.contains(expectedCiaOutput));
    QVERIFY(outputPaths.contains(expected3dsxOutput));

    const QList<BuildPhase> phases = phasesFromSpy(phaseSpy);
    QVERIFY(phases.contains(BuildPhase::Validate));
    QVERIFY(phases.contains(BuildPhase::Environment));
    QVERIFY(phases.contains(BuildPhase::Configure));
    QVERIFY(phases.contains(BuildPhase::PrepareCart));
    QVERIFY(phases.contains(BuildPhase::BuildRuntime));
    QVERIFY(phases.contains(BuildPhase::Package));
    QVERIFY(phases.contains(BuildPhase::Export));
    QVERIFY(phases.contains(BuildPhase::Complete));
    QVERIFY(indexOfPhase(phaseSpy, BuildPhase::Validate) < indexOfPhase(phaseSpy, BuildPhase::Environment));
    QVERIFY(indexOfPhase(phaseSpy, BuildPhase::Environment) < indexOfPhase(phaseSpy, BuildPhase::Configure));
    QVERIFY(indexOfPhase(phaseSpy, BuildPhase::Configure) < indexOfPhase(phaseSpy, BuildPhase::PrepareCart));
    QVERIFY(indexOfPhase(phaseSpy, BuildPhase::PrepareCart) < indexOfPhase(phaseSpy, BuildPhase::BuildRuntime));
    QVERIFY(indexOfPhase(phaseSpy, BuildPhase::BuildRuntime) < indexOfPhase(phaseSpy, BuildPhase::Package));
    QVERIFY(indexOfPhase(phaseSpy, BuildPhase::Package) < indexOfPhase(phaseSpy, BuildPhase::Export));
    QVERIFY(indexOfPhase(phaseSpy, BuildPhase::Export) < indexOfPhase(phaseSpy, BuildPhase::Complete));

    const QString log = controller.logText();
    QVERIFY(log.contains(QRegularExpression(QStringLiteral("(?m)^\\d{2}:\\d{2}:\\d{2}\\.\\d{3} "))));
    QVERIFY(log.contains(QStringLiteral("setup")));
    QVERIFY(log.contains(QStringLiteral("cwd: ")));
    QVERIFY(log.contains(expectedBuildDir));
    QVERIFY(log.contains(QStringLiteral("exit code 0")));
    QVERIFY(log.contains(QStringLiteral("P8VC_PROGRESS: configuring")));
    QVERIFY(log.contains(QStringLiteral("partial line without newline")));
    QVERIFY(log.contains(QStringLiteral("P8VC_PROGRESS: preparing cartridge")));
    QVERIFY(log.contains(QStringLiteral("cart compiled")));
    QVERIFY(log.contains(QStringLiteral("[1/2] Configuring")));
    QVERIFY(log.contains(QStringLiteral("exported cia")));

    bool sawConfiguringProgress = false;
    bool sawNinjaProgress = false;
    for (int i = 0; i < progressSpy.count(); ++i) {
        const QString progress = progressSpy.at(i).at(0).toString();
        if (progress.contains(QStringLiteral("configuring"))) {
            sawConfiguringProgress = true;
        }
        if (progress.contains(QStringLiteral("[1/2]"))) {
            sawNinjaProgress = true;
        }
    }
    QVERIFY(sawConfiguringProgress);
    QVERIFY(sawNinjaProgress);

    const QStringList firstRunLines = readLines(mesonLog);
    QCOMPARE(firstRunLines.size(), 4);
    QVERIFY(firstRunLines[0].startsWith(QStringLiteral("setup %1 %2")
                                            .arg(expectedBuildDir, QDir::cleanPath(QDir(repoRoot).absolutePath()))));
    QVERIFY(firstRunLines[0].contains(QStringLiteral("-Dcart=my cart $;ü.p8")));
    QVERIFY(firstRunLines[0].contains(QStringLiteral("-Dgame_title=My Game")));
    QVERIFY(firstRunLines[0].contains(QStringLiteral("-Dgame_internal_title=MyGame")));
    QVERIFY(firstRunLines[0].contains(QStringLiteral("-Dgame_product_code=MG01")));
    QVERIFY(firstRunLines[0].contains(QStringLiteral("-Dgame_unique_id=0xF8C80")));
    QVERIFY(firstRunLines[0].contains(QStringLiteral("-Dmenu_icons=")));
    QVERIFY(firstRunLines[0].contains(QStringLiteral("-Dmenu_audio=")));
    QVERIFY(firstRunLines[0].contains(QStringLiteral("-Dgame_icon=")));
    QVERIFY(firstRunLines[0].contains(QStringLiteral("-Dcia_title=")));
    QVERIFY(firstRunLines[1].startsWith(QStringLiteral("compile -C %1").arg(expectedBuildDir)));
    QVERIFY(firstRunLines[1].endsWith(QStringLiteral("game-cart")));
    QVERIFY(firstRunLines[2].endsWith(QStringLiteral("native")));
    QVERIFY(firstRunLines[3].endsWith(QStringLiteral("cia game")));

    // Reconfigure the existing build directory, preserving unrelated options.
    // Inject an unrelated option into intro-buildoptions.json as real Meson would preserve it.
    const QString optionsPath = QDir(expectedBuildDir).filePath(QStringLiteral("meson-info/intro-buildoptions.json"));
    QFile optionsFile(optionsPath);
    QVERIFY(optionsFile.open(QIODevice::ReadOnly));
    QJsonArray optionsArray = QJsonDocument::fromJson(optionsFile.readAll()).array();
    optionsFile.close();
    QJsonObject extraOption;
    extraOption.insert(QStringLiteral("name"), QStringLiteral("buildtype"));
    extraOption.insert(QStringLiteral("value"), QStringLiteral("debugoptimized"));
    optionsArray.append(extraOption);
    QVERIFY(optionsFile.open(QIODevice::WriteOnly | QIODevice::Truncate));
    optionsFile.write(QJsonDocument(optionsArray).toJson(QJsonDocument::Compact));
    optionsFile.close();

    BuildOptions secondOptions = options;
    secondOptions.overwriteExisting = true;
    controller.setOptions(secondOptions);
    startedSpy.clear();
    finishedSpy.clear();
    failedSpy.clear();
    phaseSpy.clear();
    progressSpy.clear();

    controller.start(profile);
    QVERIFY(waitFor([&] { return finishedSpy.count() >= 1 && !controller.isRunning(); }, 8000));
    QCOMPARE(finishedSpy.count(), 1);
    QCOMPARE(failedSpy.count(), 0);
    QCOMPARE(startedSpy.count(), 1);
    const BuildResult secondResult = controller.lastResult();
    QVERIFY(secondResult.success);
    QVERIFY(secondResult.finalPhase == BuildPhase::Complete);

    const QStringList secondRunLines = readLines(mesonLog);
    QCOMPARE(secondRunLines.size(), 8);
    QVERIFY2(secondRunLines[4].startsWith(QStringLiteral("configure %1 ").arg(expectedBuildDir)),
             qPrintable(secondRunLines[4]));
    QVERIFY(secondRunLines[4].contains(QStringLiteral("-Dcart=my cart $;ü.p8")));
    QVERIFY(secondRunLines[5].endsWith(QStringLiteral("game-cart")));
    QVERIFY(secondRunLines[6].endsWith(QStringLiteral("native")));
    QVERIFY(secondRunLines[7].endsWith(QStringLiteral("cia game")));
    QVERIFY(controller.logText().contains(QStringLiteral("configure")));
    QVERIFY(!controller.logText().contains(QStringLiteral("setup %1").arg(expectedBuildDir)));

    // Unrelated build option survives (we never rewrote the fake build options;
    // MesonDriver only sends our package options during reconfigure).
    QJsonObject preserved = QJsonObject();
    QFile checkOptions(optionsPath);
    QVERIFY(checkOptions.open(QIODevice::ReadOnly));
    QJsonArray afterArray = QJsonDocument::fromJson(checkOptions.readAll()).array();
    checkOptions.close();
    for (const QJsonValue& value : afterArray) {
        if (value.toObject().value(QStringLiteral("name")).toString() == QStringLiteral("buildtype")) {
            preserved = value.toObject();
        }
    }
    QCOMPARE(preserved.value(QStringLiteral("value")).toString(), QStringLiteral("debugoptimized"));
}

void TestProcess::successfulThreeDsxOnlyBuild()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    QVERIFY(!writeCart(repoRoot).isEmpty());
    const QString fakeMeson = writeFakeMesonScript(repoRoot);
    QVERIFY(!fakeMeson.isEmpty());
    const QString mesonLog = QDir(repoRoot).filePath(QStringLiteral("fake-meson.log"));
    qputenv("FAKE_MESON_LOG", mesonLog.toUtf8());

    BuildProfile profile = makeValidProfile(repoRoot, QStringLiteral("3dsx-only"));
    profile.displayTitle = QStringLiteral("3DS Only");
    profile.buildCia = false;
    profile.build3dsx = true;
    profile.buildDir = QStringLiteral("build3dsx");
    profile.outputDir = QStringLiteral("out3dsx");

    BuildOptions options;
    options.standalone = false;
    options.runEnvironmentPreflight = false;
    options.mesonProgram = fakeMeson;
    BuildController controller(repoRoot, options);
    QSignalSpy finishedSpy(&controller, &BuildController::finished);
    QSignalSpy failedSpy(&controller, &BuildController::failed);
    controller.start(profile);
    QVERIFY(waitFor([&] { return finishedSpy.count() >= 1 && !controller.isRunning(); }, 8000));
    QCOMPARE(failedSpy.count(), 0);
    const BuildResult result = controller.lastResult();
    QVERIFY(result.success);
    QVERIFY(result.finalPhase == BuildPhase::Complete);
    QCOMPARE(result.packaged.size(), 1);
    QCOMPARE(result.packaged.first().kind, QStringLiteral("3dsx"));
    QCOMPARE(result.artifacts.size(), 1);
    const QString expectedOutput = QDir(result.outputDirectory)
                                       .filePath(ArtifactExporter::suggestedFileName(profile, QStringLiteral("3dsx")));
    QVERIFY(QFileInfo::exists(expectedOutput));
    QVERIFY(!QFileInfo::exists(QDir(result.outputDirectory).filePath(QStringLiteral("3DS Only.cia"))));

    const QStringList lines = readLines(mesonLog);
    QCOMPARE(lines.size(), 4);
    QVERIFY(lines[1].endsWith(QStringLiteral("game-cart")));
    QVERIFY(lines[2].endsWith(QStringLiteral("native")));
    QVERIFY(lines[3].endsWith(QStringLiteral("game")));
    QVERIFY(!lines[3].contains(QStringLiteral("cia")));
}

void TestProcess::successfulRuntimeBuild()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    QVERIFY(!writeCart(repoRoot, QStringLiteral("carts/starfall.p8")).isEmpty());
    const QString fakeMeson = writeFakeMesonScript(repoRoot);
    QVERIFY(!fakeMeson.isEmpty());
    const QString mesonLog = QDir(repoRoot).filePath(QStringLiteral("fake-meson.log"));
    qputenv("FAKE_MESON_LOG", mesonLog.toUtf8());

    BuildProfile profile = BuildProfile::create(PackageMode::StarfallRuntime, QStringLiteral("runtime-profile"));
    profile.name = QStringLiteral("Starfall Runtime");
    profile.buildDir = QStringLiteral("runtime build");
    profile.outputDir = QStringLiteral("runtime out");
    profile.buildCia = true;
    profile.build3dsx = false;

    const ValidationResult validation = InputValidator(repoRoot).validate(profile);
    QVERIFY2(!validation.hasErrors(), qPrintable(validation.errors().join(QStringLiteral("; "))));

    BuildOptions options;
    options.standalone = false;
    options.runEnvironmentPreflight = false;
    options.mesonProgram = fakeMeson;
    BuildController controller(repoRoot, options);
    QSignalSpy finishedSpy(&controller, &BuildController::finished);
    QSignalSpy failedSpy(&controller, &BuildController::failed);
    controller.start(profile);
    QVERIFY(waitFor([&] { return finishedSpy.count() >= 1 && !controller.isRunning(); }, 8000));
    QCOMPARE(failedSpy.count(), 0);
    const BuildResult result = controller.lastResult();
    QVERIFY(result.success);
    QVERIFY(result.finalPhase == BuildPhase::Complete);
    QCOMPARE(result.packaged.size(), 1);
    QCOMPARE(result.packaged.first().kind, QStringLiteral("cia"));
    QVERIFY(result.packaged.first().path.endsWith(QStringLiteral("p8vc-runtime.cia")));
    QCOMPARE(result.artifacts.size(), 1);
    const QString expectedOutput = QDir(result.outputDirectory)
                                       .filePath(ArtifactExporter::suggestedFileName(profile, QStringLiteral("cia")));
    QVERIFY(QFileInfo::exists(expectedOutput));

    const QStringList lines = readLines(mesonLog);
    QCOMPARE(lines.size(), 4);
    QVERIFY(lines[1].endsWith(QStringLiteral("runtime-cart")));
    QVERIFY(lines[2].endsWith(QStringLiteral("native")));
    QVERIFY(lines[3].endsWith(QStringLiteral("runtime-cia")));
    QVERIFY(lines[0].contains(QStringLiteral("-Dcart=carts/starfall.p8")));
    QVERIFY(lines[0].contains(QStringLiteral("-Dgame_title=P8VC Starfall")));
    QVERIFY(lines[0].contains(QStringLiteral("-Dgame_internal_title=P8VCRun")));
    QVERIFY(lines[0].contains(QStringLiteral("-Dgame_product_code=P8VR")));
    QVERIFY(lines[0].contains(QStringLiteral("-Dgame_unique_id=0xF8C72")));
    QVERIFY(lines[0].contains(QStringLiteral("-Dgame_icon=")));
}

void TestProcess::failedBuildErrorSummaryMapping()
{
    struct FailCase {
        QString failAt;
        QString message;
        QString expectedSummary;
        QString expectedRaw;
    };
    const QList<FailCase> cases = {
        {QStringLiteral("prepare"),
         QStringLiteral("cartridge error: missing #include \"extra.p8\""),
         QStringLiteral("cartridge"),
         QStringLiteral("#include")},
        {QStringLiteral("package"),
         QStringLiteral("makerom: failed to create CIA"),
         QStringLiteral("makerom"),
         QStringLiteral("failed to create CIA")},
        {QStringLiteral("configure"),
         QStringLiteral("toolbox: command not found"),
         QStringLiteral("toolbox"),
         QStringLiteral("toolbox: command not found")},
        {QStringLiteral("package"),
         QStringLiteral("arm-none-eabi-cmake: command not found"),
         QStringLiteral("devkitpro"),
         QStringLiteral("arm-none-eabi-cmake")},
        {QStringLiteral("package"),
         QStringLiteral("curl: (6) Could not resolve host: github.com"),
         QStringLiteral("download"),
         QStringLiteral("Could not resolve host")},
        {QStringLiteral("package"),
         QStringLiteral("Error: invalid menu_icons BCLIM asset"),
         QStringLiteral("asset"),
         QStringLiteral("menu_icons")},
    };

    int index = 0;
    for (const FailCase& failCase : cases) {
        QVERIFY2(++index > 0, "case index");
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString repoRoot = temp.path();
        QVERIFY(!writeCart(repoRoot).isEmpty());
        const QString fakeMeson = writeFakeMesonScript(repoRoot);
        QVERIFY(!fakeMeson.isEmpty());
        const QString mesonLog = QDir(repoRoot).filePath(QStringLiteral("fake-meson.log"));
        qputenv("FAKE_MESON_LOG", mesonLog.toUtf8());
        qputenv("FAKE_MESON_FAIL_AT", failCase.failAt.toUtf8());
        qputenv("FAKE_MESON_FAIL_MESSAGE", failCase.message.toUtf8());

        BuildProfile profile = makeValidProfile(repoRoot, QStringLiteral("fail-%1").arg(index));
        profile.buildDir = QStringLiteral("build");
        profile.outputDir = QStringLiteral("out");
        BuildOptions options;
    options.standalone = false;
        options.runEnvironmentPreflight = false;
        options.mesonProgram = fakeMeson;
        BuildController controller(repoRoot, options);
        QSignalSpy finishedSpy(&controller, &BuildController::finished);
        QSignalSpy failedSpy(&controller, &BuildController::failed);
        QSignalSpy exportFailedSpy(&controller, &BuildController::exportFailed);
        QSignalSpy canceledSpy(&controller, &BuildController::canceled);
        controller.start(profile);
        QVERIFY(waitFor([&] { return finishedSpy.count() >= 1 && !controller.isRunning(); }, 8000));
        QCOMPARE(finishedSpy.count(), 1);
        QCOMPARE(failedSpy.count(), 1);
        QCOMPARE(exportFailedSpy.count(), 0);
        QCOMPARE(canceledSpy.count(), 0);
        QVERIFY(!controller.isRunning());
        QVERIFY(controller.phase() == BuildPhase::Failed);
        const BuildResult result = controller.lastResult();
        QVERIFY(!result.success);
        QVERIFY(result.finalPhase == BuildPhase::Failed);
        QVERIFY(result.artifacts.isEmpty());
        QVERIFY(result.packaged.isEmpty());
        QVERIFY2(result.errorSummary.toLower().contains(failCase.expectedSummary.toLower()),
                 qPrintable(QStringLiteral("summary: %1").arg(result.errorSummary)));
        QVERIFY2(result.rawError.contains(failCase.expectedRaw),
                 qPrintable(QStringLiteral("raw: %1").arg(result.rawError)));
        QVERIFY(controller.logText().contains(failCase.message));
        // No export happened, so there should be no files in the output directory.
        QVERIFY(!QFileInfo::exists(QDir(repoRoot).filePath(QStringLiteral("out"))));
        clearFakeEnvironment();
    }
}

void TestProcess::validationFailureStopsBeforeProcesses()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    const QString fakeMeson = writeFakeMesonScript(repoRoot);
    const QString mesonLog = QDir(repoRoot).filePath(QStringLiteral("fake-meson.log"));
    qputenv("FAKE_MESON_LOG", mesonLog.toUtf8());

    BuildProfile profile = BuildProfile::create(PackageMode::SelectedCart, QStringLiteral("bad-profile"));
    profile.name = QStringLiteral("Bad Profile");
    profile.cartPath = QDir(repoRoot).filePath(QStringLiteral("missing.p8"));
    profile.buildDir = QStringLiteral("build");
    profile.outputDir = QStringLiteral("out");

    BuildOptions options;
    options.standalone = false;
    options.runEnvironmentPreflight = false;
    options.mesonProgram = fakeMeson;
    BuildController controller(repoRoot, options);
    QSignalSpy finishedSpy(&controller, &BuildController::finished);
    QSignalSpy failedSpy(&controller, &BuildController::failed);
    QSignalSpy phaseSpy(&controller, &BuildController::phaseChanged);
    controller.start(profile);
    QVERIFY(waitFor([&] { return finishedSpy.count() >= 1 && !controller.isRunning(); }, 3000));
    QCOMPARE(failedSpy.count(), 1);
    const BuildResult result = controller.lastResult();
    QVERIFY(!result.success);
    QVERIFY(result.finalPhase == BuildPhase::Failed);
    QVERIFY(result.errorSummary.contains(QStringLiteral("Validation failed")));
    QVERIFY(result.rawError.contains(QStringLiteral("Cartridge")));
    QVERIFY(controller.phase() == BuildPhase::Failed);
    QVERIFY(!phaseSpy.isEmpty());
    QVERIFY(phaseSpy.first().at(0).value<BuildPhase>() == BuildPhase::Validate);
    QVERIFY(!QFileInfo::exists(mesonLog));
    QVERIFY(!QFileInfo::exists(result.buildDirectory + QStringLiteral(".p8vc-builder.lock")));
}

void TestProcess::cancellationKillsProcessGroupAndReleasesLock()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    QVERIFY(!writeCart(repoRoot).isEmpty());
    const QString fakeMeson = writeFakeMesonScript(repoRoot);
    QVERIFY(!fakeMeson.isEmpty());
    const QString mesonLog = QDir(repoRoot).filePath(QStringLiteral("fake-meson.log"));
    const QString pidFile = QDir(repoRoot).filePath(QStringLiteral("slow-child.pid"));
    qputenv("FAKE_MESON_LOG", mesonLog.toUtf8());
    qputenv("FAKE_MESON_SLOW_TARGET", QByteArrayLiteral("native"));
    qputenv("FAKE_MESON_SLOW_PID_FILE", pidFile.toUtf8());

    BuildProfile profile = makeValidProfile(repoRoot,
                                            QStringLiteral("slow-profile"),
                                            QStringLiteral("cart.p8"),
                                            QStringLiteral("slow build"),
                                            QStringLiteral("slow out"));
    profile.displayTitle = QStringLiteral("Slow Game");

    BuildOptions options;
    options.standalone = false;
    options.runEnvironmentPreflight = false;
    options.mesonProgram = fakeMeson;
    options.cancelGraceMs = 300;

    BuildController controller(repoRoot, options);
    QSignalSpy finishedSpy(&controller, &BuildController::finished);
    QSignalSpy canceledSpy(&controller, &BuildController::canceled);
    QSignalSpy failedSpy(&controller, &BuildController::failed);
    QSignalSpy exportFailedSpy(&controller, &BuildController::exportFailed);
    QSignalSpy startedSpy(&controller, &BuildController::started);
    QSignalSpy progressSpy(&controller, &BuildController::progressText);
    QSignalSpy phaseSpy(&controller, &BuildController::phaseChanged);

    controller.start(profile);
    QVERIFY(waitFor([&] {
        return QFileInfo::exists(pidFile) && !readLines(pidFile).isEmpty();
    }, 6000));
    QVERIFY(waitFor([&] {
        for (int i = 0; i < progressSpy.count(); ++i) {
            if (progressSpy.at(i).at(0).toString().contains(QStringLiteral("slow native started"))) {
                return true;
            }
        }
        return false;
    }, 3000));
    QVERIFY(controller.isRunning());
    QVERIFY(controller.phase() == BuildPhase::BuildRuntime);

    const QString resolvedBuildDir = QDir::cleanPath(QDir(repoRoot).filePath(QStringLiteral("slow build")));
    const QString lockPath = resolvedBuildDir + QStringLiteral(".p8vc-builder.lock");
    QVERIFY(QFileInfo::exists(lockPath));

    const qint64 childPid = readLines(pidFile).first().trimmed().toLongLong();
    QVERIFY(childPid > 0);
    QVERIFY(processIsAlive(childPid));

    // start() refuses while a job is already running on this controller.
    QSignalSpy extraStartedSpy(&controller, &BuildController::started);
    controller.start(profile);
    QTest::qWait(40);
    QCOMPARE(extraStartedSpy.count(), 0);
    QVERIFY(controller.isRunning());

    // A second controller targeting the same build directory cannot start.
    BuildController secondController(repoRoot, options);
    QSignalSpy secondFinishedSpy(&secondController, &BuildController::finished);
    QSignalSpy secondFailedSpy(&secondController, &BuildController::failed);
    secondController.start(profile);
    QVERIFY(waitFor([&] { return secondFinishedSpy.count() >= 1 && !secondController.isRunning(); }, 3000));
    QCOMPARE(secondFailedSpy.count(), 1);
    const BuildResult secondResult = secondController.lastResult();
    QVERIFY(!secondResult.success);
    QVERIFY2(secondResult.errorSummary.contains(QStringLiteral("already"), Qt::CaseInsensitive),
             qPrintable(secondResult.errorSummary));
    QVERIFY(controller.isRunning());
    QVERIFY(QFileInfo::exists(lockPath));

    // Cancel the slow build: SIGTERM is ignored, then SIGKILL terminates the group.
    controller.cancel();
    QVERIFY(waitFor([&] { return finishedSpy.count() >= 1 && !controller.isRunning(); }, 6000));
    QCOMPARE(canceledSpy.count(), 1);
    QCOMPARE(failedSpy.count(), 0);
    QCOMPARE(exportFailedSpy.count(), 0);
    QCOMPARE(startedSpy.count(), 1);
    const BuildResult canceledResult = controller.lastResult();
    QVERIFY(!canceledResult.success);
    QVERIFY(canceledResult.finalPhase == BuildPhase::Canceled);
    QVERIFY(controller.phase() == BuildPhase::Canceled);
    QVERIFY(canceledResult.errorSummary.contains(QStringLiteral("canceled"), Qt::CaseInsensitive));
    QVERIFY(!QFileInfo::exists(lockPath));
    QVERIFY(waitFor([&] { return !processIsAlive(childPid); }, 3000));

    const QString cancelLog = controller.logText();
    QVERIFY(cancelLog.contains(QStringLiteral("Cancellation requested")));
    QVERIFY(cancelLog.contains(QStringLiteral("SIGTERM to process group")));
    QVERIFY(cancelLog.contains(QStringLiteral("SIGKILL to process group")));

    for (QProcess* process : controller.findChildren<QProcess*>()) {
        QVERIFY(process->state() == QProcess::NotRunning);
    }

    // No lock remains: a subsequent build on the same build directory succeeds.
    qunsetenv("FAKE_MESON_SLOW_TARGET");
    qunsetenv("FAKE_MESON_SLOW_PID_FILE");
    BuildOptions retryOptions = options;
    retryOptions.overwriteExisting = true;
    controller.setOptions(retryOptions);
    finishedSpy.clear();
    canceledSpy.clear();
    phaseSpy.clear();
    controller.start(profile);
    QVERIFY(waitFor([&] { return finishedSpy.count() >= 1 && !controller.isRunning(); }, 8000));
    QCOMPARE(canceledSpy.count(), 0);
    QCOMPARE(failedSpy.count(), 0);
    const BuildResult finalResult = controller.lastResult();
    QVERIFY(finalResult.success);
    QVERIFY(finalResult.finalPhase == BuildPhase::Complete);
    QCOMPARE(finalResult.artifacts.size(), 1);
    QVERIFY(QFileInfo::exists(finalResult.artifacts.first().outputPath));
    QVERIFY(!QFileInfo::exists(lockPath));
    QVERIFY(controller.logText().contains(QStringLiteral("Existing Meson build directory detected; reconfiguring.")));
    const QStringList lines = readLines(mesonLog);
    QVERIFY2(lines.size() >= 7, qPrintable(QStringLiteral("lines: %1").arg(lines.size())));
    QVERIFY(lines[3].startsWith(QStringLiteral("configure %1").arg(resolvedBuildDir)));
}

void TestProcess::destructorKillsRunningProcessAndReleasesLock()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    QVERIFY(!writeCart(repoRoot).isEmpty());
    const QString fakeMeson = writeFakeMesonScript(repoRoot);
    QVERIFY(!fakeMeson.isEmpty());
    const QString pidFile = QDir(repoRoot).filePath(QStringLiteral("destructor-child.pid"));
    const QString mesonLog = QDir(repoRoot).filePath(QStringLiteral("fake-meson.log"));
    qputenv("FAKE_MESON_LOG", mesonLog.toUtf8());
    qputenv("FAKE_MESON_SLOW_TARGET", QByteArrayLiteral("native"));
    qputenv("FAKE_MESON_SLOW_PID_FILE", pidFile.toUtf8());

    BuildProfile profile = makeValidProfile(repoRoot,
                                            QStringLiteral("destructor-profile"),
                                            QStringLiteral("cart.p8"),
                                            QStringLiteral("destructor build"),
                                            QStringLiteral("destructor out"));
    BuildOptions options;
    options.standalone = false;
    options.runEnvironmentPreflight = false;
    options.mesonProgram = fakeMeson;
    options.cancelGraceMs = 300;

    auto* controller = new BuildController(repoRoot, options);
    controller->start(profile);
    QVERIFY(waitFor([&] {
        return QFileInfo::exists(pidFile) && !readLines(pidFile).isEmpty();
    }, 6000));
    const qint64 childPid = readLines(pidFile).first().trimmed().toLongLong();
    QVERIFY(childPid > 0);
    QVERIFY(processIsAlive(childPid));
    const QString lockPath = QDir::cleanPath(QDir(repoRoot).filePath(QStringLiteral("destructor build")))
        + QStringLiteral(".p8vc-builder.lock");
    QVERIFY(QFileInfo::exists(lockPath));

    delete controller;

    QVERIFY(waitFor([&] { return !processIsAlive(childPid); }, 3000));
    QVERIFY(!QFileInfo::exists(lockPath));
}

void TestProcess::exportFailureThenRetryWithoutRebuild()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    QVERIFY(!writeCart(repoRoot).isEmpty());
    const QString fakeMeson = writeFakeMesonScript(repoRoot);
    QVERIFY(!fakeMeson.isEmpty());
    const QString mesonLog = QDir(repoRoot).filePath(QStringLiteral("fake-meson.log"));
    qputenv("FAKE_MESON_LOG", mesonLog.toUtf8());

    BuildProfile profile = makeValidProfile(repoRoot,
                                            QStringLiteral("export-profile"),
                                            QStringLiteral("cart.p8"),
                                            QStringLiteral("export build"),
                                            QStringLiteral("export out"));
    profile.displayTitle = QStringLiteral("Retry Game");
    profile.buildCia = true;
    profile.build3dsx = false;

    const QString outputDir = QDir(repoRoot).filePath(QStringLiteral("export out"));
    const QString outputName = ArtifactExporter::suggestedFileName(profile, QStringLiteral("cia"));
    const QString collisionPath = QDir(outputDir).filePath(outputName);
    QVERIFY(writeTextFile(collisionPath, QByteArrayLiteral("existing output")));

    BuildOptions options;
    options.standalone = false;
    options.runEnvironmentPreflight = false;
    options.mesonProgram = fakeMeson;
    options.overwriteExisting = false;
    BuildController controller(repoRoot, options);

    QSignalSpy finishedSpy(&controller, &BuildController::finished);
    QSignalSpy exportFailedSpy(&controller, &BuildController::exportFailed);
    QSignalSpy failedSpy(&controller, &BuildController::failed);
    QSignalSpy canceledSpy(&controller, &BuildController::canceled);
    QSignalSpy startedSpy(&controller, &BuildController::started);

    controller.start(profile);
    QVERIFY(waitFor([&] { return finishedSpy.count() >= 1 && !controller.isRunning(); }, 8000));
    QCOMPARE(finishedSpy.count(), 1);
    QCOMPARE(exportFailedSpy.count(), 1);
    QCOMPARE(failedSpy.count(), 0);
    QCOMPARE(canceledSpy.count(), 0);
    QCOMPARE(startedSpy.count(), 1);

    const BuildResult first = controller.lastResult();
    QVERIFY(!first.success);
    QVERIFY(first.finalPhase == BuildPhase::Failed);
    QVERIFY(controller.phase() == BuildPhase::Failed);
    QVERIFY(first.artifacts.isEmpty());
    QCOMPARE(first.packaged.size(), 1);
    QCOMPARE(first.packaged.first().kind, QStringLiteral("cia"));
    QVERIFY(QFileInfo::exists(first.packaged.first().path));
    QVERIFY2(first.errorSummary.contains(QStringLiteral("Export failed")), qPrintable(first.errorSummary));
    QVERIFY(first.errorSummary.contains(QStringLiteral("exist"), Qt::CaseInsensitive)
            || first.errorSummary.contains(QStringLiteral("overwrite"), Qt::CaseInsensitive));
    QVERIFY(QDir(outputDir).exists());
    QFile sentinel(collisionPath);
    QVERIFY(sentinel.open(QIODevice::ReadOnly));
    QCOMPARE(sentinel.readAll(), QByteArrayLiteral("existing output"));
    sentinel.close();

    const int mesonCallsAfterBuild = readLines(mesonLog).size();
    QCOMPARE(mesonCallsAfterBuild, 4);

    // Retry without changing overwrite policy fails the same way and does not rebuild.
    controller.retryExport();
    QCOMPARE(exportFailedSpy.count(), 2);
    QCOMPARE(finishedSpy.count(), 2);
    QVERIFY(!controller.lastResult().success);
    QCOMPARE(controller.lastResult().packaged.size(), 1);
    QCOMPARE(readLines(mesonLog).size(), mesonCallsAfterBuild);

    // Allow overwrite and retry: succeeds without rerunning meson.
    BuildOptions overwriteOptions = controller.options();
    overwriteOptions.overwriteExisting = true;
    controller.setOptions(overwriteOptions);
    controller.retryExport();
    QCOMPARE(exportFailedSpy.count(), 2);
    QCOMPARE(finishedSpy.count(), 3);
    QCOMPARE(startedSpy.count(), 1);
    QCOMPARE(failedSpy.count(), 0);
    const BuildResult retried = controller.lastResult();
    QVERIFY(retried.success);
    QVERIFY(retried.finalPhase == BuildPhase::Complete);
    QVERIFY(controller.phase() == BuildPhase::Complete);
    QVERIFY(retried.errorSummary.isEmpty());
    QVERIFY(retried.rawError.isEmpty());
    QCOMPARE(retried.packaged.size(), 1);
    QCOMPARE(retried.packaged.first().path, first.packaged.first().path);
    QCOMPARE(retried.artifacts.size(), 1);
    QCOMPARE(retried.artifacts.first().outputPath, collisionPath);
    QVERIFY(retried.artifacts.first().size > 0);
    QFile exported(collisionPath);
    QVERIFY(exported.open(QIODevice::ReadOnly));
    QCOMPARE(exported.readAll(), QByteArrayLiteral("dummy-cia-content"));
    exported.close();
    QCOMPARE(readLines(mesonLog).size(), mesonCallsAfterBuild);
    QVERIFY(!controller.logText().contains(QStringLiteral("setup %1").arg(first.buildDirectory)));
}

void TestProcess::saveLogWritesTimestampedLog()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repoRoot = temp.path();
    QVERIFY(!writeCart(repoRoot).isEmpty());
    const QString fakeMeson = writeFakeMesonScript(repoRoot);
    QVERIFY(!fakeMeson.isEmpty());
    const QString mesonLog = QDir(repoRoot).filePath(QStringLiteral("fake-meson.log"));
    qputenv("FAKE_MESON_LOG", mesonLog.toUtf8());

    BuildProfile profile = makeValidProfile(repoRoot,
                                            QStringLiteral("log-profile"),
                                            QStringLiteral("cart.p8"),
                                            QStringLiteral("log build"),
                                            QStringLiteral("log out"));
    BuildOptions options;
    options.standalone = false;
    options.runEnvironmentPreflight = false;
    options.mesonProgram = fakeMeson;
    BuildController controller(repoRoot, options);
    QSignalSpy finishedSpy(&controller, &BuildController::finished);
    controller.start(profile);
    QVERIFY(waitFor([&] { return finishedSpy.count() >= 1 && !controller.isRunning(); }, 8000));
    QVERIFY(controller.lastResult().success);
    QVERIFY(!controller.logText().isEmpty());

    const QString logPath = QDir(temp.path()).filePath(QStringLiteral("saved/logs/build.log"));
    QString error;
    QVERIFY2(controller.saveLog(logPath, &error), qPrintable(error));
    QVERIFY(error.isEmpty());
    QFile saved(logPath);
    QVERIFY(saved.open(QIODevice::ReadOnly));
    const QString savedText = QString::fromUtf8(saved.readAll());
    saved.close();
    QCOMPARE(savedText, controller.logText());
    QVERIFY(savedText.contains(QStringLiteral("setup")));
    QVERIFY(savedText.contains(QStringLiteral("cwd:")));
    QVERIFY(savedText.contains(QStringLiteral("exit code 0")));
    QVERIFY(savedText.contains(QRegularExpression(QStringLiteral("(?m)^\\d{2}:\\d{2}:\\d{2}\\.\\d{3} "))));

    QString emptyError;
    QVERIFY(!controller.saveLog(QString(), &emptyError));
    QVERIFY(!emptyError.isEmpty());

    const QString directoryPath = QDir(temp.path()).filePath(QStringLiteral("is-a-directory"));
    QDir().mkpath(directoryPath);
    QString dirError;
    QVERIFY(!controller.saveLog(directoryPath, &dirError));
    QVERIFY(!dirError.isEmpty());
}

QTEST_GUILESS_MAIN(TestProcess)

#include "test_process.moc"
