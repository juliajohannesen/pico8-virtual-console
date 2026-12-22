#include "BuildController.hpp"

#include "EnvironmentProbe.hpp"
#include "InputValidator.hpp"
#include "MesonDriver.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QLockFile>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTime>
#include <QTimer>
#include <QtConcurrent>

#if defined(Q_OS_UNIX)
#include <csignal>
#include <unistd.h>
#endif

namespace p8vc {

namespace {

QString quoteArgumentForLog(const QString& argument)
{
    if (argument.isEmpty()) {
        return QStringLiteral("''");
    }
    bool needsQuotes = false;
    for (const QChar c : argument) {
        if (c.isSpace() || c == QLatin1Char('"') || c == QLatin1Char('\'')
            || c == QLatin1Char('\\') || c == QLatin1Char('$') || c == QLatin1Char(';')
            || c == QLatin1Char('&') || c == QLatin1Char('|') || c == QLatin1Char('(')
            || c == QLatin1Char(')') || c == QLatin1Char('*') || c == QLatin1Char('?')
            || c == QLatin1Char('<') || c == QLatin1Char('>') || c == QLatin1Char('`')) {
            needsQuotes = true;
            break;
        }
    }
    if (!needsQuotes) {
        return argument;
    }
    QString escaped = argument;
    escaped.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    escaped.replace(QLatin1Char('"'), QStringLiteral("\\\""));
    return QLatin1Char('"') + escaped + QLatin1Char('"');
}

QString formatCommandForLog(const QString& program, const QStringList& arguments)
{
    QStringList parts;
    parts << quoteArgumentForLog(program);
    for (const QString& argument : arguments) {
        parts << quoteArgumentForLog(argument);
    }
    return parts.join(QLatin1Char(' '));
}

QString lastNonEmptyLine(const QString& text)
{
    const QStringList lines = text.split(QRegularExpression(QStringLiteral("[\\r\\n]+")), Qt::SkipEmptyParts);
    for (int i = lines.size() - 1; i >= 0; --i) {
        const QString trimmed = lines.at(i).trimmed();
        if (!trimmed.isEmpty()) {
            return trimmed;
        }
    }
    return {};
}

QString sanitizeForSummary(QString text)
{
    text = text.trimmed();
    if (text.size() > 240) {
        text = text.left(240) + QStringLiteral("...");
    }
    return text;
}

} // namespace

QString buildPhaseLabel(BuildPhase phase)
{
    switch (phase) {
    case BuildPhase::Idle:
        return QStringLiteral("Idle");
    case BuildPhase::Validate:
        return QStringLiteral("Validate");
    case BuildPhase::Environment:
        return QStringLiteral("Environment");
    case BuildPhase::Configure:
        return QStringLiteral("Configure");
    case BuildPhase::PrepareCart:
        return QStringLiteral("Prepare cartridge");
    case BuildPhase::BuildRuntime:
        return QStringLiteral("Prepare runtime");
    case BuildPhase::Package:
        return QStringLiteral("Package");
    case BuildPhase::Export:
        return QStringLiteral("Export");
    case BuildPhase::Complete:
        return QStringLiteral("Complete");
    case BuildPhase::Failed:
        return QStringLiteral("Failed");
    case BuildPhase::Canceled:
        return QStringLiteral("Canceled");
    }
    return QStringLiteral("Unknown");
}

BuildController::BuildController(const QString& repoRoot,
                                 const BuildOptions& options,
                                 QObject* parent)
    : QObject(parent)
    , m_repoRoot(QDir::cleanPath(QDir(repoRoot.trimmed().isEmpty() ? QDir::currentPath() : repoRoot).absolutePath()))
    , m_options(options)
{
    qRegisterMetaType<p8vc::BuildPhase>("p8vc::BuildPhase");
    qRegisterMetaType<p8vc::BuildResult>("p8vc::BuildResult");

    m_killTimer = new QTimer(this);
    m_killTimer->setSingleShot(true);
    connect(m_killTimer, &QTimer::timeout, this, [this]() {
        if (m_destroying || !m_process || m_process->state() == QProcess::NotRunning) {
            return;
        }
        const qint64 pid = m_process->processId();
        if (pid > 0) {
#if defined(Q_OS_UNIX)
            appendLog(QStringLiteral("Cancellation grace period elapsed; sending SIGKILL to process group %1").arg(pid));
            ::kill(-static_cast<pid_t>(pid), SIGKILL);
#else
            m_process->kill();
#endif
        } else {
            m_process->kill();
        }
    });
}

BuildController::~BuildController()
{
    m_destroying = true;
    if (m_killTimer) {
        m_killTimer->stop();
    }
    if (m_process) {
        QProcess* process = m_process;
        m_process = nullptr;
        process->disconnect(this);
        if (process->state() != QProcess::NotRunning) {
#if defined(Q_OS_UNIX)
            const qint64 pid = process->processId();
            if (pid > 0) {
                ::kill(-static_cast<pid_t>(pid), SIGKILL);
            } else {
                process->kill();
            }
#else
            process->kill();
#endif
            process->waitForFinished(2000);
        }
        delete process;
    }
    releaseLock();
}

void BuildController::setOptions(const BuildOptions& options)
{
    m_options = options;
}

BuildOptions BuildController::options() const
{
    return m_options;
}

bool BuildController::isRunning() const
{
    return m_running;
}

BuildPhase BuildController::phase() const
{
    return m_phase;
}

BuildResult BuildController::lastResult() const
{
    return m_result;
}

QString BuildController::logText() const
{
    return m_log;
}

QString BuildController::currentBuildDir() const
{
    return m_buildDir;
}

QString BuildController::resolveRepoPath(const QString& path) const
{
    if (path.isEmpty()) {
        return {};
    }
    if (QDir::isAbsolutePath(path)) {
        return QDir::cleanPath(path);
    }
    return QDir::cleanPath(QDir(m_repoRoot).filePath(path));
}

void BuildController::setPhase(BuildPhase phase)
{
    m_phase = phase;
    const QString label = buildPhaseLabel(phase);
    appendLog(QStringLiteral("=== Phase: %1 ===").arg(label));
    if (!m_destroying) {
        emit phaseChanged(phase, label);
    }
}

void BuildController::appendLog(const QString& entry)
{
    const QStringList lines = entry.split(QLatin1Char('\n'));
    for (const QString& line : lines) {
        if (line.isEmpty()) {
            continue;
        }
        const QString stamped = QTime::currentTime().toString(QStringLiteral("HH:mm:ss.zzz"))
            + QLatin1Char(' ') + line;
        m_log += stamped;
        m_log += QLatin1Char('\n');
        if (!m_destroying) {
            emit logLine(stamped);
        }
    }
}

bool BuildController::acquireLock(const QString& buildDir, QString* error)
{
    releaseLock();
    const QString cleanBuildDir = QDir::cleanPath(buildDir);
    const QFileInfo buildInfo(cleanBuildDir);
    const QDir parentDir = buildInfo.absoluteDir();
    const QString parentPath = parentDir.absolutePath();
    if (!parentDir.exists()) {
        if (!QDir().mkpath(parentPath)) {
            if (error) {
                *error = QStringLiteral("Could not create build directory parent: %1").arg(parentPath);
            }
            return false;
        }
    }
    const QString lockPath = cleanBuildDir + QStringLiteral(".p8vc-builder.lock");
    std::unique_ptr<QLockFile> lock(new QLockFile(lockPath));
    lock->setStaleLockTime(30000);
    if (!lock->tryLock(0)) {
        if (error) {
            *error = QStringLiteral("Another P8VC Builder job is already using build directory %1 (lock file: %2)")
                         .arg(cleanBuildDir, lockPath);
        }
        return false;
    }
    m_lockPath = lockPath;
    m_lock = std::move(lock);
    return true;
}

void BuildController::releaseLock()
{
    if (m_lock) {
        m_lock->unlock();
        m_lock.reset();
    }
}

void BuildController::start(const BuildProfile& profile,
                            const QVector<BuildProfile>& existingProfiles)
{
    if (m_running) {
        return;
    }
    if (m_process) {
        destroyProcess();
    }
    m_profile = profile;
    m_hasProfile = true;
    m_existingProfiles = existingProfiles;
    m_log.clear();
    m_result = BuildResult();
    m_result.profileId = profile.id;
    m_result.displayTitle = profile.displayTitle;
    m_result.titleId = profile.fullTitleId();
    m_buildDir.clear();
    m_outputDir.clear();
    m_lockPath.clear();
    m_packagedArtifacts.clear();
    m_exportFailed = false;
    m_cancelRequested = false;
    ++m_environmentGeneration;
    m_readBuffer.clear();
    m_currentOutput.clear();
    m_phase = BuildPhase::Idle;
    m_running = true;
    m_jobTimer.start();
    appendLog(QStringLiteral("Starting build for profile '%1' (%2)")
                  .arg(profile.name.isEmpty() ? profile.id : profile.name,
                       packageModeToString(profile.mode)));
    emit started();
    emit runningChanged(true);
    beginValidate();
}

void BuildController::beginValidate()
{
    setPhase(BuildPhase::Validate);
    InputValidator validator(m_repoRoot);
    const ValidationResult validation = validator.validate(m_profile, m_existingProfiles);
    for (const ValidationMessage& message : validation.messages) {
        appendLog(QStringLiteral("  [%1] %2%3")
                      .arg(checkSeverityToString(message.severity),
                           message.field.isEmpty() ? QString() : message.field + QStringLiteral(": "),
                           message.message));
    }
    if (validation.hasErrors()) {
        const QStringList errors = validation.errors();
        finishFailure(QStringLiteral("Validation failed: %1").arg(errors.join(QStringLiteral("; "))),
                      errors.join(QLatin1Char('\n')));
        return;
    }

    MesonDriver driver(m_repoRoot, m_options.mesonProgram);
    m_buildDir = driver.resolvedBuildDir(m_profile);
    m_result.buildDirectory = m_buildDir;
    m_outputDir = resolveRepoPath(m_profile.outputDir);
    m_result.outputDirectory = m_outputDir;

    QString lockError;
    if (!acquireLock(m_buildDir, &lockError)) {
        finishFailure(lockError, lockError);
        return;
    }
    if (m_options.standalone) {
        beginStandalone();
    } else {
        beginEnvironment();
    }
}

void BuildController::beginStandalone()
{
    if (m_cancelRequested) {
        finishCanceled();
        return;
    }
    if (!m_profile.buildCia && !m_profile.build3dsx) {
        const QString message = QStringLiteral("No output format selected; enable CIA or 3DSX packaging.");
        finishFailure(message, message);
        return;
    }

    const QString driver = standaloneDriverPath(m_options, m_repoRoot);
    if (!QFileInfo(driver).isFile()) {
        const QString message = QStringLiteral("Standalone build driver is missing: %1").arg(driver);
        finishFailure(message, message);
        return;
    }

    const QString python = standalonePythonProgram(m_options, m_repoRoot);

    setPhase(BuildPhase::PrepareCart);
    appendLog(QStringLiteral("Standalone engine: using the prebuilt ARM runtime; Meson and Toolbx are not required."));
    QStringList arguments = standalonePythonInvocation(driver);
    arguments << QStringLiteral("--mode")
              << (m_profile.mode == PackageMode::StarfallRuntime ? QStringLiteral("runtime")
                                                                 : QStringLiteral("game"))
              << QStringLiteral("--cart") << resolveRepoPath(m_profile.cartPath)
              << QStringLiteral("--build-dir") << m_buildDir
              << QStringLiteral("--formats");
    if (m_profile.buildCia) {
        arguments << QStringLiteral("cia");
    }
    if (m_profile.build3dsx) {
        arguments << QStringLiteral("3dsx");
    }
    arguments
        << QStringLiteral("--title") << m_profile.displayTitle
        << QStringLiteral("--publisher") << m_profile.publisher
        << QStringLiteral("--internal-title") << m_profile.internalTitle
        << QStringLiteral("--product-code") << m_profile.productCode
        << QStringLiteral("--unique-id") << m_profile.uniqueId;
    if (!m_profile.customIconPath.trimmed().isEmpty()) {
        arguments << QStringLiteral("--custom-icon") << resolveRepoPath(m_profile.customIconPath);
    }
    if (!m_profile.menuIconsDir.trimmed().isEmpty()) {
        arguments << QStringLiteral("--menu-icons") << resolveRepoPath(m_profile.menuIconsDir);
    }
    if (!m_profile.menuAudioDir.trimmed().isEmpty()) {
        arguments << QStringLiteral("--menu-audio") << resolveRepoPath(m_profile.menuAudioDir);
    }
    if (m_profile.vcCandidate) {
        arguments << QStringLiteral("--vc-candidate");
    }
    runCommand(python, arguments, QStringLiteral("Standalone package"), [this]() { finishPackaging(); });
}

void BuildController::beginEnvironment()
{
    if (m_cancelRequested) {
        finishCanceled();
        return;
    }
    setPhase(BuildPhase::Environment);
    if (!m_options.runEnvironmentPreflight) {
        appendLog(QStringLiteral("Environment preflight skipped by options."));
        beginConfigure();
        return;
    }

    const quint64 generation = ++m_environmentGeneration;
    const QString repoRoot = m_repoRoot;
    const QString toolboxProgram = m_options.toolboxProgram;
    const QString mesonProgram = m_options.mesonProgram;
    const QString pythonProgram = m_options.pythonProgram;
    const QString buildDir = m_buildDir;
    auto* watcher = new QFutureWatcher<EnvironmentReport>(this);
    connect(watcher, &QFutureWatcher<EnvironmentReport>::finished, this,
            [this, watcher, generation]() {
        const EnvironmentReport report = watcher->result();
        watcher->deleteLater();
        if (generation != m_environmentGeneration || !m_running || m_cancelRequested
            || m_phase != BuildPhase::Environment) {
            return;
        }
        finishEnvironment(report);
    });
    watcher->setFuture(QtConcurrent::run([repoRoot, toolboxProgram, mesonProgram, pythonProgram, buildDir]() {
        EnvironmentProbe probe(repoRoot, toolboxProgram, mesonProgram, pythonProgram);
        return probe.probeAll(buildDir);
    }));
}

void BuildController::finishEnvironment(const EnvironmentReport& report)
{
    for (const EnvironmentCheck& check : report.checks) {
        const QString remedy = check.remedy.isEmpty() ? QString() : QStringLiteral(" (remedy: %1)").arg(check.remedy);
        appendLog(QStringLiteral("  [%1] %2: %3%4")
                      .arg(checkStatusLabel(check.status), check.name, check.detail, remedy));
    }
    if (!report.ok()) {
        QStringList errorNames;
        QStringList rawLines;
        QString firstDetail;
        bool toolboxProblem = false;
        bool devkitProblem = false;
        for (const EnvironmentCheck& check : report.checks) {
            if (check.status != CheckStatus::Error) {
                continue;
            }
            errorNames << check.name;
            rawLines << QStringLiteral("%1: %2%3")
                            .arg(check.name, check.detail,
                                 check.remedy.isEmpty() ? QString() : QStringLiteral(" — %1").arg(check.remedy));
            if (firstDetail.isEmpty()) {
                firstDetail = check.detail;
            }
            const QString lower = (check.name + QLatin1Char(' ') + check.detail + QLatin1Char(' ')
                                   + check.remedy).toLower();
            const QString nameLower = check.name.toLower();
            if (nameLower.contains(QStringLiteral("toolbox")) || nameLower.contains(QStringLiteral("container"))
                || nameLower.contains(QStringLiteral("podman")) || lower.contains(QStringLiteral("podman"))) {
                toolboxProblem = true;
            }
            if (lower.contains(QStringLiteral("devkitpro")) || lower.contains(QStringLiteral("arm-none-eabi-cmake"))
                || lower.contains(QStringLiteral("libctru")) || lower.contains(QStringLiteral("citro"))
                || lower.contains(QStringLiteral("smdhtool")) || lower.contains(QStringLiteral("3dsxtool"))
                || lower.contains(QStringLiteral("pillow")) || lower.contains(QStringLiteral("bsdtar"))
                || lower.contains(QStringLiteral("sha256sum")) || lower.contains(QStringLiteral("curl"))) {
                devkitProblem = true;
            }
        }
        QString summary;
        if (toolboxProblem) {
            summary = QStringLiteral("Toolbox / devkitPro container is unavailable or misconfigured: %1")
                          .arg(firstDetail);
        } else if (devkitProblem) {
            summary = QStringLiteral("Missing devkitPro dependencies in the devkitpro container: %1")
                          .arg(errorNames.join(QStringLiteral(", ")));
        } else {
            summary = QStringLiteral("Environment preflight failed: %1")
                          .arg(errorNames.join(QStringLiteral(", ")));
        }
        finishFailure(summary, rawLines.join(QLatin1Char('\n')));
        return;
    }
    beginConfigure();
}

void BuildController::beginConfigure()
{
    if (m_cancelRequested) {
        finishCanceled();
        return;
    }
    setPhase(BuildPhase::Configure);
    MesonDriver driver(m_repoRoot, m_options.mesonProgram);
    bool existingDir = false;
    const QFileInfo buildInfo(m_buildDir);
    if (buildInfo.exists()) {
        if (!buildInfo.isDir()) {
            const QString message = QStringLiteral("Build path exists but is not a directory: %1").arg(m_buildDir);
            finishFailure(message, message);
            return;
        }
        QDir dir(m_buildDir);
        const QStringList entries = dir.entryList(
            QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
        if (!entries.isEmpty()) {
            QString error;
            if (!driver.isMesonBuildDirectory(m_buildDir, &error)) {
                const QString message = QStringLiteral("Refusing to configure foreign or invalid build directory %1: %2")
                                            .arg(m_buildDir, error);
                finishFailure(message, error);
                return;
            }
            existingDir = true;
        }
    }
    appendLog(existingDir ? QStringLiteral("Existing Meson build directory detected; reconfiguring.")
                          : QStringLiteral("Configuring a new Meson build directory."));
    const ProcessCommand command = existingDir ? driver.reconfigureCommand(m_profile)
                                               : driver.setupCommand(m_profile);
    runCommand(command.program, command.arguments,
               existingDir ? QStringLiteral("Reconfigure") : QStringLiteral("Configure"),
               [this]() { beginPrepareCart(); });
}

void BuildController::beginPrepareCart()
{
    if (m_cancelRequested) {
        finishCanceled();
        return;
    }
    setPhase(BuildPhase::PrepareCart);
    MesonDriver driver(m_repoRoot, m_options.mesonProgram);
    const ProcessCommand command = driver.prepareCartCommand(m_profile);
    runCommand(command.program, command.arguments, QStringLiteral("Prepare cartridge"),
               [this]() { beginBuildRuntime(); });
}

void BuildController::beginBuildRuntime()
{
    if (m_cancelRequested) {
        finishCanceled();
        return;
    }
    setPhase(BuildPhase::BuildRuntime);
    MesonDriver driver(m_repoRoot, m_options.mesonProgram);
    const ProcessCommand command = driver.buildRuntimeCommand(m_profile);
    runCommand(command.program, command.arguments, QStringLiteral("Build native runtime"),
               [this]() { beginPackage(); });
}

void BuildController::beginPackage()
{
    if (m_cancelRequested) {
        finishCanceled();
        return;
    }
    setPhase(BuildPhase::Package);
    if (!m_profile.buildCia && !m_profile.build3dsx) {
        const QString message = QStringLiteral("No output format selected; enable CIA or 3DSX packaging.");
        finishFailure(message, message);
        return;
    }
    MesonDriver driver(m_repoRoot, m_options.mesonProgram);
    const ProcessCommand command = driver.packageCommand(m_profile);
    runCommand(command.program, command.arguments, QStringLiteral("Package artifacts"),
               [this]() { finishPackaging(); });
}

void BuildController::finishPackaging()
{
    const QString stem = m_profile.mode == PackageMode::StarfallRuntime
        ? QStringLiteral("runtime")
        : QStringLiteral("game");
    QStringList expected;
    if (m_profile.buildCia) {
        expected << QDir(m_buildDir).filePath(QStringLiteral("p8vc-%1.cia").arg(stem));
    }
    if (m_profile.build3dsx) {
        expected << QDir(m_buildDir).filePath(QStringLiteral("p8vc-%1.3dsx").arg(stem));
    }
    m_result.packaged.clear();
    m_packagedArtifacts.clear();
    for (const QString& path : expected) {
        const QFileInfo info(path);
        if (!info.exists() || !info.isFile() || info.size() <= 0) {
            const QString message = QStringLiteral("Packaging completed but expected artifact is missing or empty: %1")
                                        .arg(path);
            finishFailure(message, message);
            return;
        }
        const QString cleanPath = QDir::cleanPath(info.absoluteFilePath());
        const QString kind = cleanPath.endsWith(QStringLiteral(".cia"), Qt::CaseInsensitive)
            ? QStringLiteral("cia")
            : QStringLiteral("3dsx");
        m_result.packaged.append(PackagedFile{kind, cleanPath});
        const QString fileName = ArtifactExporter::suggestedFileName(m_profile, kind);
        m_packagedArtifacts.append(PackagedArtifact{kind, cleanPath, fileName});
        appendLog(QStringLiteral("  packaged %1: %2").arg(kind, cleanPath));
    }
    if (m_packagedArtifacts.isEmpty()) {
        const QString message = QStringLiteral("Packaging produced no artifacts.");
        finishFailure(message, message);
        return;
    }
    beginExport();
}

void BuildController::beginExport()
{
    if (m_cancelRequested) {
        finishCanceled();
        return;
    }
    setPhase(BuildPhase::Export);
    appendLog(QStringLiteral("Exporting %1 artifact(s) to %2")
                  .arg(m_packagedArtifacts.size())
                  .arg(m_outputDir));
    const ExportResult exportResult = ArtifactExporter::exportArtifacts(
        m_packagedArtifacts, m_outputDir, m_options.overwriteExisting);
    if (!exportResult.ok) {
        QString summary;
        if (exportResult.requiresOverwrite) {
            summary = QStringLiteral("Export failed: one or more output files already exist in %1. Enable overwrite to replace them.")
                          .arg(m_outputDir);
        } else if (!exportResult.error.trimmed().isEmpty()) {
            summary = QStringLiteral("Export failed: %1").arg(exportResult.error.trimmed());
        } else {
            summary = QStringLiteral("Export failed: could not write the packaged artifacts to %1.")
                          .arg(m_outputDir);
        }
        finishExportFailure(summary, exportResult.error);
        return;
    }
    m_result.artifacts = exportResult.artifacts;
    for (const ExportedArtifact& artifact : m_result.artifacts) {
        appendLog(QStringLiteral("  exported %1: %2 (%3 bytes)")
                      .arg(artifact.kind, artifact.outputPath)
                      .arg(artifact.size));
    }
    finishSuccess();
}

void BuildController::runCommand(const QString& program,
                                 const QStringList& arguments,
                                 const QString& label,
                                 std::function<void()> onSuccess)
{
    if (m_destroying) {
        return;
    }
    if (m_cancelRequested) {
        finishCanceled();
        return;
    }
    m_currentProgram = program;
    m_currentArguments = arguments;
    m_currentOutput.clear();
    m_readBuffer.clear();
    m_onProcessSuccess = std::move(onSuccess);

    appendLog(QStringLiteral("%1: $ %2").arg(label, formatCommandForLog(program, arguments)));
    appendLog(QStringLiteral("  cwd: %1").arg(m_repoRoot));

    QProcess* process = new QProcess(this);
    m_process = process;
    process->setProcessChannelMode(QProcess::MergedChannels);
    process->setWorkingDirectory(m_repoRoot);
    process->setProcessEnvironment(QProcessEnvironment::systemEnvironment());
    process->setProgram(program);
    process->setArguments(arguments);
#if defined(Q_OS_UNIX)
    process->setChildProcessModifier([]() {
        ::setpgid(0, 0);
    });
#endif
    connect(process, &QProcess::readyReadStandardOutput,
            this, &BuildController::handleProcessReadyRead);
    connect(process, &QProcess::started, this, [this, process]() {
        if (process != m_process || !m_cancelRequested) {
            return;
        }
        const qint64 pid = process->processId();
        if (pid > 0) {
#if defined(Q_OS_UNIX)
            ::kill(-static_cast<pid_t>(pid), SIGTERM);
#endif
        } else {
            process->terminate();
        }
        m_killTimer->start(qMax(0, m_options.cancelGraceMs));
    });
    connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            this, &BuildController::handleProcessFinished);
    connect(process, &QProcess::errorOccurred, this, &BuildController::handleProcessError);

    m_processTimer.start();
    process->start();
}

void BuildController::handleProcessReadyRead()
{
    if (!m_process || sender() != m_process) {
        return;
    }
    const QByteArray chunk = m_process->readAllStandardOutput();
    if (chunk.isEmpty()) {
        return;
    }
    m_readBuffer += chunk;
    processReadBuffer(false);
}

void BuildController::processReadBuffer(bool flush)
{
    while (!m_readBuffer.isEmpty()) {
        const int newlineIndex = m_readBuffer.indexOf('\n');
        const int carriageIndex = m_readBuffer.indexOf('\r');
        int index = -1;
        bool carriage = false;
        if (newlineIndex >= 0 && carriageIndex >= 0) {
            if (carriageIndex < newlineIndex) {
                index = carriageIndex;
                carriage = true;
            } else {
                index = newlineIndex;
            }
        } else if (newlineIndex >= 0) {
            index = newlineIndex;
        } else if (carriageIndex >= 0) {
            index = carriageIndex;
            carriage = true;
        } else {
            break;
        }
        const QByteArray segment = m_readBuffer.left(index);
        m_readBuffer.remove(0, index + 1);
        if (carriage && m_readBuffer.startsWith('\n')) {
            m_readBuffer.remove(0, 1);
        }
        if (!segment.isEmpty()) {
            handleOutputLine(QString::fromUtf8(segment));
        }
    }
    if (flush && !m_readBuffer.isEmpty()) {
        const QByteArray segment = m_readBuffer;
        m_readBuffer.clear();
        handleOutputLine(QString::fromUtf8(segment));
    }
}

void BuildController::handleOutputLine(const QString& rawLine)
{
    static const QRegularExpression ansiEscape(QStringLiteral("\\x1B\\[[0-9;?]*[ -/]*[@-~]"));
    QString line = rawLine;
    line.remove(ansiEscape);
    while (line.endsWith(QLatin1Char('\r'))) {
        line.chop(1);
    }
    if (line.isEmpty()) {
        return;
    }
    appendLog(QStringLiteral("  ") + line);
    m_currentOutput += line;
    m_currentOutput += QLatin1Char('\n');

    const QString marker = QStringLiteral("P8VC_PROGRESS");
    const int markerIndex = line.indexOf(marker);
    if (markerIndex >= 0) {
        QString detail = line.mid(markerIndex + marker.size()).trimmed();
        while (detail.startsWith(QLatin1Char(':')) || detail.startsWith(QLatin1Char('='))
               || detail.startsWith(QLatin1Char('-'))) {
            detail.remove(0, 1);
            detail = detail.trimmed();
        }
        if (!detail.isEmpty()) {
            if (m_options.standalone) {
                if (detail == QLatin1String("standalone.capture-screen")
                    || detail == QLatin1String("standalone.presentation")) {
                    if (m_phase != BuildPhase::BuildRuntime) {
                        setPhase(BuildPhase::BuildRuntime);
                    }
                } else if (detail == QLatin1String("standalone.package") && m_phase != BuildPhase::Package) {
                    setPhase(BuildPhase::Package);
                }
            }
            emit phaseProgress(detail);
            emit progressText(detail);
        }
        return;
    }

    static const QRegularExpression ninjaProgress(
        QStringLiteral("^\\s*\\[\\s*\\d+/\\d+(?:/\\d+)?\\s*\\]"));
    if (ninjaProgress.match(line).hasMatch()) {
        const QString progress = line.trimmed();
        emit phaseProgress(progress);
        emit progressText(progress);
    }
}

void BuildController::destroyProcess()
{
    QProcess* process = m_process;
    m_process = nullptr;
    m_onProcessSuccess = nullptr;
    if (!process) {
        return;
    }
    if (m_killTimer) {
        m_killTimer->stop();
    }
    process->disconnect(this);
    if (process->state() != QProcess::NotRunning) {
        process->kill();
        process->waitForFinished(1000);
    }
    process->deleteLater();
}

void BuildController::handleProcessFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    if (m_destroying || !m_process || sender() != m_process) {
        return;
    }
    handleProcessReadyRead();
    processReadBuffer(true);
    if (m_killTimer) {
        m_killTimer->stop();
    }
    const qint64 durationMs = m_processTimer.elapsed();
    const bool normalExit = exitStatus == QProcess::NormalExit;
    appendLog(QStringLiteral("  exit code %1 (%2, %3 ms)")
                  .arg(exitCode)
                  .arg(normalExit ? QStringLiteral("normal exit") : QStringLiteral("crashed"))
                  .arg(durationMs));
    const QString output = m_currentOutput;
    const bool wasCanceled = m_cancelRequested;
    const std::function<void()> callback = m_onProcessSuccess;
    destroyProcess();
    if (wasCanceled) {
        finishCanceled();
        return;
    }
    if (!normalExit || exitCode != 0) {
        finishFailure(summarizeFailure(m_phase, output, exitCode, !normalExit), output);
        return;
    }
    if (callback) {
        callback();
    }
}

void BuildController::handleProcessError(QProcess::ProcessError error)
{
    if (m_destroying || !m_process || sender() != m_process) {
        return;
    }
    if (error != QProcess::FailedToStart) {
        return;
    }
    const QString errorString = m_process->errorString();
    const QString program = m_currentProgram;
    appendLog(QStringLiteral("  failed to start: %1").arg(errorString));
    const QString raw = m_currentOutput + errorString;
    const bool wasCanceled = m_cancelRequested;
    destroyProcess();
    if (wasCanceled) {
        finishCanceled();
        return;
    }
    const QString summary = m_options.standalone
        ? QStringLiteral("Standalone Python could not be started: %1. Check the application's bundled Python environment. (%2)")
              .arg(program, sanitizeForSummary(errorString))
        : QStringLiteral("Could not start %1: %2").arg(program, sanitizeForSummary(errorString));
    finishFailure(summary, raw);
}

void BuildController::cancel()
{
    if (!m_running || m_cancelRequested) {
        return;
    }
    m_cancelRequested = true;
    appendLog(QStringLiteral("Cancellation requested."));
    if (m_process && m_process->state() != QProcess::NotRunning) {
        const qint64 pid = m_process->processId();
        if (pid > 0) {
#if defined(Q_OS_UNIX)
            appendLog(QStringLiteral("Sending SIGTERM to process group %1").arg(pid));
            ::kill(-static_cast<pid_t>(pid), SIGTERM);
#else
            m_process->terminate();
#endif
        } else {
            m_process->terminate();
        }
        m_killTimer->start(qMax(0, m_options.cancelGraceMs));
    } else {
        finishCanceled();
    }
}

void BuildController::retryExport()
{
    if (m_running) {
        return;
    }
    if (!m_hasProfile || !m_exportFailed || m_packagedArtifacts.isEmpty()) {
        return;
    }
    if (m_buildDir.isEmpty() || m_outputDir.isEmpty()) {
        return;
    }

    m_running = true;
    m_cancelRequested = false;
    m_exportFailed = false;
    m_jobTimer.start();
    emit runningChanged(true);

    QString lockError;
    if (!acquireLock(m_buildDir, &lockError)) {
        m_result.success = false;
        m_result.finalPhase = BuildPhase::Failed;
        m_result.errorSummary = QStringLiteral("Export retry failed: %1").arg(lockError);
        m_result.rawError = lockError;
        m_result.elapsedMs = m_jobTimer.elapsed();
        m_exportFailed = true;
        appendLog(m_result.errorSummary);
        releaseLock();
        setPhase(BuildPhase::Failed);
        m_running = false;
        emit runningChanged(false);
        emit exportFailed(m_result);
        emit finished(m_result);
        return;
    }

    setPhase(BuildPhase::Export);
    appendLog(QStringLiteral("Retrying export to %1").arg(m_outputDir));
    const ExportResult exportResult = ArtifactExporter::exportArtifacts(
        m_packagedArtifacts, m_outputDir, m_options.overwriteExisting);
    if (!exportResult.ok) {
        QString summary;
        if (exportResult.requiresOverwrite) {
            summary = QStringLiteral("Export failed: one or more output files already exist in %1. Enable overwrite to replace them.")
                          .arg(m_outputDir);
        } else if (!exportResult.error.trimmed().isEmpty()) {
            summary = QStringLiteral("Export failed: %1").arg(exportResult.error.trimmed());
        } else {
            summary = QStringLiteral("Export failed: could not write the packaged artifacts to %1.")
                          .arg(m_outputDir);
        }
        m_result.success = false;
        m_result.finalPhase = BuildPhase::Failed;
        m_result.errorSummary = summary;
        m_result.rawError = exportResult.error;
        m_result.artifacts.clear();
        m_result.elapsedMs = m_jobTimer.elapsed();
        m_exportFailed = true;
        appendLog(QStringLiteral("Export retry failed: %1").arg(summary));
        releaseLock();
        setPhase(BuildPhase::Failed);
        m_running = false;
        emit runningChanged(false);
        emit exportFailed(m_result);
        emit finished(m_result);
        return;
    }

    m_result.artifacts = exportResult.artifacts;
    for (const ExportedArtifact& artifact : m_result.artifacts) {
        appendLog(QStringLiteral("  exported %1: %2 (%3 bytes)")
                      .arg(artifact.kind, artifact.outputPath)
                      .arg(artifact.size));
    }
    m_result.success = true;
    m_result.finalPhase = BuildPhase::Complete;
    m_result.errorSummary.clear();
    m_result.rawError.clear();
    m_result.elapsedMs = m_jobTimer.elapsed();
    m_exportFailed = false;
    releaseLock();
    setPhase(BuildPhase::Complete);
    m_running = false;
    emit runningChanged(false);
    emit finished(m_result);
}

bool BuildController::saveLog(const QString& path, QString* error) const
{
    const auto fail = [&](const QString& message) {
        if (error) {
            *error = message;
        }
        return false;
    };
    if (path.trimmed().isEmpty()) {
        return fail(QStringLiteral("Log path is empty."));
    }
    const QFileInfo info(path);
    const QDir parent = info.absoluteDir();
    if (!parent.exists() && !QDir().mkpath(parent.absolutePath())) {
        return fail(QStringLiteral("Could not create log directory: %1").arg(parent.absolutePath()));
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return fail(QStringLiteral("Could not open log file %1: %2").arg(path, file.errorString()));
    }
    const QByteArray data = m_log.toUtf8();
    if (file.write(data) != data.size()) {
        file.cancelWriting();
        return fail(QStringLiteral("Could not write log file %1: %2").arg(path, file.errorString()));
    }
    if (!file.commit()) {
        return fail(QStringLiteral("Could not save log file %1: %2").arg(path, file.errorString()));
    }
    if (error) {
        error->clear();
    }
    return true;
}

QString standaloneDriverPath(const BuildOptions& options, const QString& repoRoot)
{
    const QString root = QDir::cleanPath(QDir(repoRoot.trimmed().isEmpty() ? QDir::currentPath() : repoRoot).absolutePath());
    QString driver = options.standaloneDriver.trimmed();
    if (!driver.isEmpty()) {
        return QDir::cleanPath(QDir::isAbsolutePath(driver) ? driver : QDir(root).filePath(driver));
    }
    driver = QDir(root).filePath(QStringLiteral("builder/standalone/build.py"));
    if (!QFileInfo(driver).isFile()) {
        const QString bundled = QDir(QCoreApplication::applicationDirPath())
            .filePath(QStringLiteral("resources/builder/standalone/build.py"));
        if (QFileInfo(bundled).isFile()) {
            driver = bundled;
        }
    }
    return driver;
}

QString standalonePythonProgram(const BuildOptions& options, const QString& repoRoot)
{
    QString python = options.pythonProgram.trimmed();
#if defined(Q_OS_WIN)
    if (python.isEmpty() || python == QLatin1String("python3")) {
        const QStringList candidates = {
            QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("python/python.exe")),
            QDir(repoRoot).filePath(QStringLiteral("builder/runtime/python/python.exe")),
        };
        python = QStringLiteral("python");
        for (const QString& candidate : candidates) {
            if (QFileInfo(candidate).isFile()) {
                python = candidate;
                break;
            }
        }
    }
#else
    if (python.isEmpty()) {
        python = QStringLiteral("python3");
    }
#endif
    return python;
}

QStringList standalonePythonInvocation(const QString& scriptPath)
{
    return { QStringLiteral("-B"), scriptPath };
}

QString BuildController::summarizeFailure(BuildPhase phase,
                                          const QString& output,
                                          int exitCode,
                                          bool crashed) const
{
    const QString lower = output.toLower();
    const auto hasAny = [&](std::initializer_list<const char*> needles) {
        for (const char* needle : needles) {
            if (lower.contains(QLatin1String(needle))) {
                return true;
            }
        }
        return false;
    };

    const bool toolboxMention = hasAny({"toolbox", "podman", "no such container",
                                         "container devkitpro not found", "container 'devkitpro'",
                                         "container \"devkitpro\"", "cannot connect to container",
                                         "failed to connect to container", "container is not running"});
    const bool toolboxFailure = hasAny({"command not found", "no such file", "not found", "cannot connect",
                                        "failed to connect", "connection refused", "no such container",
                                        "container not found", "unavailable", "failed to run", "cannot start",
                                        "cannot be started", "not installed", "is not running", "is not configured"});
    if (toolboxMention && toolboxFailure) {
        return QStringLiteral("Toolbox / devkitPro container is unavailable or not configured. Install Toolbx and verify the devkitpro container works.");
    }

    if (hasAny({"pillow", "no module named 'pil'", "no module named \"pil\""})
        && hasAny({"not found", "no module", "command not found", "failed", "missing"})) {
        if (m_options.standalone) {
            return QStringLiteral("The standalone Python environment is incomplete: Pillow is missing. Reinstall the application bundle.");
        }
        return QStringLiteral("Missing devkitPro Python dependency (Pillow). Install Pillow in the devkitpro container.");
    }

    if (hasAny({"arm-none-eabi-cmake", "libctru", "citro3d", "citro2d", "smdhtool",
                "3dsxtool", "devkitpro", "dkp-pacman", "cmake: command not found",
                "ninja: command not found", "make: command not found"})
        && hasAny({"command not found", "not found", "no such file", "missing",
                   "unbound variable", "cannot find", "could not find", "is not set",
                   "failed to find", "notfound"})) {
        return QStringLiteral("Missing devkitPro 3DS dependency (toolchain, libctru/Citro, or 3DS tools). Install 3ds-dev, libctru, citro3d/citro2d and 3dstools inside the devkitpro container.");
    }

    if (hasAny({"curl:", "could not resolve host", "failed to connect", "connection timed out",
                "network is unreachable", "ssl certificate", "download failed", "failed to download",
                "sha256sum", "checksum", "did not match", "bsdtar", "makerom-v", "bannertool-1"})) {
        if (hasAny({"curl:", "could not resolve", "failed to connect", "timed out",
                    "network is unreachable", "ssl certificate", "download", "checksum",
                    "sha256sum", "did not match", "bsdtar", "failed to fetch", "http"})) {
            return QStringLiteral("Could not download or verify the packaging tools (makerom/bannertool). Check network access and retry.");
        }
    }

    if (hasAny({"makerom", "bannertool", "smdh", "failed to create cia", "invalid rsf", "title.rsf"})) {
        return QStringLiteral("3DS packaging failed (makerom/bannertool). Check the title metadata, RSF, and packaging log.");
    }

    if (phase == BuildPhase::PrepareCart || hasAny({"#include", "cartridge", "p8.py", "__lua__"})) {
        if (hasAny({"#include", "cartridge", "p8.py", "__lua__", "no such file", "missing",
                    "could not", "failed", "error", "invalid"})) {
            return QStringLiteral("Cartridge could not be prepared. Check the .p8/.png path, __lua__ section, #include files, or 160x205 PNG image.");
        }
    }

    if (hasAny({"menu_icons", "menu_audio", "bclim", ".pcm", "invalid image",
                "cannot identify image", "unidentified image", "icon.png", "custom icon"})) {
        return QStringLiteral("Invalid menu or icon asset. Check the menu icons/audio directories and custom icon image.");
    }

    QString summary = QStringLiteral("Build step '%1' failed").arg(buildPhaseLabel(phase));
    if (crashed) {
        summary += QStringLiteral(" (process crashed)");
    } else if (exitCode >= 0) {
        summary += QStringLiteral(" (exit code %1)").arg(exitCode);
    }
    const QString lastLine = lastNonEmptyLine(output);
    if (!lastLine.isEmpty()) {
        summary += QStringLiteral(": %1").arg(sanitizeForSummary(lastLine));
    }
    return summary;
}

void BuildController::finishFailure(const QString& summary, const QString& rawError)
{
    if (!m_running) {
        return;
    }
    m_result.success = false;
    m_result.finalPhase = BuildPhase::Failed;
    m_result.errorSummary = summary;
    m_result.rawError = rawError;
    m_result.elapsedMs = m_jobTimer.elapsed();
    m_exportFailed = false;
    appendLog(QStringLiteral("Build failed: %1").arg(summary));
    releaseLock();
    setPhase(BuildPhase::Failed);
    m_running = false;
    if (!m_destroying) {
        emit runningChanged(false);
        emit failed(m_result);
        emit finished(m_result);
    }
}

void BuildController::finishExportFailure(const QString& summary, const QString& rawError)
{
    if (!m_running) {
        return;
    }
    m_result.success = false;
    m_result.finalPhase = BuildPhase::Failed;
    m_result.errorSummary = summary;
    m_result.rawError = rawError;
    m_result.artifacts.clear();
    m_result.elapsedMs = m_jobTimer.elapsed();
    m_exportFailed = true;
    appendLog(QStringLiteral("Export failed: %1").arg(summary));
    releaseLock();
    setPhase(BuildPhase::Failed);
    m_running = false;
    if (!m_destroying) {
        emit runningChanged(false);
        emit exportFailed(m_result);
        emit finished(m_result);
    }
}

void BuildController::finishCanceled()
{
    if (!m_running) {
        return;
    }
    m_result.success = false;
    m_result.finalPhase = BuildPhase::Canceled;
    m_result.errorSummary = QStringLiteral("Build canceled.");
    m_result.elapsedMs = m_jobTimer.elapsed();
    m_exportFailed = false;
    appendLog(QStringLiteral("Build canceled."));
    releaseLock();
    setPhase(BuildPhase::Canceled);
    m_running = false;
    if (!m_destroying) {
        emit runningChanged(false);
        emit canceled();
        emit finished(m_result);
    }
}

void BuildController::finishSuccess()
{
    if (!m_running) {
        return;
    }
    m_result.success = true;
    m_result.finalPhase = BuildPhase::Complete;
    m_result.errorSummary.clear();
    m_result.rawError.clear();
    m_result.elapsedMs = m_jobTimer.elapsed();
    m_exportFailed = false;
    releaseLock();
    setPhase(BuildPhase::Complete);
    m_running = false;
    if (!m_destroying) {
        emit runningChanged(false);
        emit finished(m_result);
    }
}

} // namespace p8vc
