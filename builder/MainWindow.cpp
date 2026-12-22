#include "MainWindow.hpp"

#include <QAction>
#include <QCheckBox>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollBar>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStyle>
#include <QTextStream>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <cstdio>

namespace p8vc {
namespace {

constexpr int kProgressMaximum = 7;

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

PathRow addPathRow(QGridLayout* grid,
                   const QString& caption,
                   const QString& value,
                   const QString& fileFilter,
                   QWidget* parent,
                   const QString& repoRoot,
                   const QString& editName,
                   const QString& buttonName)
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
                     [edit, parent, repoRoot, caption, fileFilter]() {
        const QString start = resolveRepoPath(repoRoot, edit->text());
        QString chosen;
        if (!fileFilter.isEmpty()) {
            chosen = QFileDialog::getOpenFileName(parent, captionWithoutMnemonic(caption), start, fileFilter);
        } else {
            chosen = QFileDialog::getExistingDirectory(parent, QStringLiteral("Select folder"), start);
        }
        if (!chosen.isEmpty()) {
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
    , m_outputDirOverride(args.outputDir)
    , m_screenshotPath(args.screenshotPath)
    , m_batch(args.batch)
    , m_vcCandidate(args.vcBanner)
    , m_controller(new BuildController(m_repoRoot, args.buildOptions, this))
{
    setWindowTitle(QStringLiteral("P8VC Builder - Nintendo 3DS"));
    resize(680, 515);

    setupUi(args);
    connectController();

    m_timer = new QTimer(this);
    m_timer->setInterval(500);
    connect(m_timer, &QTimer::timeout, this, &MainWindow::updateElapsed);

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
    updateFolder();
    m_cartEdit->setFocus();
}

MainWindow::~MainWindow() = default;

void MainWindow::setupUi(const BuilderArgs& args)
{
    auto* central = new QWidget(this);
    setCentralWidget(central);
    auto* layout = new QVBoxLayout(central);

    m_filesGroup = new QGroupBox(QStringLiteral("Files"), central);
    m_filesGroup->setObjectName(QStringLiteral("filesGroup"));
    auto* paths = new QGridLayout(m_filesGroup);
    const PathRow cartRow = addPathRow(paths, QStringLiteral("&Cartridge"), args.cart,
                                       QStringLiteral("PICO-8 cartridges (*.p8 *.p8.png *.png)"), this,
                                       m_repoRoot, QStringLiteral("cartEdit"),
                                       QStringLiteral("browseCartButton"));
    m_cartEdit = cartRow.edit;
    const PathRow directoryRow = addPathRow(paths, QStringLiteral("Build fol&der"), args.buildDir,
                                            QString(), this, m_repoRoot,
                                            QStringLiteral("buildDirEdit"),
                                            QStringLiteral("browseBuildDirButton"));
    m_buildDirEdit = directoryRow.edit;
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
    info->addRow(QStringLiteral("&Publisher:"), m_publisherEdit);
    info->addRow(QStringLiteral("&Internal title:"), m_internalEdit);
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
    m_productEdit = new QLineEdit(QStringLiteral("P8VG"), m_packageGroup);
    m_productEdit->setObjectName(QStringLiteral("productCodeEdit"));
    m_productEdit->setToolTip(QStringLiteral("Four letters or digits. The build adds CTR-H- automatically."));
    m_uniqueEdit = new QLineEdit(QStringLiteral("0xF8C73"), m_packageGroup);
    m_uniqueEdit->setObjectName(QStringLiteral("uniqueIdEdit"));
    m_uniqueEdit->setToolTip(QStringLiteral("Installing a CIA with the same ID replaces the installed title."));
    package->addRow(QStringLiteral("Product c&ode:"), m_productEdit);
    package->addRow(QStringLiteral("&Unique ID:"), m_uniqueEdit);
    groups->addWidget(m_packageGroup, 5);
    layout->addLayout(groups);

    auto* buttons = new QHBoxLayout();
    m_customAssetsButton = new QPushButton(QStringLiteral("Custom ass&ets..."), central);
    m_customAssetsButton->setObjectName(QStringLiteral("customAssetsButton"));
    buttons->addWidget(m_customAssetsButton);
    buttons->addStretch();
    m_openFolderButton = new QPushButton(
        style()->standardIcon(QStyle::SP_DirOpenIcon), QStringLiteral("Open folder"), central);
    m_openFolderButton->setObjectName(QStringLiteral("openFolderButton"));
    buttons->addWidget(m_openFolderButton);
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
    connect(m_openFolderButton, &QPushButton::clicked, this, &MainWindow::openFolder);
    connect(m_buildButton, &QPushButton::clicked, this, &MainWindow::startBuild);
    connect(m_cancelButton, &QPushButton::clicked, this, &MainWindow::cancelBuild);

    connect(m_cartEdit, &QLineEdit::textChanged, this, [this](const QString& text) {
        if (!m_titleManuallyEdited) {
            m_titleEdit->setText(suggestedTitle(text));
        }
    });
    connect(m_titleEdit, &QLineEdit::textEdited, this, [this](const QString&) {
        m_titleManuallyEdited = true;
    });
    connect(m_buildDirEdit, &QLineEdit::textChanged, this, &MainWindow::updateFolder);
}

void MainWindow::setupMenus(QPushButton* browseCartButton)
{
    QMenu* fileMenu = menuBar()->addMenu(QStringLiteral("&File"));
    m_openCartAction = new QAction(QStringLiteral("&Open cartridge..."), this);
    m_openCartAction->setObjectName(QStringLiteral("openCartAction"));
    m_openCartAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+O")));
    connect(m_openCartAction, &QAction::triggered, browseCartButton, &QPushButton::click);
    fileMenu->addAction(m_openCartAction);
    m_openFolderAction = new QAction(QStringLiteral("Open build &folder"), this);
    m_openFolderAction->setObjectName(QStringLiteral("openFolderAction"));
    m_openFolderAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+O")));
    connect(m_openFolderAction, &QAction::triggered, this, &MainWindow::openFolder);
    fileMenu->addAction(m_openFolderAction);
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
    connect(m_controller, &BuildController::exportFailed, this, [this](const BuildResult& result) {
        m_exportFailed = true;
        m_pendingExportSummary = result.errorSummary;
    });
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
    updateFolder();
}

void MainWindow::handleRunningChanged(bool running)
{
    setRunning(running);
}

void MainWindow::updateFolder()
{
    const QString text = m_buildDirEdit->text().trimmed();
    bool available = false;
    if (!text.isEmpty()) {
        const QFileInfo info(resolvePath(text));
        available = info.exists() && info.isDir();
    }
    m_openFolderButton->setEnabled(available);
    m_openFolderAction->setEnabled(available);
}

void MainWindow::openFolder()
{
    const QString path = resolvePath(m_buildDirEdit->text());
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(path))) {
        writeLog(QStringLiteral("Could not open the build folder."));
    }
}

void MainWindow::saveLog()
{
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
        m_customIcon = iconRow.edit->text().trimmed();
        m_menuIconsDir = menuIconsRow.edit->text().trimmed();
        m_menuAudioDir = menuAudioRow.edit->text().trimmed();
        m_vcCandidate = banner->isChecked();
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
    const QString buildDirText = m_buildDirEdit->text().trimmed();
    if (buildDirText.isEmpty()) {
        if (error) {
            *error = QStringLiteral("Choose a build folder.");
        }
        return false;
    }

    const QString buildDir = resolvePath(buildDirText);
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
    result.outputDir = m_outputDirOverride.trimmed().isEmpty()
        ? QDir(buildDir).filePath(QStringLiteral("output"))
        : resolvePath(m_outputDirOverride);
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
    m_logEdit->clear();
    m_progressBar->setMaximum(kProgressMaximum);
    m_progressBar->setValue(0);
    m_exportFailed = false;
    m_pendingExportSummary.clear();
    m_clock.start();
    m_timer->start();
    updateElapsed();
    setRunning(true);

    BuildProfile profile;
    QString error;
    if (!buildProfileFromForm(&profile, &error)) {
        finishLocal(error, 1);
        return;
    }
    if (profile.buildCia) {
        writeLog(QStringLiteral("Installing a CIA with a matching title ID replaces the installed game."));
    }
    BuildOptions options = m_controller->options();
    options.overwriteExisting = false;
    m_controller->setOptions(options);
    m_controller->start(profile);
}

void MainWindow::cancelBuild()
{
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
    updateFolder();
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
    const bool exportNeedsOverwrite = m_exportFailed && !result.success
        && (result.errorSummary.contains(QStringLiteral("already exist"), Qt::CaseInsensitive)
            || result.errorSummary.contains(QStringLiteral("Enable overwrite"), Qt::CaseInsensitive));
    m_exportFailed = false;
    m_pendingExportSummary = result.errorSummary;

    if (result.success) {
        QStringList names;
        for (const ExportedArtifact& artifact : result.artifacts) {
            names.append(QFileInfo(artifact.outputPath).fileName());
        }
        writeLog(QStringLiteral("Build folder: %1").arg(result.buildDirectory));
        writeLog(QStringLiteral("Output folder: %1").arg(result.outputDirectory));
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
        finishBatch(0);
        return;
    }

    if (wasCanceled) {
        writeLog(QStringLiteral("Build canceled."));
        statusBar()->showMessage(QStringLiteral("Build canceled."));
        setRunning(false);
        finishBatch(2);
        return;
    }

    statusBar()->showMessage(result.errorSummary.isEmpty()
                                 ? QStringLiteral("Build failed. See build log.")
                                 : result.errorSummary);
    setRunning(false);
    if (exportNeedsOverwrite && m_batch && !m_closing) {
        BuildOptions options = m_controller->options();
        options.overwriteExisting = true;
        m_controller->setOptions(options);
        m_exportFailed = false;
        writeLog(QStringLiteral("Existing packages found; retrying export with overwrite enabled..."));
        statusBar()->showMessage(QStringLiteral("Retrying export..."));
        m_clock.start();
        m_timer->start();
        updateElapsed();
        setRunning(true);
        QTimer::singleShot(0, this, [this]() {
            if (!m_controller->isRunning()) {
                m_controller->retryExport();
            }
        });
        return;
    }
    if (exportNeedsOverwrite && !m_batch && !m_closing) {
        QTimer::singleShot(0, this, &MainWindow::promptOverwriteRetry);
        return;
    }
    finishBatch(1);
}

void MainWindow::promptOverwriteRetry()
{
    QMessageBox box(QMessageBox::Question, QStringLiteral("Replace existing packages?"),
                    QStringLiteral("The selected output folder already contains one or more packages.\n\n%1\n\n"
                                   "Overwrite the existing files and retry the export without rebuilding?")
                        .arg(m_pendingExportSummary),
                    QMessageBox::Yes | QMessageBox::No, this);
    box.setDefaultButton(QMessageBox::No);
    if (box.exec() != QMessageBox::Yes) {
        writeLog(QStringLiteral("Export skipped; existing files were kept."));
        statusBar()->showMessage(QStringLiteral("Export failed. Existing files were kept."));
        if (m_closing) {
            QTimer::singleShot(0, this, &QWidget::close);
        }
        return;
    }
    BuildOptions options = m_controller->options();
    options.overwriteExisting = true;
    m_controller->setOptions(options);
    m_exportFailed = false;
    writeLog(QStringLiteral("Retrying export with overwrite enabled..."));
    statusBar()->showMessage(QStringLiteral("Retrying export..."));
    m_clock.start();
    m_timer->start();
    updateElapsed();
    setRunning(true);
    QTimer::singleShot(0, this, [this]() {
        if (!m_controller->isRunning()) {
            m_controller->retryExport();
        }
    });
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
