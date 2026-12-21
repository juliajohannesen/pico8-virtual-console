#include "MesonDriver.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QJsonValue>
#include <QMap>
#include <QPair>
#include <QRegularExpression>

#include "ProfileStore.hpp"

namespace p8vc {

namespace {

struct OptionValue {
    QString name;
    QString value;
};

QString jsonOptionString(const QJsonObject& options, const QString& name)
{
    const QJsonValue value = options.value(name);
    if (value.isString()) {
        return value.toString();
    }
    if (value.isBool()) {
        return value.toBool() ? QStringLiteral("true") : QStringLiteral("false");
    }
    if (value.isDouble()) {
        return QString::number(value.toDouble());
    }
    return {};
}

QString normalizedUniqueValue(const QString& value)
{
    const QString trimmed = value.trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }
    bool ok = false;
    const QString normalized = BuildProfile::normalizeUniqueId(trimmed, &ok);
    return ok ? normalized : trimmed;
}

QString normalizedProductValue(const QString& value)
{
    const QString trimmed = value.trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }
    return BuildProfile::normalizeProductCode(trimmed);
}

QVector<OptionValue> desiredOptions(const MesonDriver& driver, const BuildProfile& profile)
{
    const bool runtime = profile.mode == PackageMode::StarfallRuntime;
    QVector<OptionValue> values;

    const QString cart = runtime ? QStringLiteral("carts/starfall.p8") : driver.optionPath(profile.cartPath);
    const QString menuIcons = driver.optionPath(profile.menuIconsDir);
    const QString menuAudio = driver.optionPath(profile.menuAudioDir);
    const QString title = runtime ? QStringLiteral("P8VC Starfall") : profile.displayTitle;
    const QString publisher = runtime ? QStringLiteral("P8VC") : profile.publisher;
    const QString internalTitle = runtime ? QStringLiteral("P8VCRun") : profile.internalTitle;
    const QString productCode = runtime ? QStringLiteral("P8VR") : normalizedProductValue(profile.productCode);
    const QString uniqueId = runtime ? QStringLiteral("0xF8C72") : normalizedUniqueValue(profile.uniqueId);
    const QString icon = runtime ? QString() : driver.optionPath(profile.customIconPath);
    const QString vcCandidate = profile.vcCandidate ? QStringLiteral("true") : QStringLiteral("false");

    values.append({QStringLiteral("cart"), cart});
    values.append({QStringLiteral("menu_icons"), menuIcons});
    values.append({QStringLiteral("menu_audio"), menuAudio});
    values.append({QStringLiteral("game_title"), title});
    values.append({QStringLiteral("game_publisher"), publisher});
    values.append({QStringLiteral("game_internal_title"), internalTitle});
    values.append({QStringLiteral("game_product_code"), productCode});
    values.append({QStringLiteral("game_unique_id"), uniqueId});
    values.append({QStringLiteral("game_icon"), icon});
    values.append({QStringLiteral("cia_title"), QString()});
    values.append({QStringLiteral("vc_candidate"), vcCandidate});
    return values;
}

QString unescapeNinjaPath(QString path)
{
    path.replace(QStringLiteral("$ "), QStringLiteral(" "));
    path.replace(QStringLiteral("$:"), QStringLiteral(":"));
    path.replace(QStringLiteral("$$"), QStringLiteral("$"));
    if (path.size() >= 2 && path.startsWith(QLatin1Char('"')) && path.endsWith(QLatin1Char('"'))) {
        path = path.mid(1, path.size() - 2);
    } else if (path.size() >= 2 && path.startsWith(QLatin1Char('\'')) && path.endsWith(QLatin1Char('\''))) {
        path = path.mid(1, path.size() - 2);
    }
    return path;
}

bool samePath(const QString& a, const QString& b)
{
    if (a.trimmed().isEmpty() || b.trimmed().isEmpty()) {
        return false;
    }
    const QString cleanA = QDir::cleanPath(a);
    const QString cleanB = QDir::cleanPath(b);
    if (cleanA == cleanB) {
        return true;
    }
    const QString canonicalA = QFileInfo(cleanA).canonicalFilePath();
    const QString canonicalB = QFileInfo(cleanB).canonicalFilePath();
    return !canonicalA.isEmpty() && !canonicalB.isEmpty() && canonicalA == canonicalB;
}

bool pathWithinRoot(const QString& candidate, const QString& root)
{
    if (candidate.trimmed().isEmpty() || root.trimmed().isEmpty()) {
        return false;
    }
    QString cleanCandidate = QDir::cleanPath(candidate);
    QString cleanRoot = QDir::cleanPath(root);
    if (samePath(cleanCandidate, cleanRoot)) {
        return true;
    }
    const QString canonicalRoot = QFileInfo(cleanRoot).canonicalFilePath();
    if (!canonicalRoot.isEmpty()) {
        cleanRoot = canonicalRoot;
    }
    const QString canonicalCandidate = QFileInfo(cleanCandidate).canonicalFilePath();
    if (!canonicalCandidate.isEmpty()) {
        cleanCandidate = canonicalCandidate;
    }
    if (cleanCandidate == cleanRoot) {
        return true;
    }
    const QString prefix = cleanRoot.endsWith(QLatin1Char('/')) ? cleanRoot : cleanRoot + QLatin1Char('/');
    return cleanCandidate.startsWith(prefix);
}

bool containsPathReference(const QString& text, const QString& path)
{
    if (path.trimmed().isEmpty()) {
        return false;
    }
    const QString escaped = QRegularExpression::escape(QDir::cleanPath(path));
    const QRegularExpression re(escaped + QStringLiteral("(?=/|[\\s\"'=:)]|$)"));
    return re.match(text).hasMatch();
}

} // namespace

MesonDriver::MesonDriver(const QString& repoRoot, const QString& mesonProgram)
    : m_repoRoot(QDir::cleanPath(QDir(repoRoot.trimmed().isEmpty() ? QDir::currentPath() : repoRoot).absolutePath()))
    , m_mesonProgram(mesonProgram.trimmed().isEmpty() ? QStringLiteral("meson") : mesonProgram)
{
}

QString MesonDriver::cartTarget(PackageMode mode)
{
    return mode == PackageMode::StarfallRuntime ? QStringLiteral("runtime-cart")
                                                : QStringLiteral("game-cart");
}

QString MesonDriver::ciaTarget(PackageMode mode)
{
    return mode == PackageMode::StarfallRuntime ? QStringLiteral("runtime-cia")
                                                : QStringLiteral("cia");
}

QString MesonDriver::threeDsxTarget(PackageMode mode)
{
    return mode == PackageMode::StarfallRuntime ? QStringLiteral("runtime")
                                                : QStringLiteral("game");
}

QString MesonDriver::resolvePath(const QString& path) const
{
    if (path.isEmpty()) {
        return {};
    }
    if (QDir::isAbsolutePath(path)) {
        return QDir::cleanPath(path);
    }
    return QDir::cleanPath(QDir(m_repoRoot).filePath(path));
}

QString MesonDriver::optionPath(const QString& path) const
{
    if (path.trimmed().isEmpty()) {
        return {};
    }
    const QString absolute = QDir::isAbsolutePath(path)
        ? QDir::cleanPath(path)
        : QDir::cleanPath(QDir(m_repoRoot).absoluteFilePath(path));
    const QString relative = QDir(m_repoRoot).relativeFilePath(absolute);
    if (relative == QStringLiteral(".")) {
        return relative;
    }
    if (!relative.isEmpty() && !relative.startsWith(QStringLiteral("../"))
        && relative != QStringLiteral("..") && !QDir::isAbsolutePath(relative)) {
        QString result = relative;
        result.replace(QLatin1Char('\\'), QLatin1Char('/'));
        return result;
    }
    return absolute;
}

QString MesonDriver::resolvedBuildDir(const BuildProfile& profile, const ProfileStore* store) const
{
    if (!profile.buildDir.trimmed().isEmpty()) {
        return resolvePath(profile.buildDir);
    }
    if (store) {
        return QDir::cleanPath(store->defaultBuildDir(profile));
    }
    ProfileStore localStore(m_repoRoot);
    return QDir::cleanPath(localStore.defaultBuildDir(profile));
}

QStringList MesonDriver::configureArguments(const BuildProfile& profile) const
{
    QStringList arguments;
    const QVector<OptionValue> values = desiredOptions(*this, profile);
    arguments.reserve(values.size());
    for (const OptionValue& option : values) {
        arguments.append(QStringLiteral("-D%1=%2").arg(option.name, option.value));
    }
    return arguments;
}

ProcessCommand MesonDriver::setupCommand(const BuildProfile& profile) const
{
    ProcessCommand command;
    command.program = m_mesonProgram;
    command.workingDirectory = m_repoRoot;
    command.arguments << QStringLiteral("setup") << resolvedBuildDir(profile) << m_repoRoot;
    command.arguments << configureArguments(profile);
    return command;
}

ProcessCommand MesonDriver::reconfigureCommand(const BuildProfile& profile) const
{
    ProcessCommand command;
    command.program = m_mesonProgram;
    command.workingDirectory = m_repoRoot;
    command.arguments << QStringLiteral("configure") << resolvedBuildDir(profile);
    command.arguments << configureArguments(profile);
    return command;
}

QVector<ProcessCommand> MesonDriver::configurePlan(const BuildProfile& profile, bool existingDir) const
{
    QVector<ProcessCommand> plan;
    plan.append(existingDir ? reconfigureCommand(profile) : setupCommand(profile));
    return plan;
}

ProcessCommand MesonDriver::prepareCartCommand(const BuildProfile& profile) const
{
    ProcessCommand command;
    command.program = m_mesonProgram;
    command.workingDirectory = m_repoRoot;
    command.arguments << QStringLiteral("compile") << QStringLiteral("-C") << resolvedBuildDir(profile)
                      << cartTarget(profile.mode);
    return command;
}

ProcessCommand MesonDriver::buildRuntimeCommand(const BuildProfile& profile) const
{
    ProcessCommand command;
    command.program = m_mesonProgram;
    command.workingDirectory = m_repoRoot;
    command.arguments << QStringLiteral("compile") << QStringLiteral("-C") << resolvedBuildDir(profile)
                      << QStringLiteral("native");
    return command;
}

ProcessCommand MesonDriver::packageCommand(const BuildProfile& profile) const
{
    ProcessCommand command;
    command.program = m_mesonProgram;
    command.workingDirectory = m_repoRoot;
    command.arguments << QStringLiteral("compile") << QStringLiteral("-C") << resolvedBuildDir(profile);
    if (profile.buildCia) {
        command.arguments << ciaTarget(profile.mode);
    }
    if (profile.build3dsx) {
        command.arguments << threeDsxTarget(profile.mode);
    }
    return command;
}

BuildStep MesonDriver::configureStep(const BuildProfile& profile, bool existingDir) const
{
    BuildStep step;
    step.id = QStringLiteral("configure");
    step.phase = BuildPhase::Configure;
    if (existingDir) {
        step.label = QStringLiteral("Reconfigure existing build directory");
        step.command = reconfigureCommand(profile);
    } else {
        step.label = QStringLiteral("Configure new build directory");
        step.command = setupCommand(profile);
    }
    return step;
}

BuildStep MesonDriver::prepareCartStep(const BuildProfile& profile) const
{
    BuildStep step;
    step.id = QStringLiteral("prepare-cart");
    step.label = QStringLiteral("Prepare cartridge");
    step.phase = BuildPhase::PrepareCart;
    step.command = prepareCartCommand(profile);
    return step;
}

BuildStep MesonDriver::buildRuntimeStep(const BuildProfile& profile) const
{
    BuildStep step;
    step.id = QStringLiteral("build-runtime");
    step.label = QStringLiteral("Build native runtime");
    step.phase = BuildPhase::BuildRuntime;
    step.command = buildRuntimeCommand(profile);
    return step;
}

BuildStep MesonDriver::packageStep(const BuildProfile& profile) const
{
    BuildStep step;
    step.id = QStringLiteral("package");
    step.label = QStringLiteral("Package artifacts");
    step.phase = BuildPhase::Package;
    step.command = packageCommand(profile);
    return step;
}

QVector<BuildStep> MesonDriver::buildSteps(const BuildProfile& profile) const
{
    QVector<BuildStep> steps;
    steps.append(prepareCartStep(profile));
    steps.append(buildRuntimeStep(profile));
    steps.append(packageStep(profile));
    return steps;
}

QStringList MesonDriver::expectedMesonArtifacts(const BuildProfile& profile) const
{
    const QString buildDir = resolvedBuildDir(profile);
    const QString stem = profile.mode == PackageMode::StarfallRuntime ? QStringLiteral("runtime")
                                                                      : QStringLiteral("game");
    QStringList artifacts;
    if (profile.buildCia) {
        artifacts << QDir(buildDir).filePath(QStringLiteral("p8vc-%1.cia").arg(stem));
    }
    if (profile.build3dsx) {
        artifacts << QDir(buildDir).filePath(QStringLiteral("p8vc-%1.3dsx").arg(stem));
    }
    return artifacts;
}

bool MesonDriver::isMesonBuildDirectory(const QString& dir, QString* error) const
{
    const auto fail = [&](const QString& message) {
        if (error) {
            *error = message;
        }
        return false;
    };
    if (error) {
        error->clear();
    }
    if (dir.trimmed().isEmpty()) {
        return fail(QStringLiteral("Build directory path is empty."));
    }
    const QString resolvedDir = resolvePath(dir);
    const QFileInfo dirInfo(resolvedDir);
    if (!dirInfo.exists()) {
        return fail(QStringLiteral("Build directory does not exist: %1").arg(dir));
    }
    if (!dirInfo.isDir()) {
        return fail(QStringLiteral("Build path is not a directory: %1").arg(dir));
    }
    const QString cleanDir = QDir::cleanPath(dirInfo.absoluteFilePath());

    const QString buildNinjaPath = QDir(cleanDir).filePath(QStringLiteral("build.ninja"));
    const QFileInfo ninjaInfo(buildNinjaPath);
    if (!ninjaInfo.exists() || !ninjaInfo.isFile()) {
        return fail(QStringLiteral("Not a Meson build directory (missing build.ninja): %1").arg(cleanDir));
    }

    const QString projectInfoPath = QDir(cleanDir).filePath(QStringLiteral("meson-info/intro-projectinfo.json"));
    QFile projectInfoFile(projectInfoPath);
    if (!projectInfoFile.exists()) {
        return fail(QStringLiteral("Build directory is missing Meson introspection data (meson-info/intro-projectinfo.json): %1").arg(cleanDir));
    }
    if (!projectInfoFile.open(QIODevice::ReadOnly)) {
        return fail(QStringLiteral("Could not read %1: %2").arg(projectInfoPath, projectInfoFile.errorString()));
    }
    QJsonParseError parseError;
    const QJsonDocument projectInfoDoc = QJsonDocument::fromJson(projectInfoFile.readAll(), &parseError);
    projectInfoFile.close();
    if (parseError.error != QJsonParseError::NoError || !projectInfoDoc.isObject()) {
        return fail(QStringLiteral("Could not parse Meson project info: %1").arg(projectInfoPath));
    }
    const QString descriptiveName = projectInfoDoc.object().value(QStringLiteral("descriptive_name")).toString();
    if (descriptiveName != QStringLiteral("pico8-virtual-console")) {
        return fail(QStringLiteral("Build directory belongs to a different Meson project (%1), expected pico8-virtual-console.")
                        .arg(descriptiveName.isEmpty() ? QStringLiteral("unknown") : descriptiveName));
    }

    const QString repoAbs = QDir::cleanPath(QDir(m_repoRoot).absolutePath());
    const QString repoCanonical = [&]() {
        const QString canonical = QFileInfo(repoAbs).canonicalFilePath();
        return canonical.isEmpty() ? repoAbs : canonical;
    }();

    // 1. Authoritative source directory from meson-info/meson-info.json.
    bool sourceKnown = false;
    bool sourceMatches = false;
    QString sourceRoot;
    const QString mesonInfoPath = QDir(cleanDir).filePath(QStringLiteral("meson-info/meson-info.json"));
    QFile mesonInfoFile(mesonInfoPath);
    if (mesonInfoFile.exists() && mesonInfoFile.open(QIODevice::ReadOnly)) {
        const QJsonDocument infoDoc = QJsonDocument::fromJson(mesonInfoFile.readAll());
        mesonInfoFile.close();
        if (infoDoc.isObject()) {
            const QString source = infoDoc.object()
                                       .value(QStringLiteral("directories"))
                                       .toObject()
                                       .value(QStringLiteral("source"))
                                       .toString();
            if (!source.trimmed().isEmpty()) {
                QString resolvedSource = source;
                if (!QDir::isAbsolutePath(resolvedSource)) {
                    resolvedSource = QDir(cleanDir).filePath(resolvedSource);
                }
                resolvedSource = QDir::cleanPath(resolvedSource);
                sourceKnown = true;
                sourceRoot = resolvedSource;
                sourceMatches = samePath(resolvedSource, repoAbs) || samePath(resolvedSource, repoCanonical);
            }
        }
    }

    // 2. Regenerate line in build.ninja names the source tree authoritatively.
    QFile ninjaFile(buildNinjaPath);
    if (!ninjaFile.open(QIODevice::ReadOnly)) {
        return fail(QStringLiteral("Could not read %1: %2").arg(buildNinjaPath, ninjaFile.errorString()));
    }
    const QString ninjaText = QString::fromUtf8(ninjaFile.readAll());
    ninjaFile.close();

    if (!sourceKnown) {
        const QRegularExpression regenerate(QStringLiteral("--internal\\s+regenerate\\s+(.+?)\\s+\\."));
        const QRegularExpressionMatch match = regenerate.match(ninjaText);
        if (match.hasMatch()) {
            QString captured = unescapeNinjaPath(match.captured(1).trimmed());
            if (!captured.isEmpty()) {
                if (!QDir::isAbsolutePath(captured)) {
                    captured = QDir(cleanDir).filePath(captured);
                }
                captured = QDir::cleanPath(captured);
                sourceKnown = true;
                sourceRoot = captured;
                sourceMatches = samePath(captured, repoAbs) || samePath(captured, repoCanonical);
            }
        }
    }

    // 3. Meson introspection list of build-system files.
    if (!sourceKnown) {
        const QString filesPath = QDir(cleanDir).filePath(QStringLiteral("meson-info/intro-buildsystem_files.json"));
        QFile filesFile(filesPath);
        if (filesFile.exists() && filesFile.open(QIODevice::ReadOnly)) {
            const QJsonDocument filesDoc = QJsonDocument::fromJson(filesFile.readAll());
            filesFile.close();
            if (filesDoc.isArray()) {
                const QJsonArray files = filesDoc.array();
                bool anyUnderRepo = false;
                bool anyPath = false;
                QString firstPath;
                for (const QJsonValue& value : files) {
                    const QString path = value.toString();
                    if (path.trimmed().isEmpty()) {
                        continue;
                    }
                    anyPath = true;
                    if (firstPath.isEmpty()) {
                        firstPath = path;
                    }
                    if (pathWithinRoot(path, repoAbs) || pathWithinRoot(path, repoCanonical)) {
                        anyUnderRepo = true;
                        break;
                    }
                }
                if (anyPath) {
                    sourceKnown = true;
                    sourceMatches = anyUnderRepo;
                    sourceRoot = anyUnderRepo ? repoAbs : QFileInfo(firstPath).absolutePath();
                }
            }
        }
    }

    // 4. Direct mention of the repository path in build.ninja.
    if (!sourceKnown) {
        if (containsPathReference(ninjaText, repoAbs)
            || (repoCanonical != repoAbs && containsPathReference(ninjaText, repoCanonical))) {
            sourceKnown = true;
            sourceMatches = true;
            sourceRoot = repoAbs;
        }
    }

    // 5. Absolute aux script references in build.ninja reveal checkout root.
    if (!sourceKnown) {
        const QRegularExpression scriptReference(
            QStringLiteral("(/[^\\s\"'=:$]*)/aux/(?:ctr|cia|3dsx)/build\\.sh"));
        QRegularExpressionMatchIterator it = scriptReference.globalMatch(ninjaText);
        bool foundCandidate = false;
        QString candidateRoot;
        bool candidateMatches = false;
        while (it.hasNext()) {
            const QRegularExpressionMatch match = it.next();
            QString candidate = unescapeNinjaPath(match.captured(1));
            if (candidate.isEmpty()) {
                continue;
            }
            candidate = QDir::cleanPath(candidate);
            foundCandidate = true;
            if (samePath(candidate, repoAbs) || samePath(candidate, repoCanonical)) {
                candidateMatches = true;
                candidateRoot = candidate;
                break;
            }
            if (candidateRoot.isEmpty()) {
                candidateRoot = candidate;
            }
        }
        if (foundCandidate) {
            sourceKnown = true;
            sourceMatches = candidateMatches;
            sourceRoot = candidateMatches ? repoAbs : candidateRoot;
        }
    }

    // 6. Target presence in build.ninja as a final ownership signal when no
    //    conflicting source root was found.
    if (!sourceKnown) {
        static const QRegularExpression targetPattern(
            QStringLiteral("\\bp8vc(?:-(?:game|runtime))?(?:\\.(?:cia|3dsx|elf))\\b"));
        if (targetPattern.match(ninjaText).hasMatch()) {
            sourceKnown = true;
            sourceMatches = true;
            sourceRoot = repoAbs;
        }
    }

    if (!sourceKnown) {
        return fail(QStringLiteral("Could not verify the source tree of build directory %1 (expected %2).")
                        .arg(cleanDir, repoAbs));
    }
    if (!sourceMatches) {
        return fail(QStringLiteral("Build directory was configured from a different source tree (%1), expected %2.")
                        .arg(sourceRoot, repoAbs));
    }

    return true;
}

QJsonObject MesonDriver::readBuildOptions(const QString& dir, QString* error) const
{
    const auto fail = [&](const QString& message) {
        if (error) {
            *error = message;
        }
        return QJsonObject();
    };
    if (error) {
        error->clear();
    }
    const QString resolvedDir = resolvePath(dir);
    const QString path = QDir(resolvedDir).filePath(QStringLiteral("meson-info/intro-buildoptions.json"));
    QFile file(path);
    if (!file.exists()) {
        return fail(QStringLiteral("Meson build options introspection file not found: %1").arg(path));
    }
    if (!file.open(QIODevice::ReadOnly)) {
        return fail(QStringLiteral("Could not read %1: %2").arg(path, file.errorString()));
    }
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    file.close();
    if (parseError.error != QJsonParseError::NoError) {
        return fail(QStringLiteral("Could not parse %1: %2").arg(path, parseError.errorString()));
    }

    QJsonObject options;
    if (doc.isArray()) {
        const QJsonArray array = doc.array();
        for (const QJsonValue& value : array) {
            if (!value.isObject()) {
                continue;
            }
            const QJsonObject entry = value.toObject();
            const QString name = entry.value(QStringLiteral("name")).toString();
            if (name.isEmpty()) {
                continue;
            }
            options.insert(name, entry.value(QStringLiteral("value")));
        }
        return options;
    }
    if (doc.isObject()) {
        options = doc.object();
        return options;
    }
    return fail(QStringLiteral("Unexpected format in %1 (expected JSON array).").arg(path));
}

QStringList MesonDriver::differences(const QJsonObject& options, const BuildProfile& profile) const
{
    const bool runtime = profile.mode == PackageMode::StarfallRuntime;
    const QVector<OptionValue> desired = desiredOptions(*this, profile);
    QMap<QString, QString> desiredMap;
    for (const OptionValue& option : desired) {
        desiredMap.insert(option.name, option.value);
    }

    auto configuredString = [&](const QString& name) {
        return jsonOptionString(options, name);
    };

    const auto pathEquals = [&](const QString& configured, const QString& wanted) {
        const QString c = configured.trimmed().isEmpty() ? QString() : resolvePath(configured);
        const QString w = wanted.trimmed().isEmpty() ? QString() : resolvePath(wanted);
        return c == w;
    };

    QStringList lines;
    auto addDifference = [&](const QString& optionName, const QString& configured,
                             const QString& wanted, bool identical) {
        if (identical) {
            return;
        }
        lines.append(QStringLiteral("%1: build has \"%2\", profile wants \"%3\"")
                         .arg(optionName, configured, wanted));
    };

    // Cartridge path
    {
        const QString configured = configuredString(QStringLiteral("cart"));
        const QString wanted = desiredMap.value(QStringLiteral("cart"));
        addDifference(QStringLiteral("cart"), configured, wanted, pathEquals(configured, wanted));
    }

    // Menu assets
    {
        const QString configured = configuredString(QStringLiteral("menu_icons"));
        const QString wanted = desiredMap.value(QStringLiteral("menu_icons"));
        addDifference(QStringLiteral("menu_icons"), configured, wanted, pathEquals(configured, wanted));
    }
    {
        const QString configured = configuredString(QStringLiteral("menu_audio"));
        const QString wanted = desiredMap.value(QStringLiteral("menu_audio"));
        addDifference(QStringLiteral("menu_audio"), configured, wanted, pathEquals(configured, wanted));
    }

    // Display title (new option wins over legacy cia_title, then backend default)
    {
        QString configured = configuredString(QStringLiteral("game_title")).trimmed();
        if (configured.isEmpty()) {
            configured = configuredString(QStringLiteral("cia_title")).trimmed();
        }
        if (configured.isEmpty()) {
            configured = QStringLiteral("P8VC Game");
        }
        QString wanted = runtime ? QStringLiteral("P8VC Starfall") : profile.displayTitle;
        if (wanted.isEmpty()) {
            wanted = QStringLiteral("P8VC Game");
        }
        addDifference(QStringLiteral("game_title"), configured, wanted, configured == wanted);
    }

    // Publisher
    {
        QString configured = configuredString(QStringLiteral("game_publisher")).trimmed();
        if (configured.isEmpty()) {
            configured = QStringLiteral("P8VC");
        }
        QString wanted = runtime ? QStringLiteral("P8VC") : profile.publisher;
        if (wanted.trimmed().isEmpty()) {
            wanted = QStringLiteral("P8VC");
        }
        addDifference(QStringLiteral("game_publisher"), configured, wanted, configured == wanted);
    }

    // Internal title
    {
        QString configured = configuredString(QStringLiteral("game_internal_title")).trimmed();
        if (configured.isEmpty()) {
            configured = QStringLiteral("P8VCGame");
        }
        QString wanted = runtime ? QStringLiteral("P8VCRun") : profile.internalTitle;
        if (wanted.trimmed().isEmpty()) {
            wanted = QStringLiteral("P8VCGame");
        }
        // Compare exact stored strings, preserving case.
        addDifference(QStringLiteral("game_internal_title"), configured, wanted, configured == wanted);
    }

    // Product code
    {
        QString configured = configuredString(QStringLiteral("game_product_code")).trimmed();
        if (configured.isEmpty()) {
            configured = QStringLiteral("P8VG");
        }
        QString wanted = runtime
            ? QStringLiteral("P8VR")
            : normalizedProductValue(profile.productCode);
        if (wanted.isEmpty()) {
            wanted = QStringLiteral("P8VG");
        }
        const bool same = normalizedProductValue(configured) == normalizedProductValue(wanted);
        addDifference(QStringLiteral("game_product_code"), configured, wanted, same);
    }

    // Unique ID
    {
        QString configured = configuredString(QStringLiteral("game_unique_id")).trimmed();
        if (configured.isEmpty()) {
            configured = QStringLiteral("0xF8C73");
        }
        QString wanted = runtime
            ? QStringLiteral("0xF8C72")
            : normalizedUniqueValue(profile.uniqueId);
        if (wanted.isEmpty()) {
            wanted = QStringLiteral("0xF8C73");
        }
        const bool same = normalizedUniqueValue(configured) == normalizedUniqueValue(wanted);
        addDifference(QStringLiteral("game_unique_id"), configured, wanted, same);
    }

    // Custom icon
    {
        const QString configured = configuredString(QStringLiteral("game_icon"));
        const QString wanted = desiredMap.value(QStringLiteral("game_icon"));
        addDifference(QStringLiteral("game_icon"), configured, wanted, pathEquals(configured, wanted));
    }

    // Experimental VC banner candidate (legacy build trees default to off).
    {
        const QString raw = jsonOptionString(options, QStringLiteral("vc_candidate")).trimmed().toLower();
        const QString configured = (raw == QStringLiteral("true") || raw == QStringLiteral("1"))
            ? QStringLiteral("true")
            : QStringLiteral("false");
        const QString wanted = desiredMap.value(QStringLiteral("vc_candidate"));
        addDifference(QStringLiteral("vc_candidate"), configured, wanted, configured == wanted);
    }

    return lines;
}

void MesonDriver::importOptions(const QJsonObject& options, BuildProfile* profile) const
{
    if (!profile) {
        return;
    }

    const QString cart = jsonOptionString(options, QStringLiteral("cart")).trimmed();
    if (!cart.isEmpty()) {
        profile->cartPath = resolvePath(cart);
    }

    const QString menuIcons = jsonOptionString(options, QStringLiteral("menu_icons")).trimmed();
    profile->menuIconsDir = menuIcons.isEmpty() ? QString() : resolvePath(menuIcons);

    const QString menuAudio = jsonOptionString(options, QStringLiteral("menu_audio")).trimmed();
    profile->menuAudioDir = menuAudio.isEmpty() ? QString() : resolvePath(menuAudio);

    QString title = jsonOptionString(options, QStringLiteral("game_title")).trimmed();
    if (title.isEmpty()) {
        title = jsonOptionString(options, QStringLiteral("cia_title")).trimmed();
    }
    if (!title.isEmpty()) {
        profile->displayTitle = title;
    }

    const QString publisher = jsonOptionString(options, QStringLiteral("game_publisher")).trimmed();
    if (!publisher.isEmpty()) {
        profile->publisher = publisher;
    }

    const QString internalTitle = jsonOptionString(options, QStringLiteral("game_internal_title")).trimmed();
    if (!internalTitle.isEmpty()) {
        profile->internalTitle = internalTitle;
    }

    const QString productCode = jsonOptionString(options, QStringLiteral("game_product_code")).trimmed();
    if (!productCode.isEmpty()) {
        profile->productCode = normalizedProductValue(productCode);
    }

    const QString uniqueId = jsonOptionString(options, QStringLiteral("game_unique_id")).trimmed();
    if (!uniqueId.isEmpty()) {
        profile->uniqueId = normalizedUniqueValue(uniqueId);
    }

    const QString icon = jsonOptionString(options, QStringLiteral("game_icon")).trimmed();
    profile->customIconPath = icon.isEmpty() ? QString() : resolvePath(icon);

    const QString vcCandidate = jsonOptionString(options, QStringLiteral("vc_candidate")).trimmed().toLower();
    profile->vcCandidate = vcCandidate == QStringLiteral("true") || vcCandidate == QStringLiteral("1");

    if (profile->mode == PackageMode::StarfallRuntime) {
        // Starfall runtime identity is fixed regardless of imported options.
        profile->applyModeDefaults();
    }
}

std::optional<BuildProfile> MesonDriver::importProfile(const QString& buildDir,
                                                       const QString& baseProfileId) const
{
    const QString resolvedBuildDir = resolvePath(buildDir);
    if (!isMesonBuildDirectory(resolvedBuildDir)) {
        return std::nullopt;
    }
    const QString optionsDir = QDir::cleanPath(QDir(resolvedBuildDir).absoluteFilePath(QStringLiteral(".")));
    QString optionsError;
    const QJsonObject options = readBuildOptions(optionsDir, &optionsError);
    if (!optionsError.isEmpty()) {
        return std::nullopt;
    }

    const QString unique = normalizedUniqueValue(jsonOptionString(options, QStringLiteral("game_unique_id")));
    const QString internalTitle = jsonOptionString(options, QStringLiteral("game_internal_title")).trimmed();
    const QString product = normalizedProductValue(jsonOptionString(options, QStringLiteral("game_product_code")));
    const bool looksLikeRuntime = unique == QStringLiteral("0xF8C72")
        || internalTitle == QStringLiteral("P8VCRun")
        || product == QStringLiteral("P8VR");
    const PackageMode mode = looksLikeRuntime ? PackageMode::StarfallRuntime
                                              : PackageMode::SelectedCart;

    BuildProfile profile = BuildProfile::create(mode, baseProfileId);
    importOptions(options, &profile);
    profile.buildDir = resolvedBuildDir;
    return profile;
}

} // namespace p8vc
