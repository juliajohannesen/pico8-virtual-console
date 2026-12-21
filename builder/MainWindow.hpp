#pragma once

#include <QElapsedTimer>
#include <QMainWindow>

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
class QTimer;

namespace p8vc {

struct BuilderArgs {
    QString repoRoot;
    QString cart = QStringLiteral("carts/starfall.p8");
    QString buildDir = QStringLiteral("build/rom");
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
    explicit MainWindow(const BuilderArgs& args, QWidget* parent = nullptr);
    ~MainWindow() override;

    BuildController* controller() const { return m_controller; }
    bool isRunning() const { return m_running; }

public slots:
    void startBuild();
    void cancelBuild();

private slots:
    void editAssets();
    void openFolder();
    void saveLog();
    void handleFinished(const p8vc::BuildResult& result);
    void handleRunningChanged(bool running);
    void handlePhaseChanged(p8vc::BuildPhase phase, const QString& label);
    void updateFolder();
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
    void promptOverwriteRetry();
    void finishBatch(int code);
    void closeEvent(QCloseEvent* event) override;

    QString m_repoRoot;
    QString m_outputDirOverride;
    QString m_screenshotPath;
    bool m_batch = false;
    bool m_running = false;
    bool m_closing = false;
    bool m_titleManuallyEdited = false;
    bool m_vcCandidate = false;
    bool m_exportFailed = false;
    QString m_pendingExportSummary;

    QString m_customIcon;
    QString m_menuIconsDir;
    QString m_menuAudioDir;

    BuildController* m_controller = nullptr;
    QTimer* m_timer = nullptr;
    QElapsedTimer m_clock;

    QGroupBox* m_filesGroup = nullptr;
    QGroupBox* m_gameGroup = nullptr;
    QGroupBox* m_packageGroup = nullptr;
    QLineEdit* m_cartEdit = nullptr;
    QLineEdit* m_buildDirEdit = nullptr;
    QLineEdit* m_titleEdit = nullptr;
    QLineEdit* m_publisherEdit = nullptr;
    QLineEdit* m_internalEdit = nullptr;
    QLineEdit* m_productEdit = nullptr;
    QLineEdit* m_uniqueEdit = nullptr;
    QCheckBox* m_ciaCheck = nullptr;
    QCheckBox* m_homebrewCheck = nullptr;
    QPushButton* m_customAssetsButton = nullptr;
    QPushButton* m_openFolderButton = nullptr;
    QPushButton* m_buildButton = nullptr;
    QPushButton* m_cancelButton = nullptr;
    QPlainTextEdit* m_logEdit = nullptr;
    QProgressBar* m_progressBar = nullptr;
    QLabel* m_elapsedLabel = nullptr;

    QAction* m_openCartAction = nullptr;
    QAction* m_openFolderAction = nullptr;
    QAction* m_exitAction = nullptr;
    QAction* m_buildAction = nullptr;
    QAction* m_cancelAction = nullptr;
    QAction* m_saveLogAction = nullptr;
    QAction* m_clearLogAction = nullptr;
};

} // namespace p8vc
