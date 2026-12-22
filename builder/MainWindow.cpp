#include "MainWindow.hpp"

#include <QAction>
#include <QCheckBox>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProcessEnvironment>
#include <QProgressBar>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollBar>
#include <QSettings>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStyle>
#include <QTemporaryDir>
#include <QTextStream>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>

#include <cstdio>
#include <functional>
#include <memory>

#if defined(Q_OS_UNIX)
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace p8vc {
namespace {

constexpr int kProgressMaximum = 7;
// Used until, or if, the cartridge does not provide generated values.
const QString kDefaultProductCode = QStringLiteral("P8VG");
const QString kDefaultUniqueId = QStringLiteral("0xF8C73");

#if defined(Q_OS_UNIX)
mode_t defaultFileMode()
{
    const mode_t mask = ::umask(0);
    ::umask(mask);
    return static_cast<mode_t>(0666) & ~mask;
}
#endif

QString expandUser(const QString& text)
{
    const QString trimmed = text.trimmed();
    if (trimmed == QLatin1String("~")) {
        return QDir::homePath();
    }
    if (trimmed.startsWith(QLatin1String("~/"))) {
        return QDir::homePath() + trimmed.mid(1);
    }
    return trimmed;
}

QString resolveRepoPath(const QString& repoRoot, const QString& text)
{
    const QString expanded = expandUser(text);
    if (expanded.isEmpty()) {
        return QDir::cleanPath(repoRoot);
    }
    if (QDir::isAbsolutePath(expanded)) {
        return QDir::cleanPath(expanded);
    }
    return QDir::cleanPath(QDir(repoRoot).absoluteFilePath(expanded));
}

QString captionWithoutMnemonic(QString caption)
{
    caption.remove(QLatin1Char('&'));
    return caption;
}

struct PathRow {
    QLineEdit* edit = nullptr;
    QPushButton* button = nullptr;
};

using OpenFilePicker = std::function<QString(const QString& title,
                                                 const QString& start,
                                                 const QString& filter)>;
using ChosenCallback = std::function<void(const QString&)>;

PathRow addPathRow(QGridLayout* grid,
                   const QString& caption,
                   const QString& value,
                   const QString& fileFilter,
                   QWidget* parent,
                   const QString& repoRoot,
                   const QString& editName,
                   const QString& buttonName,
                   const OpenFilePicker& picker = {},
                   const ChosenCallback& onChosen = {})
{
    const int row = grid->rowCount();
    auto* label = new QLabel(caption + QLatin1Char(':'), parent);
    auto* edit = new QLineEdit(value, parent);
    edit->setObjectName(editName);
    label->setBuddy(edit);
    auto* button = new QPushButton(QStringLiteral("Browse..."), parent);
    button->setObjectName(buttonName);
    button->setAccessibleName(QStringLiteral("Browse for ") + captionWithoutMnemonic(caption));

    QObject::connect(button, &QPushButton::clicked, parent,
                     [edit, parent, repoRoot, caption, fileFilter, picker, onChosen]() {
        const QString start = resolveRepoPath(repoRoot, edit->text());
        QString chosen;
        if (!fileFilter.isEmpty()) {
            if (picker) {
                chosen = picker(captionWithoutMnemonic(caption), start, fileFilter);
            } else {
                chosen = QFileDialog::getOpenFileName(parent, captionWithoutMnemonic(caption), start, fileFilter);
            }
        } else {
            chosen = QFileDialog::getExistingDirectory(parent, QStringLiteral("Select folder"), start);
        }
        if (!chosen.isEmpty()) {
            if (onChosen) {
                onChosen(chosen);
            }
            edit->setText(chosen);
        }
    });

    grid->addWidget(label, row, 0);
    grid->addWidget(edit, row, 1);
    grid->addWidget(button, row, 2);
    grid->setColumnStretch(1, 1);
    return PathRow{edit, button};
}

int progressForPhase(BuildPhase phase)
{
    switch (phase) {
    case BuildPhase::Idle:
    case BuildPhase::Validate:
        return 0;
    case BuildPhase::Environment:
        return 1;
    case BuildPhase::Configure:
        return 2;
    case BuildPhase::PrepareCart:
        return 3;
    case BuildPhase::BuildRuntime:
        return 4;
    case BuildPhase::Package:
        return 5;
    case BuildPhase::Export:
        return 6;
    case BuildPhase::Complete:
        return kProgressMaximum;
    case BuildPhase::Failed:
    case BuildPhase::Canceled:
        return -1;
    }
    return -1;
}

} // namespace

MainWindow::MainWindow(const BuilderArgs& args, QWidget* parent)
    : QMainWindow(parent)
    , m_repoRoot(QDir::cleanPath(QDir(args.repoRoot.trimmed().isEmpty()
                                           ? QDir::currentPath()
                                           : args.repoRoot)
                                     .absolutePath()))
    , m_buildDirOverride(args.buildDir.trimmed())
    , m_outputDirOverride(args.outputDir)
    , m_screenshotPath(args.screenshotPath)
    , m_batch(args.batch)
    , m_vcCandidate(args.vcBanner)
    , m_controller(new BuildController(m_repoRoot, args.buildOptions, this))
{
    if (QCoreApplication::organizationName().isEmpty()) {
        QCoreApplication::setOrganizationName(QStringLiteral("P8VC"));
    }
    if (QCoreApplication::applicationName().isEmpty()) {
        QCoreApplication::setApplicationName(QStringLiteral("p8vc-builder"));
    }

    setWindowTitle(QStringLiteral("P8VC Builder - Nintendo 3DS"));
    resize(680, 515);

    setupUi(args);
    connectController();

    m_timer = new QTimer(this);
    m_timer->setInterval(500);
    connect(m_timer, &QTimer::timeout, this, &MainWindow::updateElapsed);

    m_iconTempDir = std::make_unique<QTemporaryDir>(
        QDir(QDir::tempPath()).filePath(QStringLiteral("p8vc-icons-XXXXXX")));

    m_cartInfoDebounce = new QTimer(this);
    m_cartInfoDebounce->setSingleShot(true);
    connect(m_cartInfoDebounce, &QTimer::timeout, this, [this]() {
        if (!m_cartInfoPendingPath.isEmpty()) {
            startCartInfoProcess(m_cartInfoPendingPath);
        }
    });

    m_cartInfoBuildTimer = new QTimer(this);
    m_cartInfoBuildTimer->setSingleShot(true);
    connect(m_cartInfoBuildTimer, &QTimer::timeout, this, [this]() {
        if (!m_buildPendingCartInfo) {
            return;
        }
        m_cartInfoDebounce->stop();
        const QString path = m_cartInfoPendingPath.isEmpty() ? resolvePath(m_cartEdit->text())
                                                             : m_cartInfoPendingPath;
        cancelCartInfoProcess();
        applyCartInfoFallback(path, QStringLiteral("timed out reading cartridge metadata"), true);
    });

    writeLog(QStringLiteral("Project: %1").arg(m_repoRoot));
    if (m_controller->options().standalone) {
        writeLog(QStringLiteral("Build engine: standalone (prebuilt runtime; no Meson or Toolbx required)"));
    } else {
        writeLog(QStringLiteral("Build engine: maintainer Meson/Toolbx pipeline"));
        for (const QString& program : { QStringLiteral("meson"), QStringLiteral("ninja"), QStringLiteral("toolbox") }) {
            const QString path = QStandardPaths::findExecutable(program);
            writeLog(QStringLiteral("%1: %2").arg(program, path.isEmpty()
                                                               ? QStringLiteral("not found in PATH")
                                                               : path));
        }
    }

    setRunning(false);
    m_cartEdit->setFocus();

    scheduleCartInfo(m_cartEdit->text(), 0);
}

MainWindow::~MainWindow()
{
    ++m_cartInfoGeneration;
    if (m_cartInfoDebounce) {
        m_cartInfoDebounce->stop();
    }
    if (m_cartInfoBuildTimer) {
        m_cartInfoBuildTimer->stop();
    }
    if (m_cartInfoProcess) {
        QProcess* process = m_cartInfoProcess;
        m_cartInfoProcess = nullptr;
        process->disconnect(this);
        if (process->state() != QProcess::NotRunning) {
            process->kill();
            process->waitForFinished(1000);
        }
        delete process;
    }
    if (!m_cartInfoActiveIconPath.isEmpty()) {
        QFile::remove(m_cartInfoActiveIconPath);
        m_cartInfoActiveIconPath.clear();
    }
}

void MainWindow::setupUi(const BuilderArgs& args)
{
    auto* central = new QWidget(this);
    setCentralWidget(central);
    auto* layout = new QVBoxLayout(central);

    m_filesGroup = new QGroupBox(QStringLiteral("Files"), central);
    m_filesGroup->setObjectName(QStringLiteral("filesGroup"));
    auto* paths = new QGridLayout(m_filesGroup);
    const PathRow cartRow = addPathRow(
        paths, QStringLiteral("&Cartridge"), args.cart,
        QStringLiteral("PICO-8 cartridges (*.p8 *.p8.png *.png)"), this,
        m_repoRoot, QStringLiteral("cartEdit"), QStringLiteral("browseCartButton"),
        [this](const QString& title, const QString& start, const QString& filter) {
            return promptOpenFile(title, start, filter);
        },
        [this](const QString& chosen) {
            const QString oldPath = QDir::cleanPath(resolvePath(m_cartEdit->text()));
            const QString newPath = QDir::cleanPath(resolvePath(chosen));
            bool same = oldPath == newPath;
#if defined(Q_OS_WIN)
            if (!same) {
                same = oldPath.compare(newPath, Qt::CaseInsensitive) == 0;
            }
#endif
            if (same) {
                m_immediateCartInfo = false;
                return;
            }
            // Picking a different cartridge with Browse starts a new game:
            // old hand-edited values belong to the previous cart, so reset the
            // manual-edit flags and icon, then let autofill refill everything.
            // Typing in the path box deliberately leaves these flags alone.
            m_titleManuallyEdited = false;
            m_developerManuallyEdited = false;
            m_internalManuallyEdited = false;
            m_productManuallyEdited = false;
            m_uniqueManuallyEdited = false;
            m_customIcon.clear();
            m_cartIcon = QImage();
            m_applyingFields = true;
            m_titleEdit->setText(suggestedTitle(chosen));
            m_publisherEdit->setText(QStringLiteral("P8VC"));
            m_internalEdit->setText(QStringLiteral("P8VCGame"));
            m_productEdit->setText(kDefaultProductCode);
            m_uniqueEdit->setText(kDefaultUniqueId);
            m_applyingFields = false;
            updateIconPreview();
            m_immediateCartInfo = true;
        });
    m_cartEdit = cartRow.edit;
    layout->addWidget(m_filesGroup);

    auto* groups = new QHBoxLayout();

    m_gameGroup = new QGroupBox(QStringLiteral("Game information"), central);
    m_gameGroup->setObjectName(QStringLiteral("gameGroup"));
    auto* info = new QFormLayout(m_gameGroup);
    m_titleEdit = new QLineEdit(suggestedTitle(args.cart), m_gameGroup);
    m_titleEdit->setObjectName(QStringLiteral("titleEdit"));
    m_publisherEdit = new QLineEdit(QStringLiteral("P8VC"), m_gameGroup);
    m_publisherEdit->setObjectName(QStringLiteral("publisherEdit"));
    m_internalEdit = new QLineEdit(QStringLiteral("P8VCGame"), m_gameGroup);
    m_internalEdit->setObjectName(QStringLiteral("internalTitleEdit"));
    info->addRow(QStringLiteral("&Title:"), m_titleEdit);
    info->addRow(QStringLiteral("&Developer:"), m_publisherEdit);
    info->addRow(QStringLiteral("&Internal title:"), m_internalEdit);

    auto* iconRow = new QWidget(m_gameGroup);
    auto* iconLayout = new QHBoxLayout(iconRow);
    iconLayout->setContentsMargins(0, 0, 0, 0);
    iconLayout->setSpacing(6);
    m_iconPreview = new QLabel(iconRow);
    m_iconPreview->setObjectName(QStringLiteral("iconPreview"));
    m_iconPreview->setAlignment(Qt::AlignCenter);
    m_iconPreview->setFrameStyle(QFrame::Panel | QFrame::Sunken);
    // Leave room for the frame so the whole 48x48 icon stays visible.
    m_iconPreview->setFixedSize(48 + 2 * m_iconPreview->frameWidth(), 48 + 2 * m_iconPreview->frameWidth());
    m_iconStatus = new QLabel(iconRow);
    m_iconStatus->setObjectName(QStringLiteral("iconStatus"));
    // Reserve the width so the groups do not shift between cartridges.
    m_iconStatus->setMinimumWidth(m_iconStatus->fontMetrics().horizontalAdvance(QStringLiteral("From gameplay")));
    m_iconChangeButton = new QPushButton(QStringLiteral("Change..."), iconRow);
    m_iconChangeButton->setObjectName(QStringLiteral("iconChangeButton"));
    m_iconResetButton = new QPushButton(QStringLiteral("Reset"), iconRow);
    m_iconResetButton->setObjectName(QStringLiteral("iconResetButton"));
    m_iconResetButton->setEnabled(false);
    iconLayout->addWidget(m_iconPreview);
    iconLayout->addWidget(m_iconChangeButton);
    iconLayout->addWidget(m_iconResetButton);
    iconLayout->addWidget(m_iconStatus);
    iconLayout->addStretch();
    info->addRow(QStringLiteral("&Icon:"), iconRow);
    groups->addWidget(m_gameGroup, 6);

    m_packageGroup = new QGroupBox(QStringLiteral("Package"), central);
    m_packageGroup->setObjectName(QStringLiteral("packageGroup"));
    auto* package = new QFormLayout(m_packageGroup);
    auto* formats = new QHBoxLayout();
    m_ciaCheck = new QCheckBox(QStringLiteral("CI&A"), m_packageGroup);
    m_ciaCheck->setObjectName(QStringLiteral("ciaCheck"));
    m_homebrewCheck = new QCheckBox(QStringLiteral("&3DSX"), m_packageGroup);
    m_homebrewCheck->setObjectName(QStringLiteral("homebrewCheck"));
    m_ciaCheck->setChecked(args.format != QLatin1String("3dsx"));
    m_homebrewCheck->setChecked(args.format != QLatin1String("cia"));
    formats->addWidget(m_ciaCheck);
    formats->addWidget(m_homebrewCheck);
    package->addRow(QStringLiteral("Format:"), formats);
    m_productEdit = new QLineEdit(kDefaultProductCode, m_packageGroup);
    m_productEdit->setObjectName(QStringLiteral("productCodeEdit"));
    m_productEdit->setToolTip(QStringLiteral("Four letters or digits, generated from the cartridge name. The build adds CTR-H- automatically."));
    m_uniqueEdit = new QLineEdit(kDefaultUniqueId, m_packageGroup);
    m_uniqueEdit->setObjectName(QStringLiteral("uniqueIdEdit"));
    m_uniqueEdit->setToolTip(QStringLiteral("Generated from the cartridge name and author. "
                                          "Installing a CIA with the same ID replaces the installed title."));
    package->addRow(QStringLiteral("Product c&ode:"), m_productEdit);
    package->addRow(QStringLiteral("&Unique ID:"), m_uniqueEdit);
    groups->addWidget(m_packageGroup, 5);
    layout->addLayout(groups);

    auto* buttons = new QHBoxLayout();
    m_customAssetsButton = new QPushButton(QStringLiteral("Custom ass&ets..."), central);
    m_customAssetsButton->setObjectName(QStringLiteral("customAssetsButton"));
    buttons->addWidget(m_customAssetsButton);
    buttons->addStretch();
    m_saveAsButton = new QPushButton(
        style()->standardIcon(QStyle::SP_DialogSaveButton), QStringLiteral("Save as..."), central);
    m_saveAsButton->setObjectName(QStringLiteral("saveAsButton"));
    buttons->addWidget(m_saveAsButton);
    m_buildButton = new QPushButton(QStringLiteral("Build (F5)"), central);
    m_buildButton->setObjectName(QStringLiteral("buildButton"));
    buttons->addWidget(m_buildButton);
    m_cancelButton = new QPushButton(QStringLiteral("Cancel"), central);
    m_cancelButton->setObjectName(QStringLiteral("cancelButton"));
    buttons->addWidget(m_cancelButton);
    layout->addLayout(buttons);

    auto* logGroup = new QGroupBox(QStringLiteral("Build log"), central);
    logGroup->setObjectName(QStringLiteral("logGroup"));
    auto* logLayout = new QVBoxLayout(logGroup);
    m_logEdit = new QPlainTextEdit(logGroup);
    m_logEdit->setObjectName(QStringLiteral("logEdit"));
    m_logEdit->setReadOnly(true);
    m_logEdit->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_logEdit->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_logEdit->setMaximumBlockCount(10000);
    logLayout->addWidget(m_logEdit);
    layout->addWidget(logGroup, 1);

    m_progressBar = new QProgressBar(central);
    m_progressBar->setObjectName(QStringLiteral("progressBar"));
    m_progressBar->setRange(0, kProgressMaximum);
    m_progressBar->setValue(0);
    layout->addWidget(m_progressBar);

    m_elapsedLabel = new QLabel(QStringLiteral("Elapsed  00:00"), this);
    m_elapsedLabel->setObjectName(QStringLiteral("elapsedLabel"));
    statusBar()->addPermanentWidget(m_elapsedLabel);
    statusBar()->showMessage(QStringLiteral("Ready"));

    setupMenus(cartRow.button);

    connect(m_customAssetsButton, &QPushButton::clicked, this, &MainWindow::editAssets);
    connect(m_iconChangeButton, &QPushButton::clicked, this, &MainWindow::changeIcon);
    connect(m_iconResetButton, &QPushButton::clicked, this, &MainWindow::resetIcon);
    connect(m_saveAsButton, &QPushButton::clicked, this, &MainWindow::saveAs);
    connect(m_buildButton, &QPushButton::clicked, this, &MainWindow::startBuild);
    connect(m_cancelButton, &QPushButton::clicked, this, &MainWindow::cancelBuild);

    connect(m_cartEdit, &QLineEdit::textChanged, this, [this](const QString& text) {
        if (!m_titleManuallyEdited) {
            m_applyingFields = true;
            m_titleEdit->setText(suggestedTitle(text));
            m_applyingFields = false;
        }
        const bool immediate = m_immediateCartInfo;
        m_immediateCartInfo = false;
        scheduleCartInfo(text, immediate ? 0 : 250);
    });
    connect(m_titleEdit, &QLineEdit::textChanged, this, [this](const QString&) {
        if (!m_applyingFields) {
            m_titleManuallyEdited = true;
        }
    });
    connect(m_publisherEdit, &QLineEdit::textChanged, this, [this](const QString&) {
        if (!m_applyingFields) {
            m_developerManuallyEdited = true;
        }
    });
    connect(m_internalEdit, &QLineEdit::textChanged, this, [this](const QString&) {
        if (!m_applyingFields) {
            m_internalManuallyEdited = true;
        }
    });
    connect(m_productEdit, &QLineEdit::textChanged, this, [this](const QString&) {
        if (!m_applyingFields) {
            m_productManuallyEdited = true;
        }
    });
    connect(m_uniqueEdit, &QLineEdit::textChanged, this, [this](const QString&) {
        if (!m_applyingFields) {
            m_uniqueManuallyEdited = true;
        }
    });
}

void MainWindow::setupMenus(QPushButton* browseCartButton)
{
    QMenu* fileMenu = menuBar()->addMenu(QStringLiteral("&File"));
    m_openCartAction = new QAction(QStringLiteral("&Open cartridge..."), this);
    m_openCartAction->setObjectName(QStringLiteral("openCartAction"));
    m_openCartAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+O")));
    connect(m_openCartAction, &QAction::triggered, browseCartButton, &QPushButton::click);
    fileMenu->addAction(m_openCartAction);
    m_saveAsAction = new QAction(QStringLiteral("Save &as..."), this);
    m_saveAsAction->setObjectName(QStringLiteral("saveAsAction"));
    m_saveAsAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+S")));
    connect(m_saveAsAction, &QAction::triggered, this, &MainWindow::saveAs);
    fileMenu->addAction(m_saveAsAction);
    fileMenu->addSeparator();
    m_exitAction = new QAction(QStringLiteral("E&xit"), this);
    m_exitAction->setObjectName(QStringLiteral("exitAction"));
    m_exitAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+Q")));
    connect(m_exitAction, &QAction::triggered, this, &QWidget::close);
    fileMenu->addAction(m_exitAction);

    QMenu* buildMenu = menuBar()->addMenu(QStringLiteral("&Build"));
    m_buildAction = new QAction(QStringLiteral("&Build"), this);
    m_buildAction->setObjectName(QStringLiteral("buildAction"));
    m_buildAction->setShortcut(QKeySequence(Qt::Key_F5));
    connect(m_buildAction, &QAction::triggered, this, &MainWindow::startBuild);
    buildMenu->addAction(m_buildAction);
    m_cancelAction = new QAction(QStringLiteral("&Cancel"), this);
    m_cancelAction->setObjectName(QStringLiteral("cancelAction"));
    m_cancelAction->setShortcut(QKeySequence(Qt::Key_Escape));
    connect(m_cancelAction, &QAction::triggered, this, &MainWindow::cancelBuild);
    buildMenu->addAction(m_cancelAction);

    QMenu* logMenu = menuBar()->addMenu(QStringLiteral("&Log"));
    m_saveLogAction = new QAction(QStringLiteral("&Save log..."), this);
    m_saveLogAction->setObjectName(QStringLiteral("saveLogAction"));
    m_saveLogAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+S")));
    connect(m_saveLogAction, &QAction::triggered, this, &MainWindow::saveLog);
    logMenu->addAction(m_saveLogAction);
    m_clearLogAction = new QAction(QStringLiteral("&Clear"), this);
    m_clearLogAction->setObjectName(QStringLiteral("clearLogAction"));
    m_clearLogAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+L")));
    connect(m_clearLogAction, &QAction::triggered, m_logEdit, &QPlainTextEdit::clear);
    logMenu->addAction(m_clearLogAction);
}

void MainWindow::connectController()
{
    connect(m_controller, &BuildController::logLine, this, &MainWindow::writeLog);
    connect(m_controller, &BuildController::runningChanged, this, &MainWindow::handleRunningChanged);
    connect(m_controller, &BuildController::phaseChanged, this, &MainWindow::handlePhaseChanged);
    connect(m_controller, &BuildController::finished, this, &MainWindow::handleFinished);
}

void MainWindow::writeLog(const QString& line)
{
    QScrollBar* scroll = m_logEdit->verticalScrollBar();
    const bool follow = scroll->value() == scroll->maximum();
    m_logEdit->appendPlainText(line);
    if (follow) {
        scroll->setValue(scroll->maximum());
    }
    if (m_batch) {
        const QByteArray bytes = line.toUtf8();
        std::fwrite(bytes.constData(), 1, static_cast<size_t>(bytes.size()), stdout);
        std::fputc('\n', stdout);
        std::fflush(stdout);
    }
}

void MainWindow::setRunning(bool running)
{
    m_running = running;
    m_filesGroup->setEnabled(!running);
    m_gameGroup->setEnabled(!running);
    m_packageGroup->setEnabled(!running);
    m_customAssetsButton->setEnabled(!running);
    m_openCartAction->setEnabled(!running);
    m_buildButton->setEnabled(!running);
    m_buildAction->setEnabled(!running);
    m_cancelButton->setEnabled(running);
    m_cancelAction->setEnabled(running);
    updateSaveActions();
    updateIconButtons();
}

void MainWindow::handleRunningChanged(bool running)
{
    setRunning(running);
}

void MainWindow::updateSaveActions()
{
    const bool available = !m_running && !m_builtArtifacts.isEmpty();
    if (m_saveAsButton) {
        m_saveAsButton->setEnabled(available);
    }
    if (m_saveAsAction) {
        m_saveAsAction->setEnabled(available);
    }
}

bool MainWindow::usesTemporaryBuildDir() const
{
    return m_buildDirOverride.trimmed().isEmpty();
}

void MainWindow::resetTemporaryBuildDir()
{
    m_tempDir.reset();
}

void MainWindow::setSaveFilePrompt(SaveFilePrompt prompt)
{
    m_saveFilePrompt = std::move(prompt);
}

void MainWindow::setReplacePrompt(ReplacePrompt prompt)
{
    m_replacePrompt = std::move(prompt);
}

void MainWindow::setMessageReporter(MessageReporter reporter)
{
    m_messageReporter = std::move(reporter);
}

void MainWindow::setOpenFilePrompt(OpenFilePrompt prompt)
{
    m_openFilePrompt = std::move(prompt);
}

QString MainWindow::promptOpenFile(const QString& title,
                                   const QString& suggestedPath,
                                   const QString& filter)
{
    if (m_openFilePrompt) {
        return m_openFilePrompt(title, suggestedPath, filter);
    }
    return QFileDialog::getOpenFileName(this, title, suggestedPath, filter);
}

bool MainWindow::waitForCartInfo(int timeoutMs)
{
    if (!m_cartInfoLoading && (!m_cartInfoDebounce || !m_cartInfoDebounce->isActive())) {
        QCoreApplication::processEvents();
        return true;
    }
    QElapsedTimer timer;
    timer.start();
    while (m_cartInfoLoading && timer.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        if (!m_cartInfoLoading) {
            break;
        }
        QThread::msleep(5);
    }
    if (m_cartInfoLoading) {
        if (m_cartInfoDebounce) {
            m_cartInfoDebounce->stop();
        }
        cancelCartInfoProcess();
        applyCartInfoFallback(resolvePath(m_cartEdit->text()),
                              QStringLiteral("timed out reading cartridge metadata"), true);
    }
    QCoreApplication::processEvents();
    return !m_cartInfoLoading;
}

QString MainWindow::promptSaveFile(const QString& title,
                                   const QString& suggestedPath,
                                   const QString& filter)
{
    if (m_saveFilePrompt) {
        return m_saveFilePrompt(title, suggestedPath, filter);
    }
    return QFileDialog::getSaveFileName(this, title, suggestedPath, filter);
}

QString MainWindow::lastSaveDir() const
{
    QSettings settings;
    QString dir = settings.value(QStringLiteral("lastSaveFolder")).toString().trimmed();
    if (dir.isEmpty() || !QDir(dir).exists()) {
        dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
        if (dir.isEmpty()) {
            dir = QDir::homePath();
        }
    }
    return dir;
}

void MainWindow::rememberSaveDir(const QString& filePath)
{
    const QString dir = QFileInfo(filePath).absolutePath();
    if (dir.isEmpty()) {
        return;
    }
    QSettings settings;
    settings.setValue(QStringLiteral("lastSaveFolder"), dir);
    settings.sync();
}

bool MainWindow::writePackageFile(const QString& sourcePath,
                                  const QString& destination,
                                  QString* error)
{
    QFile source(sourcePath);
    if (!source.open(QIODevice::ReadOnly)) {
        if (error) {
            *error = QStringLiteral("Could not open package %1: %2")
                         .arg(sourcePath, source.errorString());
        }
        return false;
    }

    QSaveFile output(destination);
    if (!output.open(QIODevice::WriteOnly)) {
        if (error) {
            *error = QStringLiteral("Could not open %1 for writing: %2")
                         .arg(destination, output.errorString());
        }
        return false;
    }
#if defined(Q_OS_UNIX)
    const int fd = static_cast<int>(output.handle());
    if (fd >= 0) {
        ::fchmod(fd, defaultFileMode());
    }
#endif
    while (!source.atEnd()) {
        const QByteArray chunk = source.read(1024 * 1024);
        if (chunk.isEmpty() && source.error() != QFileDevice::NoError) {
            if (error) {
                *error = QStringLiteral("Could not read package %1: %2")
                             .arg(sourcePath, source.errorString());
            }
            output.cancelWriting();
            return false;
        }
        if (output.write(chunk) != chunk.size()) {
            const QString message = output.errorString();
            output.cancelWriting();
            if (error) {
                *error = QStringLiteral("Could not write %1: %2").arg(destination, message);
            }
            return false;
        }
    }
    if (source.error() != QFileDevice::NoError) {
        if (error) {
            *error = QStringLiteral("Could not read package %1: %2")
                         .arg(sourcePath, source.errorString());
        }
        output.cancelWriting();
        return false;
    }
    if (!output.commit()) {
        if (error) {
            *error = QStringLiteral("Could not save %1: %2")
                         .arg(destination, output.errorString());
        }
        return false;
    }
    return true;
}

void MainWindow::saveLog()
{
    if (m_batch || !m_screenshotPath.isEmpty() || m_closing) {
        return;
    }
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Save build log"),
                                                      QStringLiteral("build.log"),
                                                      QStringLiteral("Log files (*.log)"));
    if (path.isEmpty()) {
        return;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QMessageBox::warning(this, QStringLiteral("Save build log"),
                             QStringLiteral("Could not open log file %1: %2").arg(path, file.errorString()));
        return;
    }
    const QByteArray data = (m_logEdit->toPlainText() + QLatin1Char('\n')).toUtf8();
    if (file.write(data) != data.size()) {
        const QString error = file.errorString();
        file.cancelWriting();
        QMessageBox::warning(this, QStringLiteral("Save build log"),
                             QStringLiteral("Could not write log file %1: %2").arg(path, error));
        return;
    }
    if (!file.commit()) {
        QMessageBox::warning(this, QStringLiteral("Save build log"),
                             QStringLiteral("Could not save log file %1: %2").arg(path, file.errorString()));
    }
}

void MainWindow::editAssets()
{
    if (m_running) {
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Custom assets"));
    dialog.setMinimumWidth(545);
    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(QStringLiteral("Leave a field blank to use the default."), &dialog));
    auto* paths = new QGridLayout();
    const PathRow iconRow = addPathRow(paths, QStringLiteral("CIA &icon"), m_customIcon,
                                       QStringLiteral("PNG images (*.png)"), &dialog, m_repoRoot,
                                       QStringLiteral("assetIconEdit"),
                                       QStringLiteral("assetIconBrowseButton"));
    const PathRow menuIconsRow = addPathRow(paths, QStringLiteral("&Menu icons folder"), m_menuIconsDir,
                                            QString(), &dialog, m_repoRoot,
                                            QStringLiteral("assetMenuIconsEdit"),
                                            QStringLiteral("assetMenuIconsBrowseButton"));
    const PathRow menuAudioRow = addPathRow(paths, QStringLiteral("Menu &audio folder"), m_menuAudioDir,
                                            QString(), &dialog, m_repoRoot,
                                            QStringLiteral("assetMenuAudioEdit"),
                                            QStringLiteral("assetMenuAudioBrowseButton"));
    layout->addLayout(paths);
    auto* banner = new QCheckBox(
        QStringLiteral("&Virtual Console banner with cart credit (experimental)"), &dialog);
    banner->setObjectName(QStringLiteral("vcBannerCheck"));
    banner->setChecked(m_vcCandidate);
    layout->addWidget(banner);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    if (dialog.exec() == QDialog::Accepted) {
        const QString newIcon = iconRow.edit->text().trimmed();
        m_customIcon = newIcon;
        m_menuIconsDir = menuIconsRow.edit->text().trimmed();
        m_menuAudioDir = menuAudioRow.edit->text().trimmed();
        m_vcCandidate = banner->isChecked();
        updateIconPreview();
    }
}

void MainWindow::changeIcon()
{
    if (m_running) {
        return;
    }
    const QString start = m_customIcon.trimmed().isEmpty()
        ? resolvePath(m_cartEdit->text())
        : resolvePath(m_customIcon);
    const QString chosen = promptOpenFile(QStringLiteral("Choose custom icon"), start,
                                          QStringLiteral("PNG images (*.png)"));
    if (chosen.trimmed().isEmpty()) {
        return;
    }
    m_customIcon = chosen.trimmed();
    updateIconPreview();
}

void MainWindow::resetIcon()
{
    if (m_running || m_customIcon.trimmed().isEmpty()) {
        return;
    }
    m_customIcon.clear();
    updateIconPreview();
}

void MainWindow::updateIconButtons()
{
    if (m_iconResetButton) {
        m_iconResetButton->setEnabled(!m_running && !m_customIcon.trimmed().isEmpty());
    }
    if (m_iconChangeButton) {
        m_iconChangeButton->setEnabled(!m_running);
    }
}

void MainWindow::updateIconPreview()
{
    QImage image = m_cartIcon;
    QString status;
    if (!m_customIcon.trimmed().isEmpty()) {
        image = QImage(resolvePath(m_customIcon));
        if (image.isNull()) {
            status = QStringLiteral("Invalid image");
        } else {
            image = image.scaled(48, 48, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        }
    } else if (image.isNull()) {
        // Carts without a label get their icon from a screen captured at build time.
        status = QStringLiteral("From gameplay");
    }
    m_iconPreview->setPixmap(QPixmap::fromImage(image));
    m_iconStatus->setText(status);
    updateIconButtons();
}

QString MainWindow::resolveCartInfoScript() const
{
    const QString driver = standaloneDriverPath(m_controller->options(), m_repoRoot);
    return QFileInfo(driver).absoluteDir().filePath(QStringLiteral("cart_info.py"));
}

void MainWindow::scheduleCartInfo(const QString& cartText, int delayMs)
{
    cancelCartInfoProcess();
    if (m_cartInfoDebounce) {
        m_cartInfoDebounce->stop();
    }
    m_cartInfoPendingPath.clear();

    const QString path = resolvePath(cartText);
    if (cartText.trimmed().isEmpty() || !QFileInfo(path).isFile()) {
        m_cartInfoLoading = false;
        if (m_cartInfoDisplayedPath != path) {
            m_cartIcon = QImage();
            m_cartInfoDisplayedPath.clear();
            updateIconPreview();
        } else {
            updateIconButtons();
        }
        return;
    }

    if (m_cartInfoDisplayedPath != path) {
        m_cartIcon = QImage();
        updateIconPreview();
    }
    m_cartInfoPendingPath = path;
    m_cartInfoLoading = true;
    if (delayMs <= 0) {
        startCartInfoProcess(path);
    } else if (m_cartInfoDebounce) {
        m_cartInfoDebounce->start(delayMs);
    }
}

void MainWindow::clearTempIconFile(const QString& path)
{
    if (!path.isEmpty()) {
        QFile::remove(path);
    }
}

void MainWindow::cancelCartInfoProcess()
{
    ++m_cartInfoGeneration;
    const QString oldIconPath = m_cartInfoActiveIconPath;
    m_cartInfoActiveIconPath.clear();
    if (m_cartInfoProcess) {
        QProcess* process = m_cartInfoProcess;
        m_cartInfoProcess = nullptr;
        process->disconnect(this);
        auto cleanedUp = std::make_shared<bool>(false);
        auto cleanup = [process, oldIconPath, cleanedUp]() {
            if (*cleanedUp) {
                return;
            }
            *cleanedUp = true;
            if (!oldIconPath.isEmpty()) {
                QFile::remove(oldIconPath);
            }
            process->deleteLater();
        };
        if (process->state() == QProcess::NotRunning) {
            cleanup();
        } else {
            connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                    process, [cleanup](int, QProcess::ExitStatus) { cleanup(); });
            connect(process, &QProcess::errorOccurred, process,
                    [cleanup](QProcess::ProcessError) { cleanup(); });
            process->kill();
        }
    }
    if (!oldIconPath.isEmpty()) {
        QFile::remove(oldIconPath);
    }
}

void MainWindow::startCartInfoProcess(const QString& cartPath)
{
    if (m_cartInfoProcess) {
        cancelCartInfoProcess();
    }
    const quint64 generation = ++m_cartInfoGeneration;
    const QString script = resolveCartInfoScript();
    if (!QFileInfo(script).isFile()) {
        m_cartInfoActiveIconPath.clear();
        applyCartInfoFallback(cartPath,
                              QStringLiteral("metadata helper is missing: %1")
                                  .arg(QDir::toNativeSeparators(script)),
                              true);
        return;
    }
    if (!m_iconTempDir || !m_iconTempDir->isValid()) {
        m_iconTempDir = std::make_unique<QTemporaryDir>(
            QDir(QDir::tempPath()).filePath(QStringLiteral("p8vc-icons-XXXXXX")));
    }
    if (!m_iconTempDir->isValid()) {
        applyCartInfoFallback(cartPath, QStringLiteral("could not create a temporary icon folder"), true);
        return;
    }
    const QString iconPath = QDir(m_iconTempDir->path())
        .filePath(QStringLiteral("cart-icon-%1.png").arg(generation));
    const QString python = standalonePythonProgram(m_controller->options(), m_repoRoot);
    QStringList arguments = standalonePythonInvocation(script);
    arguments << QStringLiteral("--cart") << cartPath << QStringLiteral("--icon-out") << iconPath;

    auto* process = new QProcess(this);
    m_cartInfoProcess = process;
    m_cartInfoActiveIconPath = iconPath;
    process->setWorkingDirectory(m_repoRoot);
    process->setProcessEnvironment(QProcessEnvironment::systemEnvironment());
    process->setProgram(python);
    process->setArguments(arguments);
    process->setProcessChannelMode(QProcess::SeparateChannels);

    connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this, process, generation, cartPath, iconPath](int exitCode, QProcess::ExitStatus status) {
        if (process != m_cartInfoProcess || generation != m_cartInfoGeneration) {
            clearTempIconFile(iconPath);
            process->deleteLater();
            return;
        }
        m_cartInfoProcess = nullptr;
        if (m_cartInfoActiveIconPath == iconPath) {
            m_cartInfoActiveIconPath.clear();
        }
        const QByteArray out = process->readAllStandardOutput();
        const QByteArray err = process->readAllStandardError();
        process->deleteLater();
        if (status != QProcess::NormalExit || exitCode != 0) {
            QString reason = QString::fromUtf8(err).trimmed();
            if (reason.isEmpty()) {
                reason = QString::fromUtf8(out).trimmed();
            }
            if (reason.isEmpty()) {
                reason = QStringLiteral("helper exited with status %1").arg(exitCode);
            }
            applyCartInfoFallback(cartPath, reason, true, iconPath);
            return;
        }
        QJsonParseError parseError;
        const QJsonDocument document = QJsonDocument::fromJson(out, &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
            applyCartInfoFallback(cartPath, QStringLiteral("invalid metadata output"), true, iconPath);
            return;
        }
        applyCartInfoSuccess(cartPath, document.object(), iconPath);
    });
    connect(process, &QProcess::errorOccurred, this,
            [this, process, generation, cartPath, iconPath](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) {
            return;
        }
        if (process != m_cartInfoProcess || generation != m_cartInfoGeneration) {
            clearTempIconFile(iconPath);
            process->deleteLater();
            return;
        }
        m_cartInfoProcess = nullptr;
        if (m_cartInfoActiveIconPath == iconPath) {
            m_cartInfoActiveIconPath.clear();
        }
        const QString reason = QStringLiteral("could not start %1: %2")
                                   .arg(process->program(), process->errorString());
        process->disconnect(this);
        process->deleteLater();
        applyCartInfoFallback(cartPath, reason, true, iconPath);
    });
    process->start();
}

void MainWindow::applyCartInfoSuccess(const QString& cartPath,
                                      const QJsonObject& info,
                                      const QString& iconPath)
{
    const QJsonValue titleValue = info.value(QStringLiteral("title"));
    const QJsonValue developerValue = info.value(QStringLiteral("developer"));
    const QJsonValue internalValue = info.value(QStringLiteral("internal_title"));
    const QJsonValue productValue = info.value(QStringLiteral("product_code"));
    const QJsonValue uniqueValue = info.value(QStringLiteral("unique_id"));
    const QJsonValue iconValue = info.value(QStringLiteral("icon"));
    const QJsonValue sourceValue = info.value(QStringLiteral("icon_source"));
    if (!titleValue.isString() || !developerValue.isString() || !internalValue.isString()
        || !productValue.isString() || !uniqueValue.isString()
        || !iconValue.isBool() || !sourceValue.isString()) {
        applyCartInfoFallback(cartPath, QStringLiteral("invalid metadata fields"), true, iconPath);
        return;
    }

    QImage iconImage;
    if (iconValue.toBool()) {
        if (iconPath.isEmpty() || !QFileInfo(iconPath).isFile() || !iconImage.load(iconPath)
            || iconImage.isNull()) {
            clearTempIconFile(iconPath);
            applyCartInfoFallback(cartPath, QStringLiteral("icon preview was not produced"), true);
            return;
        }
    }
    clearTempIconFile(iconPath);

    const QString title = titleValue.toString().trimmed();
    const QString developer = developerValue.toString().trimmed();
    const QString internalTitle = internalValue.toString().trimmed();
    m_applyingFields = true;
    if (!m_titleManuallyEdited) {
        m_titleEdit->setText(title.isEmpty() ? suggestedTitle(cartPath) : title);
    }
    if (!m_developerManuallyEdited) {
        m_publisherEdit->setText(developer.isEmpty() ? QStringLiteral("P8VC") : developer);
    }
    if (!m_internalManuallyEdited) {
        m_internalEdit->setText(internalTitle.isEmpty() ? QStringLiteral("P8VCGame") : internalTitle);
    }
    if (!m_productManuallyEdited) {
        m_productEdit->setText(productValue.toString());
    }
    if (!m_uniqueManuallyEdited) {
        m_uniqueEdit->setText(uniqueValue.toString());
    }
    m_applyingFields = false;
    m_cartIcon = iconImage;
    m_cartInfoDisplayedPath = cartPath;
    updateIconPreview();
    settleCartInfo();
}

void MainWindow::applyCartInfoFallback(const QString& cartPath,
                                       const QString& reason,
                                       bool logFailure,
                                       const QString& iconPath)
{
    clearTempIconFile(iconPath);
    if (logFailure) {
        QString cleanReason = reason.simplified();
        if (cleanReason.isEmpty()) {
            cleanReason = QStringLiteral("helper failed");
        }
        if (cleanReason.size() > 240) {
            cleanReason = cleanReason.left(240) + QStringLiteral("...");
        }
        writeLog(QStringLiteral("Cartridge metadata unavailable for %1: %2")
                     .arg(QDir::toNativeSeparators(cartPath), cleanReason));
    }
    m_applyingFields = true;
    if (!m_titleManuallyEdited) {
        m_titleEdit->setText(suggestedTitle(cartPath));
    }
    if (!m_developerManuallyEdited) {
        m_publisherEdit->setText(QStringLiteral("P8VC"));
    }
    if (!m_internalManuallyEdited) {
        m_internalEdit->setText(QStringLiteral("P8VCGame"));
    }
    if (!m_productManuallyEdited) {
        m_productEdit->setText(kDefaultProductCode);
    }
    if (!m_uniqueManuallyEdited) {
        m_uniqueEdit->setText(kDefaultUniqueId);
    }
    m_applyingFields = false;
    m_cartIcon = QImage();
    m_cartInfoDisplayedPath = cartPath;
    updateIconPreview();
    settleCartInfo();
}

void MainWindow::settleCartInfo()
{
    m_cartInfoLoading = false;
    m_cartInfoPendingPath.clear();
    if (m_buildPendingCartInfo) {
        m_buildPendingCartInfo = false;
        if (m_cartInfoBuildTimer) {
            m_cartInfoBuildTimer->stop();
        }
        continueStartBuild();
    }
}

QString MainWindow::resolvePath(const QString& text) const
{
    return resolveRepoPath(m_repoRoot, text);
}

QString MainWindow::suggestedTitle(const QString& cartPath)
{
    return BuildProfile::suggestDisplayTitle(cartPath);
}

bool MainWindow::buildProfileFromForm(BuildProfile* profile, QString* error) const
{
    const QString cartText = m_cartEdit->text().trimmed();
    const QString cart = resolvePath(cartText);
    const QFileInfo cartInfo(cart);
    const QString suffix = cartInfo.suffix();
    if (cartText.isEmpty()
        || (suffix.compare(QLatin1String("p8"), Qt::CaseInsensitive) != 0
            && suffix.compare(QLatin1String("png"), Qt::CaseInsensitive) != 0)
        || !cartInfo.isFile()) {
        if (error) {
            *error = QStringLiteral("Select an existing .p8 or .png cartridge.");
        }
        return false;
    }
    if (!m_ciaCheck->isChecked() && !m_homebrewCheck->isChecked()) {
        if (error) {
            *error = QStringLiteral("Select CIA or 3DSX.");
        }
        return false;
    }
    QString buildDir;
    QString outputDir;
    if (usesTemporaryBuildDir()) {
        if (!m_tempDir) {
            if (error) {
                *error = QStringLiteral("Could not create a temporary build folder.");
            }
            return false;
        }
        buildDir = QDir(m_tempDir->path()).filePath(QStringLiteral("build"));
        if (!m_outputDirOverride.trimmed().isEmpty()) {
            outputDir = resolvePath(m_outputDirOverride);
        } else if (m_batch) {
            outputDir = QDir::currentPath();
        } else {
            outputDir = QDir(m_tempDir->path()).filePath(QStringLiteral("output"));
        }
    } else {
        buildDir = resolvePath(m_buildDirOverride);
        outputDir = m_outputDirOverride.trimmed().isEmpty()
            ? QDir(buildDir).filePath(QStringLiteral("output"))
            : resolvePath(m_outputDirOverride);
    }

    BuildProfile result = BuildProfile::create(PackageMode::SelectedCart);
    result.cartPath = cart;
    result.displayTitle = m_titleEdit->text();
    result.publisher = m_publisherEdit->text();
    result.internalTitle = m_internalEdit->text();
    result.productCode = m_productEdit->text();
    result.uniqueId = m_uniqueEdit->text();
    result.customIconPath = m_customIcon.isEmpty() ? QString() : resolvePath(m_customIcon);
    result.menuIconsDir = m_menuIconsDir.isEmpty() ? QString() : resolvePath(m_menuIconsDir);
    result.menuAudioDir = m_menuAudioDir.isEmpty() ? QString() : resolvePath(m_menuAudioDir);
    result.buildDir = buildDir;
    result.outputDir = outputDir;
    result.buildCia = m_ciaCheck->isChecked();
    result.build3dsx = m_homebrewCheck->isChecked();
    result.vcCandidate = m_vcCandidate;
    if (profile) {
        *profile = result;
    }
    if (error) {
        error->clear();
    }
    return true;
}

void MainWindow::startBuild()
{
    if (m_running || m_controller->isRunning()) {
        return;
    }
    resetTemporaryBuildDir();
    m_builtArtifacts.clear();
    m_logEdit->clear();
    m_progressBar->setMaximum(kProgressMaximum);
    m_progressBar->setValue(0);
    m_clock.start();
    m_timer->start();
    updateElapsed();
    setRunning(true);

    if (m_cartInfoDebounce && m_cartInfoDebounce->isActive()) {
        m_cartInfoDebounce->stop();
        if (!m_cartInfoPendingPath.isEmpty() && QFileInfo(m_cartInfoPendingPath).isFile()) {
            startCartInfoProcess(m_cartInfoPendingPath);
        } else {
            m_cartInfoLoading = false;
            m_cartInfoPendingPath.clear();
        }
    }
    if (m_cartInfoLoading) {
        m_buildPendingCartInfo = true;
        if (m_cartInfoBuildTimer) {
            m_cartInfoBuildTimer->start(10000);
        }
        statusBar()->showMessage(QStringLiteral("Reading cartridge..."));
        return;
    }
    continueStartBuild();
}

void MainWindow::continueStartBuild()
{
    if (!m_running || m_controller->isRunning()) {
        return;
    }
    if (usesTemporaryBuildDir()) {
        m_tempDir = std::make_unique<QTemporaryDir>(
            QDir(QDir::tempPath()).filePath(QStringLiteral("p8vc-builder-XXXXXX")));
        if (!m_tempDir->isValid()) {
            const QString message = QStringLiteral("Could not create a temporary build folder: %1")
                                        .arg(m_tempDir->errorString());
            m_tempDir.reset();
            finishLocal(message, 1);
            return;
        }
    }

    BuildProfile profile;
    QString error;
    if (!buildProfileFromForm(&profile, &error)) {
        finishLocal(error, 1);
        return;
    }
    if (profile.buildCia) {
        writeLog(QStringLiteral("Installing a CIA with a matching title ID replaces the installed game."));
    }
    if (!m_batch && m_outputDirOverride.trimmed().isEmpty()) {
        // Interactive exports are only staging for the save dialog.
        BuildOptions options = m_controller->options();
        options.overwriteExisting = true;
        m_controller->setOptions(options);
    }
    m_controller->start(profile);
}

void MainWindow::cancelBuild()
{
    if (m_buildPendingCartInfo) {
        m_buildPendingCartInfo = false;
        if (m_cartInfoBuildTimer) {
            m_cartInfoBuildTimer->stop();
        }
        if (m_cartInfoDebounce) {
            m_cartInfoDebounce->stop();
        }
        cancelCartInfoProcess();
        m_cartInfoLoading = false;
        m_cartInfoPendingPath.clear();
        finishLocal(QStringLiteral("Build canceled."), 2);
        return;
    }
    if (!m_running && !m_controller->isRunning()) {
        return;
    }
    m_cancelButton->setEnabled(false);
    m_cancelAction->setEnabled(false);
    statusBar()->showMessage(QStringLiteral("Canceling..."));
    m_controller->cancel();
}

void MainWindow::handlePhaseChanged(BuildPhase phase, const QString& label)
{
    const int step = progressForPhase(phase);
    if (step >= 0) {
        m_progressBar->setMaximum(kProgressMaximum);
        m_progressBar->setValue(step);
    }
    if (m_running && step > 0 && phase != BuildPhase::Complete
        && phase != BuildPhase::Failed && phase != BuildPhase::Canceled) {
        statusBar()->showMessage(QStringLiteral("%1 (%2/%3)").arg(label).arg(step).arg(kProgressMaximum));
    }
    updateSaveActions();
}

void MainWindow::updateElapsed()
{
    const qint64 secondsTotal = m_clock.elapsed() / 1000;
    const qint64 minutes = secondsTotal / 60;
    const qint64 seconds = secondsTotal % 60;
    m_elapsedLabel->setText(QStringLiteral("Elapsed  %1:%2")
                                .arg(minutes, 2, 10, QLatin1Char('0'))
                                .arg(seconds, 2, 10, QLatin1Char('0')));
}

void MainWindow::finishLocal(const QString& message, int code)
{
    m_timer->stop();
    updateElapsed();
    m_builtArtifacts.clear();
    resetTemporaryBuildDir();
    writeLog(message);
    statusBar()->showMessage(message);
    setRunning(false);
    finishBatch(code);
}

void MainWindow::finishBatch(int code)
{
    if (!m_screenshotPath.isEmpty() && m_batch) {
        grab().save(m_screenshotPath);
    }
    if (m_batch) {
        QCoreApplication::exit(code);
    } else if (m_closing) {
        QTimer::singleShot(0, this, &QWidget::close);
    }
}

void MainWindow::handleFinished(const BuildResult& result)
{
    m_timer->stop();
    updateElapsed();
    const bool wasCanceled = result.finalPhase == BuildPhase::Canceled;

    if (result.success) {
        m_builtArtifacts = result.artifacts;
        QStringList names;
        for (const ExportedArtifact& artifact : result.artifacts) {
            names.append(QFileInfo(artifact.outputPath).fileName());
        }
        if (!usesTemporaryBuildDir()) {
            writeLog(QStringLiteral("Build folder: %1").arg(result.buildDirectory));
            writeLog(QStringLiteral("Output folder: %1").arg(result.outputDirectory));
        }
        for (const ExportedArtifact& artifact : result.artifacts) {
            writeLog(QStringLiteral("  %1 (%2 bytes)")
                         .arg(QFileInfo(artifact.outputPath).fileName())
                         .arg(artifact.size));
        }
        const QString message = names.isEmpty()
            ? QStringLiteral("Build complete.")
            : QStringLiteral("Build complete. %1").arg(names.join(QStringLiteral(", ")));
        writeLog(message);
        statusBar()->showMessage(message);
        m_progressBar->setMaximum(kProgressMaximum);
        m_progressBar->setValue(kProgressMaximum);
        setRunning(false);
        if (!m_batch && m_screenshotPath.isEmpty() && !m_closing && !m_builtArtifacts.isEmpty()) {
            saveBuiltPackages();
        }
        finishBatch(0);
        return;
    }

    if (wasCanceled) {
        m_builtArtifacts.clear();
        resetTemporaryBuildDir();
        writeLog(QStringLiteral("Build canceled."));
        statusBar()->showMessage(QStringLiteral("Build canceled."));
        setRunning(false);
        finishBatch(2);
        return;
    }

    statusBar()->showMessage(result.errorSummary.isEmpty()
                                 ? QStringLiteral("Build failed. See build log.")
                                 : result.errorSummary);
    m_builtArtifacts.clear();
    resetTemporaryBuildDir();
    setRunning(false);
    finishBatch(1);
}

void MainWindow::saveAs()
{
    if (m_running || m_builtArtifacts.isEmpty()) {
        return;
    }
    saveBuiltPackages();
}

void MainWindow::saveBuiltPackages()
{
    if (m_running || m_builtArtifacts.isEmpty()) {
        return;
    }
    if (m_batch || !m_screenshotPath.isEmpty() || m_closing) {
        return;
    }

    for (const ExportedArtifact& artifact : m_builtArtifacts) {
        if (m_closing) {
            break;
        }
        QString suggestedName = QFileInfo(artifact.outputPath).fileName();
        if (suggestedName.isEmpty()) {
            suggestedName = QStringLiteral("p8vc-game");
        }
        const QString ext = artifact.kind.trimmed().toLower();
        if (!ext.isEmpty() && QFileInfo(suggestedName).suffix().compare(ext, Qt::CaseInsensitive) != 0) {
            suggestedName += QLatin1Char('.') + ext;
        }
        const QString startDir = lastSaveDir();
        const QString suggestedPath = QDir(startDir).filePath(suggestedName);
        QString filter = QStringLiteral("All files (*)");
        if (ext == QLatin1String("cia")) {
            filter = QStringLiteral("CIA packages (*.cia)");
        } else if (ext == QLatin1String("3dsx")) {
            filter = QStringLiteral("3DSX homebrew (*.3dsx)");
        }
        const QString title = ext.isEmpty()
            ? QStringLiteral("Save package")
            : QStringLiteral("Save %1 package").arg(ext.toUpper());
        QString chosen;
        for (QString start = suggestedPath;;) {
            chosen = promptSaveFile(title, start, filter);
            if (chosen.trimmed().isEmpty() || ext.isEmpty()
                || QFileInfo(chosen).suffix().compare(ext, Qt::CaseInsensitive) == 0) {
                break;
            }
            // The dialog only checked the name as typed, so confirm replacing
            // a file that is reached by adding the extension.
            chosen += QLatin1Char('.') + ext;
            if (!QFileInfo::exists(chosen) || confirmReplace(chosen)) {
                break;
            }
            start = chosen;
        }
        if (chosen.trimmed().isEmpty()) {
            writeLog(QStringLiteral("Save canceled; the package was kept. Use Save as... to save it."));
            statusBar()->showMessage(QStringLiteral("Build complete. Package kept; use Save as... to save it."));
            return;
        }
        rememberSaveDir(chosen);
        QString error;
        if (writePackageFile(artifact.outputPath, chosen, &error)) {
            writeLog(QStringLiteral("Saved: %1").arg(chosen));
            statusBar()->showMessage(
                QStringLiteral("Build complete. Saved %1").arg(QFileInfo(chosen).fileName()));
        } else {
            reportSaveFailure(chosen, error);
        }
    }
}

bool MainWindow::confirmReplace(const QString& path)
{
    if (m_replacePrompt) {
        return m_replacePrompt(path);
    }
    return QMessageBox::question(this, QStringLiteral("Replace file?"),
                                 QStringLiteral("%1 already exists. Replace it?")
                                     .arg(QDir::toNativeSeparators(path)),
                                 QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        == QMessageBox::Yes;
}

void MainWindow::reportSaveFailure(const QString& destination, const QString& error)
{
    const QString text = QStringLiteral("Could not save %1: %2").arg(destination, error);
    writeLog(text);
    statusBar()->showMessage(QStringLiteral("Save failed. Package kept; use Save as... to try again."));
    if (m_batch || !m_screenshotPath.isEmpty() || m_closing) {
        return;
    }
    if (m_messageReporter) {
        m_messageReporter(QStringLiteral("Save failed"), text);
        return;
    }
    QMessageBox::warning(this, QStringLiteral("Save failed"), text);
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    if (m_running || m_controller->isRunning()) {
        event->ignore();
        m_closing = true;
        cancelBuild();
    } else {
        event->accept();
    }
}

} // namespace p8vc
