#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>
#include <memory>

#include "ArtifactExporter.hpp"
#include "BuildProfile.hpp"

class QLockFile;
class QTimer;

namespace p8vc {

enum class BuildPhase {
    Idle,
    Validate,
    Environment,
    Configure,
    PrepareCart,
    BuildRuntime,
    Package,
    Export,
    Complete,
    Failed,
    Canceled,
};

QString buildPhaseLabel(BuildPhase phase);

struct EnvironmentReport;

struct PackagedFile {
    QString kind;
    QString path;
};

struct BuildResult {
    bool success = false;
    BuildPhase finalPhase = BuildPhase::Idle;
    QString profileId;
    QString displayTitle;
    QString titleId;
    QString buildDirectory;
    QString outputDirectory;
    QVector<ExportedArtifact> artifacts;
    QVector<PackagedFile> packaged;
    QString errorSummary;
    QString rawError;
    qint64 elapsedMs = 0;
};

struct BuildOptions {
    bool overwriteExisting = false;
    bool standalone = true;
    bool runEnvironmentPreflight = true;
    QString standaloneDriver;
    QString mesonProgram = QStringLiteral("meson");
    QString toolboxProgram = QStringLiteral("toolbox");
    QString pythonProgram = QStringLiteral("python3");
    int cancelGraceMs = 2000;
};

// Shared standalone-engine process setup used by builds and metadata probes.
QString standaloneDriverPath(const BuildOptions& options, const QString& repoRoot);
QString standalonePythonProgram(const BuildOptions& options, const QString& repoRoot);
QStringList standalonePythonInvocation(const QString& scriptPath);

class BuildController : public QObject {
    Q_OBJECT

public:
    explicit BuildController(const QString& repoRoot,
                             const BuildOptions& options = {},
                             QObject* parent = nullptr);
    ~BuildController() override;

    void setOptions(const BuildOptions& options);
    BuildOptions options() const;

    bool isRunning() const;
    BuildPhase phase() const;
    BuildResult lastResult() const;
    QString logText() const;
    QString currentBuildDir() const;

    void start(const BuildProfile& profile,
               const QVector<BuildProfile>& existingProfiles = {});
    void cancel();
    void retryExport();
    bool saveLog(const QString& path, QString* error = nullptr) const;

Q_SIGNALS:
    void phaseChanged(p8vc::BuildPhase phase, const QString& label);
    void phaseProgress(const QString& detail);
    void progressText(const QString& text);
    void logLine(const QString& line);
    void started();
    void finished(const p8vc::BuildResult& result);
    void failed(const p8vc::BuildResult& result);
    void exportFailed(const p8vc::BuildResult& result);
    void canceled();
    void runningChanged(bool running);

private:
    void beginValidate();
    void beginStandalone();
    void finishPackaging();
    void beginEnvironment();
    void finishEnvironment(const EnvironmentReport& report);
    void beginConfigure();
    void beginPrepareCart();
    void beginBuildRuntime();
    void beginPackage();
    void beginExport();

    void runCommand(const QString& program,
                    const QStringList& arguments,
                    const QString& label,
                    std::function<void()> onSuccess);
    void handleProcessReadyRead();
    void handleProcessFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void handleProcessError(QProcess::ProcessError error);
    void processReadBuffer(bool flush);
    void handleOutputLine(const QString& rawLine);
    void destroyProcess();

    bool acquireLock(const QString& buildDir, QString* error);
    void releaseLock();

    void setPhase(BuildPhase phase);
    void appendLog(const QString& entry);
    void finishFailure(const QString& summary, const QString& rawError);
    void finishExportFailure(const QString& summary, const QString& rawError);
    void finishCanceled();
    void finishSuccess();

    QString summarizeFailure(BuildPhase phase, const QString& output, int exitCode, bool crashed) const;
    QString resolveRepoPath(const QString& path) const;

    QString m_repoRoot;
    BuildOptions m_options;
    bool m_running = false;
    BuildPhase m_phase = BuildPhase::Idle;
    BuildResult m_result;
    BuildProfile m_profile;
    bool m_hasProfile = false;
    QVector<BuildProfile> m_existingProfiles;

    QString m_log;
    QString m_buildDir;
    QString m_outputDir;

    QString m_lockPath;
    std::unique_ptr<QLockFile> m_lock;

    QProcess* m_process = nullptr;
    QTimer* m_killTimer = nullptr;
    QElapsedTimer m_jobTimer;
    QElapsedTimer m_processTimer;
    quint64 m_environmentGeneration = 0;
    bool m_cancelRequested = false;
    bool m_exportFailed = false;
    bool m_destroying = false;
    QByteArray m_readBuffer;
    QString m_currentOutput;
    QString m_currentProgram;
    QStringList m_currentArguments;
    QVector<PackagedArtifact> m_packagedArtifacts;
    std::function<void()> m_onProcessSuccess;
};

} // namespace p8vc

Q_DECLARE_METATYPE(p8vc::BuildPhase)
Q_DECLARE_METATYPE(p8vc::BuildResult)
