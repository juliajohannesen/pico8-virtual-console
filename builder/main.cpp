#include "MainWindow.hpp"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QStyleFactory>
#include <QTimer>

#include <cstdio>

#if defined(Q_OS_WIN)
#include <windows.h>
#endif

namespace {

struct ApplicationBundle {
    QString resources;
    QString python;
};

// Packaged layouts (see packaging/README.md):
//   Windows portable: <exe dir>/resources, <exe dir>/python/python.exe
//   AppImage/Linux:   <prefix>/bin/p8vc-builder, <prefix>/lib/p8vc-builder/{resources,python}
ApplicationBundle locateBundle()
{
    const QDir appDir(QCoreApplication::applicationDirPath());
    const QStringList roots = {
        appDir.path(),
        appDir.filePath(QStringLiteral("../lib/p8vc-builder")),
    };
    for (const QString& root : roots) {
        const QDir dir(root);
        if (!QFileInfo(dir.filePath(QStringLiteral("resources/builder/standalone/build.py"))).isFile()) {
            continue;
        }
        ApplicationBundle bundle;
        bundle.resources = QDir::cleanPath(dir.filePath(QStringLiteral("resources")));
#if defined(Q_OS_WIN)
        const QString python = dir.filePath(QStringLiteral("python/python.exe"));
#else
        const QString python = dir.filePath(QStringLiteral("python/bin/python3"));
#endif
        if (QFileInfo(python).isFile()) {
            bundle.python = QDir::cleanPath(python);
        }
        return bundle;
    }
    return {};
}

} // namespace

int main(int argc, char** argv)
{
    bool offscreenMode = false;
    for (int i = 1; i < argc; ++i) {
        const QString argument = QString::fromLocal8Bit(argv[i]);
        if (argument == QLatin1String("--build") || argument == QLatin1String("--screenshot")
            || argument.startsWith(QLatin1String("--screenshot="))) {
            offscreenMode = true;
            break;
        }
    }
    if (offscreenMode) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
#if defined(Q_OS_WIN)
        // The Windows build is a GUI-subsystem program; in batch mode, print
        // the log to the console it was started from unless output is redirected.
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            if (GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) == FILE_TYPE_UNKNOWN) {
                std::freopen("CONOUT$", "w", stdout);
            }
            if (GetFileType(GetStdHandle(STD_ERROR_HANDLE)) == FILE_TYPE_UNKNOWN) {
                std::freopen("CONOUT$", "w", stderr);
            }
        }
#endif
    }

    QApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("p8vc-builder"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("P8VC Builder - Nintendo 3DS"));
    parser.addHelpOption();
    parser.addOption(QCommandLineOption(QStringList() << QStringLiteral("cart"),
                                        QStringLiteral("PICO-8 cartridge (.p8, .p8.png, or .png)"),
                                        QStringLiteral("path"),
                                        QStringLiteral("carts/starfall.p8")));
    parser.addOption(QCommandLineOption(QStringList() << QStringLiteral("build-dir"),
                                        QStringLiteral("Build working directory"),
                                        QStringLiteral("path"),
                                        QStringLiteral("build/rom")));
    parser.addOption(QCommandLineOption(QStringList() << QStringLiteral("format"),
                                        QStringLiteral("Package format: cia, 3dsx or both"),
                                        QStringLiteral("format"),
                                        QStringLiteral("cia")));
    parser.addOption(QCommandLineOption(QStringList() << QStringLiteral("output-dir"),
                                        QStringLiteral("Directory for exported packages (default: <build-dir>/output)"),
                                        QStringLiteral("path")));
    parser.addOption(QCommandLineOption(QStringList() << QStringLiteral("vc-banner"),
                                        QStringLiteral("Enable the experimental VC CIA banner")));
    parser.addOption(QCommandLineOption(QStringList() << QStringLiteral("screenshot"),
                                        QStringLiteral("Save an offscreen window screenshot to PNG"),
                                        QStringLiteral("png")));
    parser.addOption(QCommandLineOption(QStringList() << QStringLiteral("build"),
                                        QStringLiteral("Run the form once, print the log and exit")));
    parser.addOption(QCommandLineOption(QStringList() << QStringLiteral("overwrite"),
                                        QStringLiteral("Overwrite existing exported packages in batch mode")));
    parser.addOption(QCommandLineOption(QStringList() << QStringLiteral("meson-build"),
                                        QStringLiteral("Maintainer mode: rebuild the runtime with Meson and Toolbx")));
    parser.process(app);

    const QString format = parser.value(QStringLiteral("format"));
    if (format != QLatin1String("cia") && format != QLatin1String("3dsx")
        && format != QLatin1String("both")) {
        std::fprintf(stderr, "error: --format must be cia, 3dsx or both\n");
        return 2;
    }

    if (QStyleFactory::keys().contains(QStringLiteral("Windows"))) {
        app.setStyle(QStringLiteral("Windows"));
    }

    p8vc::BuilderArgs args;
    args.repoRoot = QDir::currentPath();
    args.cart = parser.value(QStringLiteral("cart"));
    args.buildDir = parser.value(QStringLiteral("build-dir"));
    const ApplicationBundle bundle = locateBundle();
    if (!bundle.resources.isEmpty()) {
        // A packaged application ships its own driver, sample carts and Python;
        // its resource tree is read-only, so the default build folder is per user.
        args.repoRoot = bundle.resources;
        // Paths given on the command line stay relative to where the user ran us.
        const QDir cwd = QDir::current();
        for (const char* name : { "cart", "build-dir" }) {
            const QString option = QString::fromLatin1(name);
            if (parser.isSet(option)) {
                QString& value = option == QLatin1String("cart") ? args.cart : args.buildDir;
                value = QDir::cleanPath(cwd.absoluteFilePath(value));
            }
        }
        if (!bundle.python.isEmpty()) {
            args.buildOptions.pythonProgram = bundle.python;
        }
        if (!parser.isSet(QStringLiteral("build-dir"))) {
            QString documents = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
            if (documents.isEmpty()) {
                documents = QDir::homePath();
            }
            args.buildDir = QDir(documents).filePath(QStringLiteral("P8VC Builder"));
        }
    }
#ifdef P8VC_REPO_ROOT
    else {
        const QString sourceRoot = QStringLiteral(P8VC_REPO_ROOT);
        if (QFileInfo(QDir(sourceRoot).filePath(QStringLiteral("builder/standalone/build.py"))).isFile()) {
            args.repoRoot = sourceRoot;
        }
    }
#endif
    args.format = format;
    args.outputDir = parser.value(QStringLiteral("output-dir"));
    if (!bundle.resources.isEmpty() && !args.outputDir.isEmpty()) {
        args.outputDir = QDir::cleanPath(QDir::current().absoluteFilePath(args.outputDir));
    }
    args.screenshotPath = parser.value(QStringLiteral("screenshot"));
    args.vcBanner = parser.isSet(QStringLiteral("vc-banner"));
    args.batch = parser.isSet(QStringLiteral("build"));
    args.buildOptions.overwriteExisting = parser.isSet(QStringLiteral("overwrite"));
    args.buildOptions.standalone = !parser.isSet(QStringLiteral("meson-build"));

    p8vc::MainWindow window(args);
    window.show();
    if (parser.isSet(QStringLiteral("screenshot")) && !args.batch) {
        app.processEvents();
        return window.grab().save(args.screenshotPath) ? 0 : 1;
    }
    if (args.batch) {
        QTimer::singleShot(0, &window, &p8vc::MainWindow::startBuild);
    }
    return app.exec();
}
