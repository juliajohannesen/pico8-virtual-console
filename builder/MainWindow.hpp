#pragma once

#include <QElapsedTimer>
#include <QMainWindow>

#include <functional>
#include <memory>

#include "BuildController.hpp"
#include "BuildProfile.hpp"

class QAction;
class QCheckBox;
class QCloseEvent;
class QGroupBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QTemporaryDir;
class QTimer;

namespace p8vc {

struct BuilderArgs {
    QString repoRoot;
    QString cart = QStringLiteral("carts/starfall.p8");
    QString buildDir;
    QString format = QStringLiteral("cia");
    QString outputDir;
    QString screenshotPath;
    bool vcBanner = false;
    bool batch = false;
    BuildOptions buildOptions;
};

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    using SaveFilePrompt = std::function<QString(const QString& title,
                                                 const QString& suggestedPath,
                                                 const QString& fileFilter)>;
    using ReplacePrompt = std::function<bool(const QString& path)>;
    using MessageReporter = std::function<void(const QString& title, const QString& text)>;

    explicit MainWindow(const BuilderArgs& args, QWidget* parent = nullptr);
    ~MainWindow() override;

    BuildController* controller() const { return m_controller; }
    bool isRunning() const { return m_running; }
    void setSaveFilePrompt(SaveFilePrompt prompt);
    void setReplacePrompt(ReplacePrompt prompt);
    void setMessageReporter(MessageReporter reporter);

public slots:
    void startBuild();
    void cancelBuild();

private slots:
    void editAssets();
    void saveLog();
    void saveAs();
    void handleFinished(const p8vc::BuildResult& result);
    void handleRunningChanged(bool running);
    void handlePhaseChanged(p8vc::BuildPhase phase, const QString& label);
    void updateSaveActions();
    void updateElapsed();

private:
    void setupUi(const BuilderArgs& args);
    void setupMenus(QPushButton* browseCartButton);
    void connectController();
    void writeLog(const QString& line);
    void setRunning(bool running);
    bool buildProfileFromForm(BuildProfile* profile, QString* error) const;
    QString resolvePath(const QString& text) const;
    static QString suggestedTitle(const QString& cartPath);
    void finishLocal(const QString& message, int code);
    void finishBatch(int code);
    void closeEvent(QCloseEvent* event) override;

    bool usesTemporaryBuildDir() const;
    void resetTemporaryBuildDir();
    void saveBuiltPackages();
    bool writePackageFile(const QString& sourcePath, const QString& destination, QString* error);
    QString promptSaveFile(const QString& title, const QString& suggestedPath, const QString& filter);
    bool confirmReplace(const QString& path);
    void reportSaveFailure(const QString& destination, const QString& error);
    QString lastSaveDir() const;
    void rememberSaveDir(const QString& filePath);

    QString m_repoRoot;
    QString m_buildDirOverride;
    QString m_outputDirOverride;
    QString m_screenshotPath;
    bool m_batch = false;
    bool m_running = false;
    bool m_closing = false;
    bool m_titleManuallyEdited = false;
    bool m_vcCandidate = false;

    QString m_customIcon;
    QString m_menuIconsDir;
    QString m_menuAudioDir;

    std::unique_ptr<QTemporaryDir> m_tempDir;
    QVector<ExportedArtifact> m_builtArtifacts;
    SaveFilePrompt m_saveFilePrompt;
    ReplacePrompt m_replacePrompt;
    MessageReporter m_messageReporter;

    BuildController* m_controller = nullptr;
    QTimer* m_timer = nullptr;
    QElapsedTimer m_clock;

    QGroupBox* m_filesGroup = nullptr;
    QGroupBox* m_gameGroup = nullptr;
    QGroupBox* m_packageGroup = nullptr;
    QLineEdit* m_cartEdit = nullptr;
    QLineEdit* m_titleEdit = nullptr;
    QLineEdit* m_publisherEdit = nullptr;
    QLineEdit* m_internalEdit = nullptr;
    QLineEdit* m_productEdit = nullptr;
    QLineEdit* m_uniqueEdit = nullptr;
    QCheckBox* m_ciaCheck = nullptr;
    QCheckBox* m_homebrewCheck = nullptr;
    QPushButton* m_customAssetsButton = nullptr;
    QPushButton* m_saveAsButton = nullptr;
    QPushButton* m_buildButton = nullptr;
    QPushButton* m_cancelButton = nullptr;
    QPlainTextEdit* m_logEdit = nullptr;
    QProgressBar* m_progressBar = nullptr;
    QLabel* m_elapsedLabel = nullptr;

    QAction* m_openCartAction = nullptr;
    QAction* m_saveAsAction = nullptr;
    QAction* m_exitAction = nullptr;
    QAction* m_buildAction = nullptr;
    QAction* m_cancelAction = nullptr;
    QAction* m_saveLogAction = nullptr;
    QAction* m_clearLogAction = nullptr;
};

} // namespace p8vc
