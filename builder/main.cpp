#include "MainWindow.hpp"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QStyleFactory>
#include <QTimer>

#include <cstdio>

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
    }

    QApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("p8vc-builder"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("P8VC Builder - Nintendo 3DS"));
    parser.addHelpOption();
    parser.addOption(QCommandLineOption(QStringList() << QStringLiteral("cart"),
                                        QStringLiteral("Text .p8 cartridge"),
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
#ifdef P8VC_REPO_ROOT
    const QString sourceRoot = QStringLiteral(P8VC_REPO_ROOT);
    if (QFileInfo(QDir(sourceRoot).filePath(QStringLiteral("builder/standalone/build.py"))).isFile()) {
        args.repoRoot = sourceRoot;
    }
#endif
    args.cart = parser.value(QStringLiteral("cart"));
    args.buildDir = parser.value(QStringLiteral("build-dir"));
    args.format = format;
    args.outputDir = parser.value(QStringLiteral("output-dir"));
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
