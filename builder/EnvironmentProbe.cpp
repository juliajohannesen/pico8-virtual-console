#include "EnvironmentProbe.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QStringList>
#include <QProcess>

namespace p8vc {

namespace {

struct CommandResult {
    bool started = false;
    bool timedOut = false;
    bool finished = false;
    int exitCode = -1;
    QProcess::ExitStatus exitStatus = QProcess::NormalExit;
    QString standardOutput;
    QString standardError;
    QString errorString;

    QString combinedOutput() const
    {
        QString result = standardOutput;
        if (!standardError.isEmpty()) {
            if (!result.isEmpty() && !result.endsWith('\n')) {
                result += QLatin1Char('\n');
            }
            result += standardError;
        }
        return result;
    }
};

QString resolveExecutable(const QString& program)
{
    const QString trimmed = program.trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }
    if (trimmed.contains(QLatin1Char('/'))) {
        QFileInfo info(trimmed);
        const QString path = info.isAbsolute() ? info.absoluteFilePath() : info.absoluteFilePath();
        QFileInfo resolved(path);
        if (resolved.exists() && resolved.isFile() && resolved.isExecutable()) {
            return resolved.absoluteFilePath();
        }
        return {};
    }
    return QStandardPaths::findExecutable(trimmed);
}

CommandResult runSync(const QString& program,
                      const QStringList& arguments,
                      int timeoutMs,
                      const QByteArray& input = {})
{
    CommandResult result;
    QProcess process;
    process.setProcessChannelMode(QProcess::SeparateChannels);
    process.start(program, arguments);
    if (!process.waitForStarted(5000)) {
        result.errorString = process.errorString();
        return result;
    }
    result.started = true;
    if (!input.isEmpty()) {
        process.write(input);
    }
    process.closeWriteChannel();
    if (!process.waitForFinished(timeoutMs)) {
        result.timedOut = true;
        result.errorString = QStringLiteral("timed out after %1 ms").arg(timeoutMs);
        process.kill();
        process.waitForFinished(2000);
    } else {
        result.finished = true;
    }
    result.standardOutput = QString::fromUtf8(process.readAllStandardOutput());
    result.standardError = QString::fromUtf8(process.readAllStandardError());
    result.exitStatus = process.exitStatus();
    result.exitCode = (result.exitStatus == QProcess::NormalExit) ? process.exitCode() : -1;
    if (result.errorString.isEmpty() && result.finished && result.exitStatus != QProcess::NormalExit) {
        result.errorString = QStringLiteral("process crashed");
    }
    return result;
}

bool parseMajorMinor(const QString& text, int* major, int* minor)
{
    static const QRegularExpression re(QStringLiteral("(\\d+)\\.(\\d+)(?:\\.(\\d+))?"));
    const QRegularExpressionMatch match = re.match(text);
    if (!match.hasMatch()) {
        return false;
    }
    *major = match.captured(1).toInt();
    *minor = match.captured(2).toInt();
    return true;
}

bool versionAtLeast(int major, int minor, int requiredMajor, int requiredMinor)
{
    return major > requiredMajor || (major == requiredMajor && minor >= requiredMinor);
}

QString firstNonEmptyLine(const QString& text)
{
    const QStringList lines = text.split(QRegularExpression(QStringLiteral("[\\r\\n]+")), Qt::SkipEmptyParts);
    for (const QString& line : lines) {
        const QString trimmed = line.trimmed();
        if (!trimmed.isEmpty()) {
            return trimmed;
        }
    }
    return {};
}

QString excerpt(const QString& text, int maxChars = 600)
{
    QString trimmed = text.trimmed();
    if (trimmed.size() <= maxChars) {
        return trimmed;
    }
    return trimmed.left(maxChars) + QStringLiteral("...");
}

enum class ContainerFailureKind {
    Unknown,
    ContainerMissing,
    RuntimeMissing,
    StoppedOrBusy,
};

ContainerFailureKind classifyContainerFailure(const QString& output)
{
    const QString lower = output.toLower();
    const bool mentionsContainer = lower.contains(QStringLiteral("container"));
    if (lower.contains(QStringLiteral("podman"))
        && (lower.contains(QStringLiteral("not found"))
            || lower.contains(QStringLiteral("not installed"))
            || lower.contains(QStringLiteral("command not found"))
            || lower.contains(QStringLiteral("failed to connect"))
            || lower.contains(QStringLiteral("cannot connect"))
            || lower.contains(QStringLiteral("connection refused")))) {
        return ContainerFailureKind::RuntimeMissing;
    }
    if (lower.contains(QStringLiteral("no such container"))
        || lower.contains(QStringLiteral("unable to find container"))
        || lower.contains(QStringLiteral("container not found"))
        || (mentionsContainer && (lower.contains(QStringLiteral("not found"))
                                  || lower.contains(QStringLiteral("does not exist"))
                                  || lower.contains(QStringLiteral("doesn't exist"))))) {
        return ContainerFailureKind::ContainerMissing;
    }
    if (lower.contains(QStringLiteral("is busy"))
        || lower.contains(QStringLiteral("in use"))
        || lower.contains(QStringLiteral("another operation"))
        || lower.contains(QStringLiteral("is not running"))
        || lower.contains(QStringLiteral("failed to start"))
        || lower.contains(QStringLiteral("cannot start"))
        || lower.contains(QStringLiteral("cannot be started"))) {
        return ContainerFailureKind::StoppedOrBusy;
    }
    return ContainerFailureKind::Unknown;
}

QString containerFailureRemedy(ContainerFailureKind kind)
{
    switch (kind) {
    case ContainerFailureKind::ContainerMissing:
        return QStringLiteral("Create the devkitpro container with 'toolbox create --container devkitpro' and install devkitPro packages as in docs/development.md.");
    case ContainerFailureKind::RuntimeMissing:
        return QStringLiteral("Install and start Podman, which Toolbx needs to run the devkitpro container.");
    case ContainerFailureKind::StoppedOrBusy:
        return QStringLiteral("Start the devkitpro container with 'toolbox run --container devkitpro true' and retry.");
    case ContainerFailureKind::Unknown:
        break;
    }
    return QStringLiteral("Start the devkitpro container with 'toolbox run --container devkitpro true'; if it is missing, create it with 'toolbox create --container devkitpro'.");
}

QString containerFailureDetail(ContainerFailureKind kind, int exitCode, const QString& output)
{
    QString detail;
    switch (kind) {
    case ContainerFailureKind::ContainerMissing:
        detail = QStringLiteral("devkitpro container not found (exit code %1)").arg(exitCode);
        break;
    case ContainerFailureKind::RuntimeMissing:
        detail = QStringLiteral("Podman is unavailable (exit code %1)").arg(exitCode);
        break;
    case ContainerFailureKind::StoppedOrBusy:
        detail = QStringLiteral("devkitpro container is stopped or busy (exit code %1)").arg(exitCode);
        break;
    case ContainerFailureKind::Unknown:
        detail = QStringLiteral("container probe produced no structured checks (exit code %1)").arg(exitCode);
        break;
    }
    const QString trimmed = output.trimmed();
    if (!trimmed.isEmpty()) {
        detail += QStringLiteral(": %1").arg(excerpt(trimmed));
    }
    return detail;
}

QString remedyForCheckName(const QString& name)
{
    const QString lower = name.toLower();
    if (lower == QStringLiteral("toolbox executable") || lower == QStringLiteral("toolbox")) {
        return QStringLiteral("Install Toolbx (toolbox) on the host so the devkitpro container can run.");
    }
    if (lower == QStringLiteral("toolbox container") || lower == QStringLiteral("container probe")) {
        return QStringLiteral("Start the devkitpro container with 'toolbox run --container devkitpro true', or create it with 'toolbox create --container devkitpro' if missing.");
    }
    if (lower == QStringLiteral("probe script")) {
        return QStringLiteral("Restore aux/ctr/probe.sh from a complete pico8-virtual-console checkout and make it executable.");
    }
    if (lower == QStringLiteral("devkitpro")) {
        return QStringLiteral("Install devkitPro 3DS packages in the devkitpro container (dkp-pacman -S 3ds-dev) so DEVKITPRO is exported.");
    }
    if (lower.contains(QStringLiteral("arm-none-eabi-cmake"))) {
        return QStringLiteral("Install the devkitPro 3DS CMake wrapper in the devkitpro container with 'dkp-pacman -S 3ds-dev'.");
    }
    if (lower == QStringLiteral("cmake")) {
        return QStringLiteral("Install cmake in the devkitpro container with 'dkp-pacman -S cmake'.");
    }
    if (lower == QStringLiteral("ninja")) {
        return QStringLiteral("Install ninja in the devkitpro container with 'dkp-pacman -S ninja'.");
    }
    if (lower.contains(QStringLiteral("python"))) {
        return QStringLiteral("Install Python 3 in the devkitpro container with 'dkp-pacman -S python'.");
    }
    if (lower.contains(QStringLiteral("pillow"))) {
        return QStringLiteral("Install Pillow in the devkitpro container with 'python -m pip install Pillow'.");
    }
    if (lower.contains(QStringLiteral("libctru")) || lower.contains(QStringLiteral("citro"))) {
        return QStringLiteral("Install the 3DS libraries in the devkitpro container with 'dkp-pacman -S libctru citro3d citro2d'.");
    }
    if (lower == QStringLiteral("curl")) {
        return QStringLiteral("Install curl in the devkitpro container with 'dkp-pacman -S curl'.");
    }
    if (lower == QStringLiteral("sha256sum")) {
        return QStringLiteral("Install coreutils in the devkitpro container with 'dkp-pacman -S coreutils' so sha256sum is available.");
    }
    if (lower == QStringLiteral("bsdtar")) {
        return QStringLiteral("Install libarchive in the devkitpro container with 'dkp-pacman -S libarchive' so bsdtar is available.");
    }
    if (lower == QStringLiteral("smdhtool") || lower == QStringLiteral("3dsxtool")) {
        return QStringLiteral("Install devkitPro 3DS tools in the devkitpro container with 'dkp-pacman -S 3dstools'.");
    }
    if (lower.contains(QStringLiteral("repository visibility"))) {
        return QStringLiteral("Run the builder from a checkout path visible inside Toolbx, for example under /home.");
    }
    if (lower.contains(QStringLiteral("makerom")) || lower.contains(QStringLiteral("bannertool"))) {
        return QStringLiteral("Ensure curl and network access are available for the first CIA build; later builds reuse the cached archives in the build directory.");
    }
    if (lower.contains(QStringLiteral("meson"))) {
        return QStringLiteral("Install Meson 0.60 or newer on the host with 'pip install --user meson' or your package manager.");
    }
    if (lower.contains(QStringLiteral("pkg-config"))) {
        return QStringLiteral("Install pkg-config and the Qt 6 development packages on the host.");
    }
    if (lower.contains(QStringLiteral("compiler"))) {
        return QStringLiteral("Install a C++17 compiler such as g++ or clang++ on the host.");
    }
    if (lower.contains(QStringLiteral("checkout"))) {
        return QStringLiteral("Run the builder from a complete pico8-virtual-console checkout with executable aux scripts.");
    }
    return {};
}

QString statusLabel(CheckStatus status)
{
    switch (status) {
    case CheckStatus::Ok:
        return QStringLiteral("ok");
    case CheckStatus::Info:
        return QStringLiteral("info");
    case CheckStatus::Warning:
        return QStringLiteral("warning");
    case CheckStatus::Error:
        return QStringLiteral("error");
    }
    return QStringLiteral("info");
}

} // namespace

QString checkStatusLabel(CheckStatus status)
{
    return statusLabel(status);
}

EnvironmentProbe::EnvironmentProbe(const QString& repoRoot,
                                   const QString& toolboxProgram,
                                   const QString& mesonProgram,
                                   const QString& pythonProgram)
    : m_repoRoot(repoRoot)
    , m_toolboxProgram(toolboxProgram)
    , m_mesonProgram(mesonProgram)
    , m_pythonProgram(pythonProgram)
{
}

QString EnvironmentProbe::repoProbeScript(const QString& repoRoot)
{
    return QDir(repoRoot).filePath(QStringLiteral("aux/ctr/probe.sh"));
}

void EnvironmentProbe::appendHostChecks(EnvironmentReport* report) const
{
    // Meson >= 0.60
    {
        const QString path = resolveExecutable(m_mesonProgram);
        if (path.isEmpty()) {
            bool exists = false;
            if (m_mesonProgram.contains(QLatin1Char('/'))) {
                QFileInfo info(m_mesonProgram);
                exists = info.exists();
            }
            EnvironmentCheck check;
            check.name = QStringLiteral("meson");
            check.status = CheckStatus::Error;
            check.detail = exists
                ? QStringLiteral("not executable: %1").arg(m_mesonProgram)
                : QStringLiteral("meson executable not found (%1)").arg(m_mesonProgram);
            check.remedy = exists
                ? QStringLiteral("Make the meson executable with 'chmod +x %1' or install Meson 0.60 or newer.").arg(m_mesonProgram)
                : QStringLiteral("Install Meson 0.60 or newer on the host with 'pip install --user meson'.");
            report->checks.append(check);
        } else {
            const CommandResult result = runSync(path, {QStringLiteral("--version")}, 10000);
            const QString output = result.combinedOutput().trimmed();
            int major = 0;
            int minor = 0;
            EnvironmentCheck check;
            check.name = QStringLiteral("meson");
            if (!result.started || result.timedOut) {
                check.status = CheckStatus::Error;
                check.detail = result.timedOut
                    ? QStringLiteral("meson --version timed out")
                    : QStringLiteral("failed to run meson: %1").arg(result.errorString);
                check.remedy = QStringLiteral("Reinstall Meson 0.60 or newer so 'meson --version' runs normally.");
            } else if (result.exitStatus != QProcess::NormalExit || result.exitCode != 0) {
                check.status = CheckStatus::Error;
                check.detail = QStringLiteral("meson --version failed: %1").arg(excerpt(output));
                check.remedy = QStringLiteral("Reinstall Meson 0.60 or newer so 'meson --version' succeeds.");
            } else if (!parseMajorMinor(output, &major, &minor)) {
                check.status = CheckStatus::Error;
                check.detail = QStringLiteral("could not parse Meson version from '%1'").arg(excerpt(output, 80));
                check.remedy = QStringLiteral("Reinstall Meson 0.60 or newer so 'meson --version' reports a version.");
            } else if (!versionAtLeast(major, minor, 0, 60)) {
                check.status = CheckStatus::Error;
                check.detail = QStringLiteral("meson %1.%2 is older than required 0.60").arg(major).arg(minor);
                check.remedy = QStringLiteral("Upgrade Meson to 0.60 or newer with 'pip install --user --upgrade meson'.");
            } else {
                check.status = CheckStatus::Ok;
                check.detail = QStringLiteral("meson %1").arg(firstNonEmptyLine(output));
            }
            report->checks.append(check);
        }
    }

    // Ninja
    {
        const QString path = resolveExecutable(QStringLiteral("ninja"));
        EnvironmentCheck check;
        check.name = QStringLiteral("ninja");
        if (path.isEmpty()) {
            check.status = CheckStatus::Error;
            check.detail = QStringLiteral("ninja executable not found on PATH");
            check.remedy = QStringLiteral("Install Ninja on the host, for example with 'sudo apt install ninja-build'.");
        } else {
            const CommandResult result = runSync(path, {QStringLiteral("--version")}, 10000);
            if (!result.started || result.timedOut || result.exitStatus != QProcess::NormalExit || result.exitCode != 0) {
                check.status = CheckStatus::Error;
                check.detail = result.timedOut
                    ? QStringLiteral("ninja --version timed out")
                    : QStringLiteral("ninja --version failed: %1").arg(excerpt(result.combinedOutput()));
                check.remedy = QStringLiteral("Reinstall Ninja so 'ninja --version' succeeds.");
            } else {
                check.status = CheckStatus::Ok;
                check.detail = QStringLiteral("ninja %1 (%2)").arg(firstNonEmptyLine(result.combinedOutput()), path);
            }
        }
        report->checks.append(check);
    }

    // Python >= 3.8
    {
        const QString path = resolveExecutable(m_pythonProgram);
        EnvironmentCheck check;
        check.name = QStringLiteral("python");
        if (path.isEmpty()) {
            check.status = CheckStatus::Error;
            check.detail = QStringLiteral("python executable not found (%1)").arg(m_pythonProgram);
            check.remedy = QStringLiteral("Install Python 3.8 or newer on the host, for example with 'sudo apt install python3'.");
        } else {
            const CommandResult result = runSync(path, {QStringLiteral("--version")}, 10000);
            const QString output = result.combinedOutput().trimmed();
            int major = 0;
            int minor = 0;
            if (!result.started || result.timedOut) {
                check.status = CheckStatus::Error;
                check.detail = result.timedOut
                    ? QStringLiteral("python --version timed out")
                    : QStringLiteral("failed to run python: %1").arg(result.errorString);
                check.remedy = QStringLiteral("Reinstall Python 3.8 or newer so 'python3 --version' runs normally.");
            } else if (!parseMajorMinor(output, &major, &minor)) {
                check.status = CheckStatus::Error;
                check.detail = QStringLiteral("could not parse Python version from '%1'").arg(excerpt(output, 80));
                check.remedy = QStringLiteral("Reinstall Python 3.8 or newer so 'python3 --version' reports a version.");
            } else if (!versionAtLeast(major, minor, 3, 8)) {
                check.status = CheckStatus::Error;
                check.detail = QStringLiteral("python %1.%2 is older than required 3.8").arg(major).arg(minor);
                check.remedy = QStringLiteral("Upgrade Python to 3.8 or newer on the host.");
            } else {
                check.status = CheckStatus::Ok;
                check.detail = QStringLiteral("%1 (%2)").arg(firstNonEmptyLine(output), path);
            }
        }
        report->checks.append(check);
    }

    // C++17 compiler
    {
        QString compiler = QStandardPaths::findExecutable(QStringLiteral("c++"));
        if (compiler.isEmpty()) {
            compiler = QStandardPaths::findExecutable(QStringLiteral("g++"));
        }
        EnvironmentCheck check;
        check.name = QStringLiteral("C++17 compiler");
        if (compiler.isEmpty()) {
            check.status = CheckStatus::Error;
            check.detail = QStringLiteral("neither c++ nor g++ found on PATH");
            check.remedy = QStringLiteral("Install a C++17 compiler such as g++ or clang++ on the host.");
        } else {
            const CommandResult version = runSync(compiler, {QStringLiteral("--version")}, 5000);
            const CommandResult compile = runSync(
                compiler,
                {QStringLiteral("-std=c++17"), QStringLiteral("-x"), QStringLiteral("c++"),
                 QStringLiteral("-fsyntax-only"), QStringLiteral("-")},
                10000,
                QByteArrayLiteral("int main() { if constexpr (true) { return 0; } }\n"));
            if (compile.started && !compile.timedOut
                && compile.exitStatus == QProcess::NormalExit && compile.exitCode == 0) {
                check.status = CheckStatus::Ok;
                check.detail = QStringLiteral("%1 (%2) supports -std=c++17")
                                   .arg(firstNonEmptyLine(version.combinedOutput()), compiler);
            } else {
                check.status = CheckStatus::Error;
                check.detail = compile.timedOut
                    ? QStringLiteral("%1 timed out while checking -std=c++17").arg(compiler)
                    : QStringLiteral("%1 does not accept -std=c++17: %2")
                          .arg(compiler, excerpt(firstNonEmptyLine(compile.combinedOutput())));
                check.remedy = QStringLiteral("Install a C++17 compiler such as g++ or clang++ on the host.");
            }
        }
        report->checks.append(check);
    }

    // pkg-config
    {
        const QString path = resolveExecutable(QStringLiteral("pkg-config"));
        EnvironmentCheck check;
        check.name = QStringLiteral("pkg-config");
        if (path.isEmpty()) {
            check.status = CheckStatus::Error;
            check.detail = QStringLiteral("pkg-config executable not found on PATH");
            check.remedy = QStringLiteral("Install pkg-config and the Qt 6 development packages on the host.");
        } else {
            const CommandResult result = runSync(path, {QStringLiteral("--version")}, 5000);
            if (!result.started || result.timedOut || result.exitStatus != QProcess::NormalExit || result.exitCode != 0) {
                check.status = CheckStatus::Error;
                check.detail = QStringLiteral("pkg-config --version failed");
                check.remedy = QStringLiteral("Reinstall pkg-config so 'pkg-config --version' succeeds.");
            } else {
                check.status = CheckStatus::Ok;
                check.detail = QStringLiteral("pkg-config %1 (%2)").arg(firstNonEmptyLine(result.combinedOutput()), path);
            }
        }
        report->checks.append(check);
    }

    // toolbox executable
    {
        const QString path = resolveExecutable(m_toolboxProgram);
        EnvironmentCheck check;
        check.name = QStringLiteral("toolbox executable");
        if (path.isEmpty()) {
            bool exists = false;
            if (m_toolboxProgram.contains(QLatin1Char('/'))) {
                exists = QFileInfo(m_toolboxProgram).exists();
            }
            check.status = CheckStatus::Error;
            check.detail = exists
                ? QStringLiteral("toolbox is not executable: %1").arg(m_toolboxProgram)
                : QStringLiteral("toolbox executable not found (%1)").arg(m_toolboxProgram);
            check.remedy = exists
                ? QStringLiteral("Make the toolbox executable with 'chmod +x %1'.").arg(m_toolboxProgram)
                : QStringLiteral("Install Toolbx (toolbox) on the host so the devkitpro container can run.");
        } else {
            check.status = CheckStatus::Ok;
            check.detail = QStringLiteral("toolbox executable: %1").arg(path);
        }
        report->checks.append(check);
    }

    // Valid checkout
    {
        EnvironmentCheck check;
        check.name = QStringLiteral("checkout");
        const QDir repo(m_repoRoot);
        const QStringList requiredFiles = {
            QStringLiteral("meson.build"),
            QStringLiteral("aux/cia/build.sh"),
            QStringLiteral("aux/3dsx/build.sh"),
            QStringLiteral("aux/ctr/build.sh"),
            QStringLiteral("aux/ctr/probe.sh"),
        };
        QStringList missing;
        QStringList notExecutable;
        if (m_repoRoot.trimmed().isEmpty() || !repo.exists()) {
            missing << QStringLiteral("repository root (%1)").arg(m_repoRoot);
        } else {
            for (const QString& relative : requiredFiles) {
                const QString fullPath = repo.filePath(relative);
                QFileInfo info(fullPath);
                if (!info.exists() || !info.isFile()) {
                    missing << relative;
                    continue;
                }
                if (relative.endsWith(QStringLiteral(".sh")) && !info.isExecutable()) {
                    notExecutable << relative;
                }
            }
        }
        if (missing.isEmpty() && notExecutable.isEmpty()) {
            check.status = CheckStatus::Ok;
            check.detail = QStringLiteral("valid pico8-virtual-console checkout at %1").arg(QDir::cleanPath(m_repoRoot));
        } else {
            check.status = CheckStatus::Error;
            QStringList parts;
            if (!missing.isEmpty()) {
                parts << QStringLiteral("missing: %1").arg(missing.join(QStringLiteral(", ")));
            }
            if (!notExecutable.isEmpty()) {
                parts << QStringLiteral("not executable: %1").arg(notExecutable.join(QStringLiteral(", ")));
            }
            check.detail = parts.join(QStringLiteral("; "));
            if (!missing.isEmpty() && !notExecutable.isEmpty()) {
                check.remedy = QStringLiteral("Restore the missing files from a complete pico8-virtual-console checkout and make aux scripts executable with 'chmod +x aux/cia/build.sh aux/3dsx/build.sh aux/ctr/build.sh aux/ctr/probe.sh'.");
            } else if (!missing.isEmpty()) {
                check.remedy = QStringLiteral("Run the builder from a complete pico8-virtual-console checkout.");
            } else {
                check.remedy = QStringLiteral("Make the aux scripts executable with 'chmod +x aux/cia/build.sh aux/3dsx/build.sh aux/ctr/build.sh aux/ctr/probe.sh'.");
            }
        }
        report->checks.append(check);
    }
}

EnvironmentReport EnvironmentProbe::probeHost() const
{
    EnvironmentReport report;
    appendHostChecks(&report);
    return report;
}

void EnvironmentProbe::appendCacheChecks(EnvironmentReport* report, const QString& buildDir) const
{
    bool hasMakerom = false;
    bool hasBannertool = false;
    QString makeromPath;
    QString bannertoolPath;

    QDir buildDirectory(buildDir);
    const bool buildDirExists = !buildDir.trimmed().isEmpty() && buildDirectory.exists();
    if (buildDirExists) {
        const QStringList cacheDirs = buildDirectory.entryList(
            {QStringLiteral("p8vc-*.cia.p")}, QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot);
        for (const QString& cacheName : cacheDirs) {
            const QDir cacheDirectory(buildDirectory.filePath(cacheName));
            const QStringList entries = cacheDirectory.entryList(
                QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot);
            for (const QString& entry : entries) {
                const QString fullPath = cacheDirectory.filePath(entry);
                if (!hasMakerom && entry.contains(QStringLiteral("makerom"), Qt::CaseInsensitive)) {
                    hasMakerom = true;
                    makeromPath = fullPath;
                }
                if (!hasBannertool && entry.contains(QStringLiteral("bannertool"), Qt::CaseInsensitive)) {
                    hasBannertool = true;
                    bannertoolPath = fullPath;
                }
            }
        }
    }

    auto addToolCheck = [&](const QString& name, bool cached, const QString& cachedPath) {
        EnvironmentCheck check;
        check.name = name;
        if (cached) {
            check.status = CheckStatus::Ok;
            check.detail = QStringLiteral("cached: %1 (no download required)").arg(cachedPath);
        } else if (buildDirExists) {
            check.status = CheckStatus::Info;
            check.detail = QStringLiteral("not cached under %1/p8vc-*.cia.p; it will be downloaded on the first CIA build")
                               .arg(QDir::cleanPath(buildDir));
            check.remedy = QStringLiteral("Ensure curl and network access are available for the first CIA build.");
        } else {
            check.status = CheckStatus::Info;
            check.detail = QStringLiteral("%1 will be downloaded on the first CIA build (build directory not created yet)").arg(name);
            check.remedy = QStringLiteral("The first CIA build downloads %1; later builds reuse the cache in the build directory.").arg(name);
        }
        report->checks.append(check);
    };

    addToolCheck(QStringLiteral("makerom"), hasMakerom, makeromPath);
    addToolCheck(QStringLiteral("bannertool"), hasBannertool, bannertoolPath);
}

EnvironmentReport EnvironmentProbe::probeContainerInternal(const QString& buildDir) const
{
    EnvironmentReport report;
    QString resolvedBuildDir;
    if (!buildDir.trimmed().isEmpty()) {
        resolvedBuildDir = QDir::isAbsolutePath(buildDir)
            ? QDir::cleanPath(buildDir)
            : QDir::cleanPath(QDir(m_repoRoot).absoluteFilePath(buildDir));
    }

    const QString toolboxPath = resolveExecutable(m_toolboxProgram);
    if (toolboxPath.isEmpty()) {
        EnvironmentCheck check;
        check.name = QStringLiteral("Toolbox container");
        check.status = CheckStatus::Error;
        const bool exists = m_toolboxProgram.contains(QLatin1Char('/')) && QFileInfo(m_toolboxProgram).exists();
        check.detail = exists
            ? QStringLiteral("toolbox is not executable: %1; container checks skipped").arg(m_toolboxProgram)
            : QStringLiteral("toolbox executable not found (%1); container checks skipped").arg(m_toolboxProgram);
        check.remedy = exists
            ? QStringLiteral("Make the toolbox executable with 'chmod +x %1'.").arg(m_toolboxProgram)
            : QStringLiteral("Install Toolbx (toolbox) on the host so the devkitpro container checks can run.");
        report.checks.append(check);
        appendCacheChecks(&report, resolvedBuildDir);
        return report;
    }

    const QString scriptPath = repoProbeScript(m_repoRoot);
    QFileInfo scriptInfo(scriptPath);
    if (!scriptInfo.exists() || !scriptInfo.isFile()) {
        EnvironmentCheck check;
        check.name = QStringLiteral("Probe script");
        check.status = CheckStatus::Error;
        check.detail = QStringLiteral("probe script is missing: %1").arg(scriptPath);
        check.remedy = QStringLiteral("Restore aux/ctr/probe.sh from a complete pico8-virtual-console checkout.");
        report.checks.append(check);
        appendCacheChecks(&report, resolvedBuildDir);
        return report;
    }
    if (!scriptInfo.isExecutable()) {
        EnvironmentCheck check;
        check.name = QStringLiteral("Probe script");
        check.status = CheckStatus::Error;
        check.detail = QStringLiteral("probe script is not executable: %1").arg(scriptPath);
        check.remedy = QStringLiteral("Make the probe script executable with 'chmod +x %1'.").arg(scriptPath);
        report.checks.append(check);
        appendCacheChecks(&report, resolvedBuildDir);
        return report;
    }
    QFile scriptFile(scriptPath);
    if (!scriptFile.open(QIODevice::ReadOnly)) {
        EnvironmentCheck check;
        check.name = QStringLiteral("Probe script");
        check.status = CheckStatus::Error;
        check.detail = QStringLiteral("could not read probe script %1: %2").arg(scriptPath, scriptFile.errorString());
        check.remedy = QStringLiteral("Make the probe script readable by your user with 'chmod +r %1'.").arg(scriptPath);
        report.checks.append(check);
        appendCacheChecks(&report, resolvedBuildDir);
        return report;
    }
    const QByteArray script = scriptFile.readAll();
    scriptFile.close();

    const QString repoPath = QDir::cleanPath(QDir(m_repoRoot).absolutePath());
    QStringList arguments;
    arguments << QStringLiteral("run") << QStringLiteral("--container") << QStringLiteral("devkitpro")
              << QStringLiteral("bash") << QStringLiteral("-l") << QStringLiteral("-s") << QStringLiteral("--")
              << repoPath;
    if (!resolvedBuildDir.isEmpty()) {
        arguments << resolvedBuildDir;
    }

    const CommandResult result = runSync(toolboxPath, arguments, 60000, script);
    if (!result.started) {
        EnvironmentCheck check;
        check.name = QStringLiteral("Toolbox container");
        check.status = CheckStatus::Error;
        check.detail = QStringLiteral("failed to start toolbox: %1").arg(result.errorString);
        check.remedy = QStringLiteral("Check that toolbox runs on the host with 'toolbox --version'.");
        report.checks.append(check);
        appendCacheChecks(&report, resolvedBuildDir);
        return report;
    }
    if (result.timedOut) {
        EnvironmentCheck check;
        check.name = QStringLiteral("Toolbox container");
        check.status = CheckStatus::Error;
        check.detail = QStringLiteral("container environment probe timed out after 60 s");
        check.remedy = QStringLiteral("The devkitpro container is stopped or busy; start it with 'toolbox run --container devkitpro true' and retry.");
        report.checks.append(check);
        appendCacheChecks(&report, resolvedBuildDir);
        return report;
    }

    bool sawMarker = false;
    const QStringList lines = result.standardOutput.split(QRegularExpression(QStringLiteral("[\\r\\n]+")),
                                                          Qt::SkipEmptyParts);
    for (const QString& rawLine : lines) {
        const QString line = rawLine.trimmed();
        if (!line.startsWith(QStringLiteral("P8VC_CHECK"))) {
            continue;
        }
        QString payload = line.mid(QStringLiteral("P8VC_CHECK").size()).trimmed();
        if (payload.startsWith(QLatin1Char('|'))) {
            payload.remove(0, 1);
        }
        const QStringList fields = payload.split(QLatin1Char('|'));
        if (fields.size() < 3) {
            continue;
        }
        const QString statusToken = fields.at(0).trimmed().toLower();
        CheckStatus status = CheckStatus::Info;
        if (statusToken == QStringLiteral("ok")) {
            status = CheckStatus::Ok;
        } else if (statusToken == QStringLiteral("info")) {
            status = CheckStatus::Info;
        } else if (statusToken == QStringLiteral("warn") || statusToken == QStringLiteral("warning")) {
            status = CheckStatus::Warning;
        } else if (statusToken == QStringLiteral("error") || statusToken == QStringLiteral("fail")
                   || statusToken == QStringLiteral("failed")) {
            status = CheckStatus::Error;
        } else {
            continue;
        }
        const QString name = fields.at(1).trimmed();
        if (name.isEmpty()) {
            continue;
        }
        EnvironmentCheck check;
        check.name = name;
        check.status = status;
        if (fields.size() >= 4) {
            check.remedy = fields.last().trimmed();
            const QStringList detailParts = fields.mid(2, fields.size() - 3);
            check.detail = detailParts.join(QStringLiteral("|")).trimmed();
        } else {
            check.detail = fields.at(2).trimmed();
        }
        if (check.remedy.isEmpty() && check.status != CheckStatus::Ok) {
            check.remedy = remedyForCheckName(name);
        }
        report.checks.append(check);
        sawMarker = true;
    }

    const bool exitOk = result.exitStatus == QProcess::NormalExit && result.exitCode == 0;
    if (!sawMarker) {
        EnvironmentCheck check;
        check.name = QStringLiteral("Toolbox container");
        check.status = CheckStatus::Error;
        const QString combined = result.combinedOutput();
        const ContainerFailureKind failure = classifyContainerFailure(combined);
        check.detail = containerFailureDetail(failure, result.exitCode, combined);
        check.remedy = containerFailureRemedy(failure);
        report.checks.append(check);
    } else if (!exitOk) {
        EnvironmentCheck check;
        check.name = QStringLiteral("Toolbox container");
        check.status = CheckStatus::Error;
        const QString failureOutput = result.standardError.trimmed().isEmpty()
            ? result.combinedOutput()
            : result.standardError;
        QString detail = QStringLiteral("container probe exited with code %1").arg(result.exitCode);
        if (!failureOutput.trimmed().isEmpty()) {
            detail += QStringLiteral(": %1").arg(excerpt(failureOutput));
        }
        check.detail = detail;
        const ContainerFailureKind failure = classifyContainerFailure(result.combinedOutput());
        if (failure != ContainerFailureKind::Unknown) {
            check.remedy = containerFailureRemedy(failure);
        } else {
            check.remedy = QStringLiteral("Check aux/ctr/probe.sh is current, then re-run the probe with 'toolbox run --container devkitpro bash -l -s'.");
        }
        report.checks.append(check);
    }

    bool hasMakerom = false;
    bool hasBannertool = false;
    for (const EnvironmentCheck& check : report.checks) {
        if (check.name == QStringLiteral("makerom")) {
            hasMakerom = true;
        }
        if (check.name == QStringLiteral("bannertool")) {
            hasBannertool = true;
        }
    }
    if (!hasMakerom || !hasBannertool) {
        EnvironmentReport cacheReport;
        appendCacheChecks(&cacheReport, resolvedBuildDir);
        for (const EnvironmentCheck& check : cacheReport.checks) {
            if (check.name == QStringLiteral("makerom") && hasMakerom) {
                continue;
            }
            if (check.name == QStringLiteral("bannertool") && hasBannertool) {
                continue;
            }
            report.checks.append(check);
        }
    }

    return report;
}

EnvironmentReport EnvironmentProbe::probeContainer() const
{
    return probeContainerInternal(QString());
}

EnvironmentReport EnvironmentProbe::probeAll(const QString& buildDir) const
{
    EnvironmentReport report = probeHost();

    QString resolvedBuildDir;
    if (!buildDir.trimmed().isEmpty()) {
        resolvedBuildDir = QDir::isAbsolutePath(buildDir)
            ? QDir::cleanPath(buildDir)
            : QDir::cleanPath(QDir(m_repoRoot).absoluteFilePath(buildDir));
    }

    const QString toolboxPath = resolveExecutable(m_toolboxProgram);
    if (toolboxPath.isEmpty()) {
        EnvironmentCheck check;
        check.name = QStringLiteral("Container probe");
        check.status = CheckStatus::Info;
        check.detail = QStringLiteral("toolbox is not available; skipped container checks and ran host-only checks");
        check.remedy = QStringLiteral("Install Toolbx (toolbox) on the host to run the devkitpro container checks.");
        report.checks.append(check);
        appendCacheChecks(&report, resolvedBuildDir);
        return report;
    }

    const EnvironmentReport container = probeContainerInternal(resolvedBuildDir);
    for (const EnvironmentCheck& check : container.checks) {
        report.checks.append(check);
    }
    return report;
}

} // namespace p8vc
