#include "InputValidator.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QRegularExpression>

namespace p8vc {
namespace {

QString normalizeRoot(const QString& repoRoot)
{
    QString root = repoRoot.trimmed().isEmpty() ? QDir::currentPath() : repoRoot;
    if (!QDir::isAbsolutePath(root))
        root = QDir::current().absoluteFilePath(root);
    return QDir::cleanPath(root);
}

QString resolveAgainst(const QString& root, const QString& path)
{
    if (path.isEmpty())
        return QString();
    if (QDir::isAbsolutePath(path))
        return QDir::cleanPath(path);
    return QDir::cleanPath(QDir(root).filePath(path));
}

bool samePathOrSourceTree(const QString& left, const QString& right)
{
    const auto normalized = [](const QString& path) {
        QString clean = QDir::isAbsolutePath(path)
                            ? QDir::cleanPath(path)
                            : QDir::cleanPath(QDir::current().absoluteFilePath(path));
        const QString canonical = QFileInfo(path).canonicalFilePath();
        if (!canonical.isEmpty())
            clean = QDir::cleanPath(canonical);
        return clean;
    };
    return normalized(left) == normalized(right);
}

QString unescapeNinjaPath(const QString& escaped)
{
    QString out;
    out.reserve(escaped.size());
    for (int i = 0; i < escaped.size(); ++i) {
        const QChar c = escaped.at(i);
        if (c == QLatin1Char('$') && i + 1 < escaped.size()) {
            const QChar next = escaped.at(++i);
            if (next == QLatin1Char('$'))
                out.append(QLatin1Char('$'));
            else if (next == QLatin1Char(' '))
                out.append(QLatin1Char(' '));
            else if (next == QLatin1Char(':'))
                out.append(QLatin1Char(':'));
            else {
                out.append(QLatin1Char('$'));
                out.append(next);
            }
        } else {
            out.append(c);
        }
    }
    return out;
}

void validateWritableDirectoryPath(const QString& resolved,
                                   const QString& original,
                                   const QString& field,
                                   const QString& label,
                                   ValidationResult& result)
{
    const QFileInfo info(resolved);
    if (info.exists()) {
        if (!info.isDir()) {
            result.add(field, CheckSeverity::Error,
                       QStringLiteral("%1 path is a file, not a directory: %2").arg(label, original));
            return;
        }
        if (!info.isWritable()) {
            result.add(field, CheckSeverity::Error,
                       QStringLiteral("%1 is not writable: %2").arg(label, original));
        }
        return;
    }

    QString parent = QFileInfo(resolved).absolutePath();
    for (;;) {
        const QFileInfo parentInfo(parent);
        if (parentInfo.exists()) {
            if (!parentInfo.isDir()) {
                result.add(field, CheckSeverity::Error,
                           QStringLiteral("%1 has a parent path that is a file: %2")
                               .arg(label, original));
            } else if (!parentInfo.isWritable()) {
                result.add(field, CheckSeverity::Error,
                           QStringLiteral("Parent directory for %1 is not writable: %2")
                               .arg(label.toLower(), parent));
            }
            return;
        }
        const QString up = parentInfo.absolutePath();
        if (up == parent) {
            result.add(field, CheckSeverity::Error,
                       QStringLiteral("Could not find an existing parent directory for %1: %2")
                           .arg(label.toLower(), original));
            return;
        }
        parent = up;
    }
}

struct IconSpec {
    const char* name;
    int size;
    qint64 expectedBytes;
};

const IconSpec kMenuIcons[] = {
    { "icon_resume_00.bclim", 32, 1064 },
    { "icon_reset_00.bclim", 64, 4136 },
    { "icon_save_00.bclim", 64, 4136 },
};

const char* const kMenuAudioNames[] = {
    "menu_open.pcm",
    "menu_move.pcm",
    "menu_accept.pcm",
    "menu_back.pcm",
    "menu_dialog.pcm",
};

void addFieldCheck(ValidationResult& result,
                   const QString& field,
                   const QString& label,
                   const QString& reason)
{
    result.add(field, CheckSeverity::Error, QStringLiteral("%1 %2.").arg(label, reason));
}

} // namespace

QString checkSeverityToString(CheckSeverity severity)
{
    switch (severity) {
    case CheckSeverity::Info:
        return QStringLiteral("info");
    case CheckSeverity::Warning:
        return QStringLiteral("warning");
    case CheckSeverity::Error:
        return QStringLiteral("error");
    }
    return QStringLiteral("info");
}

bool ValidationResult::hasErrors() const
{
    for (const ValidationMessage& message : messages) {
        if (message.severity == CheckSeverity::Error)
            return true;
    }
    return false;
}

bool ValidationResult::hasWarnings() const
{
    for (const ValidationMessage& message : messages) {
        if (message.severity == CheckSeverity::Warning)
            return true;
    }
    return false;
}

QStringList ValidationResult::errors() const
{
    QStringList result;
    for (const ValidationMessage& message : messages) {
        if (message.severity == CheckSeverity::Error)
            result.append(message.message);
    }
    return result;
}

void ValidationResult::add(QString field, CheckSeverity severity, QString message)
{
    messages.push_back(ValidationMessage{ std::move(field), severity, std::move(message) });
}

bool MenuIconsValidation::ok() const
{
    for (const FileCheck& file : files) {
        if (!file.ok)
            return false;
    }
    return true;
}

bool MenuAudioValidation::ok() const
{
    for (const FileCheck& file : files) {
        if (!file.ok)
            return false;
    }
    return true;
}

InputValidator::InputValidator(const QString& repoRoot)
    : m_repoRoot(normalizeRoot(repoRoot))
{
}

QString InputValidator::repoRoot() const
{
    return m_repoRoot;
}

ValidationResult InputValidator::validate(const BuildProfile& profile,
                                          const QVector<BuildProfile>& existingProfiles) const
{
    ValidationResult result;
    const auto merge = [&result](const ValidationResult& part) {
        for (const ValidationMessage& message : part.messages)
            result.messages.push_back(message);
    };

    merge(validateProfileId(profile.id));
    merge(validateProfileName(profile.name));
    merge(validateCartridge(m_repoRoot, profile.cartPath));
    merge(validateDisplayTitle(profile.displayTitle));
    merge(validatePublisher(profile.publisher));
    merge(validateInternalTitle(profile.internalTitle));
    merge(validateProductCode(profile.productCode));
    merge(validateUniqueId(profile.uniqueId, profile.mode, existingProfiles, profile.id));
    merge(validateCustomIcon(m_repoRoot, profile.customIconPath));
    merge(validateMenuIcons(m_repoRoot, profile.menuIconsDir));
    merge(validateMenuAudio(m_repoRoot, profile.menuAudioDir));
    merge(validateOutputDirectory(m_repoRoot, profile.outputDir));
    merge(validateBuildDirectory(m_repoRoot, profile.buildDir));

    if (!profile.outputDir.trimmed().isEmpty() && !profile.buildDir.trimmed().isEmpty()) {
        const QString outputPath = resolveAgainst(m_repoRoot, profile.outputDir);
        const QString buildPath = resolveAgainst(m_repoRoot, profile.buildDir);
        if (outputPath == buildPath) {
            result.add(QStringLiteral("outputDir"), CheckSeverity::Warning,
                       QStringLiteral("Output directory is the same as the build directory; exports will be mixed with build files."));
        }
    }
    return result;
}

ValidationResult InputValidator::validateCartridge(const QString& repoRoot, const QString& cartPath)
{
    ValidationResult result;
    const QString root = normalizeRoot(repoRoot);
    if (cartPath.trimmed().isEmpty()) {
        result.add(QStringLiteral("cartPath"), CheckSeverity::Error,
                   QStringLiteral("A cartridge file is required."));
        return result;
    }

    const QString resolved = resolveAgainst(root, cartPath);
    const QFileInfo info(resolved);
    if (!info.exists()) {
        result.add(QStringLiteral("cartPath"), CheckSeverity::Error,
                   QStringLiteral("Cartridge file was not found: %1").arg(cartPath));
        return result;
    }
    if (!info.isFile()) {
        result.add(QStringLiteral("cartPath"), CheckSeverity::Error,
                   QStringLiteral("Cartridge path is not a regular file: %1").arg(cartPath));
        return result;
    }
    if (info.fileName().endsWith(QLatin1String(".png"), Qt::CaseInsensitive)) {
        result.add(QStringLiteral("cartPath"), CheckSeverity::Error,
                   QStringLiteral("PNG cartridge images are not supported. Use a text .p8 cartridge."));
        return result;
    }
    if (!info.isReadable()) {
        result.add(QStringLiteral("cartPath"), CheckSeverity::Error,
                   QStringLiteral("Cartridge file is not readable: %1").arg(cartPath));
        return result;
    }

    QFile file(resolved);
    if (!file.open(QIODevice::ReadOnly)) {
        result.add(QStringLiteral("cartPath"), CheckSeverity::Error,
                   QStringLiteral("Could not open cartridge file %1: %2")
                       .arg(cartPath, file.errorString()));
        return result;
    }
    const QByteArray data = file.readAll();
    const bool readFailed = file.error() != QFileDevice::NoError;
    const QString readError = file.errorString();
    file.close();
    if (readFailed) {
        result.add(QStringLiteral("cartPath"), CheckSeverity::Error,
                   QStringLiteral("Could not read cartridge file %1: %2").arg(cartPath, readError));
        return result;
    }

    static const QByteArray pngMagic = QByteArray::fromHex("89504e470d0a1a0a");
    if (data.startsWith(pngMagic)) {
        result.add(QStringLiteral("cartPath"), CheckSeverity::Error,
                   QStringLiteral("PNG cartridge data is not supported. Use a text .p8 cartridge."));
        return result;
    }
    if (!info.fileName().endsWith(QLatin1String(".p8"), Qt::CaseInsensitive)) {
        result.add(QStringLiteral("cartPath"), CheckSeverity::Error,
                   QStringLiteral("Text cartridges must use the .p8 extension: %1").arg(cartPath));
        return result;
    }
    if (data.isEmpty()) {
        result.add(QStringLiteral("cartPath"), CheckSeverity::Error,
                   QStringLiteral("Cartridge file is empty: %1").arg(cartPath));
        return result;
    }

    const QString text = QString::fromUtf8(data);
    static const QRegularExpression luaSection(QStringLiteral("^__lua__[ \\t]*\\r?$"),
                                               QRegularExpression::MultilineOption);
    if (!luaSection.match(text).hasMatch()) {
        result.add(QStringLiteral("cartPath"), CheckSeverity::Error,
                   QStringLiteral("Cartridge must be a PICO-8 text cartridge with a __lua__ section header."));
    }
    return result;
}

ValidationResult InputValidator::validateDisplayTitle(const QString& displayTitle)
{
    ValidationResult result;
    QString reason;
    if (!BuildProfile::checkDisplayTitle(displayTitle, &reason))
        addFieldCheck(result, QStringLiteral("displayTitle"), QStringLiteral("Display title"), reason);
    return result;
}

ValidationResult InputValidator::validatePublisher(const QString& publisher)
{
    ValidationResult result;
    QString reason;
    if (!BuildProfile::checkPublisher(publisher, &reason))
        addFieldCheck(result, QStringLiteral("publisher"), QStringLiteral("Publisher"), reason);
    return result;
}

ValidationResult InputValidator::validateInternalTitle(const QString& internalTitle)
{
    ValidationResult result;
    QString reason;
    if (!BuildProfile::checkInternalTitle(internalTitle, &reason)) {
        addFieldCheck(result, QStringLiteral("internalTitle"), QStringLiteral("Internal title"), reason);
    }
    return result;
}

ValidationResult InputValidator::validateProductCode(const QString& productCode)
{
    ValidationResult result;
    QString reason;
    if (!BuildProfile::checkProductCode(productCode, &reason))
        addFieldCheck(result, QStringLiteral("productCode"), QStringLiteral("Product code"), reason);
    return result;
}

ValidationResult InputValidator::validateUniqueId(const QString& uniqueId,
                                                  PackageMode mode,
                                                  const QVector<BuildProfile>& existingProfiles,
                                                  const QString& currentProfileId)
{
    ValidationResult result;
    bool ok = false;
    const QString normalized = BuildProfile::normalizeUniqueId(uniqueId, &ok);
    if (!ok) {
        result.add(QStringLiteral("uniqueId"), CheckSeverity::Error,
                   QStringLiteral("Unique ID must be a hex value from 0x00000 to 0xFFFFF (for example 0xF8C73)."));
        return result;
    }
    bool parsedOk = false;
    const quint32 value = BuildProfile::parseUniqueId(normalized, &parsedOk);
    if (!parsedOk) {
        result.add(QStringLiteral("uniqueId"), CheckSeverity::Error,
                   QStringLiteral("Unique ID could not be parsed."));
        return result;
    }

    if (value == BuildProfile::kCounterUniqueId) {
        result.add(QStringLiteral("uniqueId"), CheckSeverity::Error,
                   QStringLiteral("Unique ID 0xF8C71 is reserved for the Starfall restore counter."));
        return result;
    }
    if (value == BuildProfile::kStarfallUniqueId) {
        if (mode != PackageMode::StarfallRuntime) {
            result.add(QStringLiteral("uniqueId"), CheckSeverity::Error,
                       QStringLiteral("Unique ID 0xF8C72 is reserved for the P8VC Starfall runtime profile."));
            return result;
        }
    } else if (value == BuildProfile::kSharedGameUniqueId) {
        result.add(QStringLiteral("uniqueId"), CheckSeverity::Warning,
                   QStringLiteral("Unique ID 0xF8C73 is the shared selected-game slot and may collide with other installed games."));
    }

    for (const BuildProfile& existing : existingProfiles) {
        if (!currentProfileId.isEmpty() && existing.id == currentProfileId)
            continue;
        bool existingOk = false;
        const quint32 existingValue = BuildProfile::parseUniqueId(existing.uniqueId, &existingOk);
        if (!existingOk || existingValue != value)
            continue;
        const QString label = existing.name.trimmed().isEmpty() ? existing.id : existing.name;
        result.add(QStringLiteral("uniqueId"), CheckSeverity::Warning,
                   QStringLiteral("Unique ID %1 is also used by profile \"%2\".").arg(normalized, label));
    }
    return result;
}

ValidationResult InputValidator::validateCustomIcon(const QString& repoRoot, const QString& customIconPath)
{
    ValidationResult result;
    if (customIconPath.trimmed().isEmpty())
        return result;

    const QString root = normalizeRoot(repoRoot);
    const QString resolved = resolveAgainst(root, customIconPath);
    const QFileInfo info(resolved);
    if (!info.exists() || !info.isFile()) {
        result.add(QStringLiteral("customIconPath"), CheckSeverity::Error,
                   QStringLiteral("Custom icon file was not found or is not a regular file: %1")
                       .arg(customIconPath));
        return result;
    }
    if (!info.isReadable()) {
        result.add(QStringLiteral("customIconPath"), CheckSeverity::Error,
                   QStringLiteral("Custom icon file is not readable: %1").arg(customIconPath));
        return result;
    }
    const QImage image(resolved);
    if (image.isNull()) {
        result.add(QStringLiteral("customIconPath"), CheckSeverity::Error,
                   QStringLiteral("Custom icon could not be decoded as an image: %1").arg(customIconPath));
        return result;
    }
    if (image.width() != 48 || image.height() != 48) {
        result.add(QStringLiteral("customIconPath"), CheckSeverity::Warning,
                   QStringLiteral("Custom icon is %1x%2; it will be normalized to 48x48.")
                       .arg(image.width())
                       .arg(image.height()));
    }
    return result;
}

MenuIconsValidation InputValidator::inspectMenuIcons(const QString& repoRoot, const QString& menuIconsDir)
{
    MenuIconsValidation validation;
    if (menuIconsDir.trimmed().isEmpty())
        return validation;

    const QString root = normalizeRoot(repoRoot);
    const QString resolved = resolveAgainst(root, menuIconsDir);
    const QFileInfo dirInfo(resolved);
    const bool directoryUsable = dirInfo.exists() && dirInfo.isDir() && dirInfo.isReadable();
    QString directoryIssue;
    if (!dirInfo.exists())
        directoryIssue = QStringLiteral("Menu icons directory does not exist.");
    else if (!dirInfo.isDir())
        directoryIssue = QStringLiteral("Menu icons path is not a directory.");
    else if (!dirInfo.isReadable())
        directoryIssue = QStringLiteral("Menu icons directory is not readable.");

    for (const IconSpec& spec : kMenuIcons) {
        FileCheck check;
        check.name = QString::fromLatin1(spec.name);
        check.path = QDir(resolved).filePath(check.name);
        if (!directoryUsable) {
            check.ok = false;
            check.detail = directoryIssue;
            validation.files.append(check);
            continue;
        }

        const QFileInfo info(check.path);
        if (!info.exists()) {
            check.detail = QStringLiteral("Missing required BCLIM file.");
            validation.files.append(check);
            continue;
        }
        if (!info.isFile()) {
            check.detail = QStringLiteral("Not a regular file.");
            validation.files.append(check);
            continue;
        }
        if (!info.isReadable()) {
            check.detail = QStringLiteral("File is not readable.");
            validation.files.append(check);
            continue;
        }
        if (info.size() != spec.expectedBytes) {
            check.detail = QStringLiteral("Expected %1 bytes for a %2x%2 LA4 BCLIM, found %3 bytes.")
                               .arg(spec.expectedBytes)
                               .arg(spec.size)
                               .arg(info.size());
            validation.files.append(check);
            continue;
        }

        QFile file(check.path);
        if (!file.open(QIODevice::ReadOnly)) {
            check.detail = QStringLiteral("Could not open file: %1").arg(file.errorString());
            validation.files.append(check);
            continue;
        }
        const bool seekOk = file.seek(static_cast<qint64>(spec.size) * spec.size);
        const QByteArray footer = seekOk ? file.read(40) : QByteArray();
        file.close();
        if (!seekOk || footer.size() != 40) {
            check.detail = QStringLiteral("Could not read the 40-byte BCLIM footer.");
            validation.files.append(check);
            continue;
        }

        const auto byteAt = [&footer](int index) {
            return static_cast<unsigned char>(footer.at(index));
        };
        const bool magicOk = footer.left(4) == QByteArrayLiteral("CLIM");
        const bool dimsOk = byteAt(28) == spec.size && byteAt(30) == spec.size;
        const bool formatOk = byteAt(32) == 2;
        if (magicOk && dimsOk && formatOk) {
            check.ok = true;
            check.detail = QStringLiteral("%1x%1 LA4 BCLIM, %2 bytes.")
                               .arg(spec.size)
                               .arg(spec.expectedBytes);
        } else {
            QStringList issues;
            if (!magicOk)
                issues.append(QStringLiteral("footer magic is not CLIM"));
            if (!dimsOk) {
                issues.append(QStringLiteral("footer dimensions are %1x%2 (expected %3x%3)")
                                  .arg(byteAt(28))
                                  .arg(byteAt(30))
                                  .arg(spec.size));
            }
            if (!formatOk) {
                issues.append(QStringLiteral("footer format byte is %1 (expected 2 for LA4)")
                                  .arg(byteAt(32)));
            }
            check.detail = QStringLiteral("Invalid BCLIM: %1.").arg(issues.join(QStringLiteral("; ")));
        }
        validation.files.append(check);
    }
    return validation;
}

MenuAudioValidation InputValidator::inspectMenuAudio(const QString& repoRoot, const QString& menuAudioDir)
{
    MenuAudioValidation validation;
    if (menuAudioDir.trimmed().isEmpty())
        return validation;

    const QString root = normalizeRoot(repoRoot);
    const QString resolved = resolveAgainst(root, menuAudioDir);
    const QFileInfo dirInfo(resolved);
    const bool directoryUsable = dirInfo.exists() && dirInfo.isDir() && dirInfo.isReadable();
    QString directoryIssue;
    if (!dirInfo.exists())
        directoryIssue = QStringLiteral("Menu audio directory does not exist.");
    else if (!dirInfo.isDir())
        directoryIssue = QStringLiteral("Menu audio path is not a directory.");
    else if (!dirInfo.isReadable())
        directoryIssue = QStringLiteral("Menu audio directory is not readable.");

    for (const char* rawName : kMenuAudioNames) {
        FileCheck check;
        check.name = QString::fromLatin1(rawName);
        check.path = QDir(resolved).filePath(check.name);
        if (!directoryUsable) {
            check.ok = false;
            check.detail = directoryIssue;
            validation.files.append(check);
            continue;
        }

        const QFileInfo info(check.path);
        if (!info.exists()) {
            check.detail = QStringLiteral("Missing required PCM file.");
            validation.files.append(check);
            continue;
        }
        if (!info.isFile()) {
            check.detail = QStringLiteral("Not a regular file.");
            validation.files.append(check);
            continue;
        }
        if (!info.isReadable()) {
            check.detail = QStringLiteral("File is not readable.");
            validation.files.append(check);
            continue;
        }

        const qint64 size = info.size();
        QStringList issues;
        if (size <= 0)
            issues.append(QStringLiteral("file is empty (%1 bytes)").arg(size));
        if (size % 2 != 0)
            issues.append(QStringLiteral("byte length %1 is not even").arg(size));
        if (size > 128000)
            issues.append(QStringLiteral("size %1 exceeds the 128000-byte limit").arg(size));
        if (!issues.isEmpty()) {
            check.detail = QStringLiteral("Invalid PCM: %1.").arg(issues.join(QStringLiteral("; ")));
        } else {
            check.ok = true;
            check.detail = QStringLiteral("%1 bytes, even length within 128000-byte limit.").arg(size);
        }
        validation.files.append(check);
    }
    return validation;
}

ValidationResult InputValidator::validateMenuIcons(const QString& repoRoot, const QString& menuIconsDir)
{
    ValidationResult result;
    if (menuIconsDir.trimmed().isEmpty())
        return result;
    const MenuIconsValidation inspection = inspectMenuIcons(repoRoot, menuIconsDir);
    for (const FileCheck& file : inspection.files) {
        if (!file.ok) {
            result.add(QStringLiteral("menuIconsDir"), CheckSeverity::Error,
                       QStringLiteral("Menu icon %1: %2").arg(file.name, file.detail));
        }
    }
    return result;
}

ValidationResult InputValidator::validateMenuAudio(const QString& repoRoot, const QString& menuAudioDir)
{
    ValidationResult result;
    if (menuAudioDir.trimmed().isEmpty())
        return result;
    const MenuAudioValidation inspection = inspectMenuAudio(repoRoot, menuAudioDir);
    for (const FileCheck& file : inspection.files) {
        if (!file.ok) {
            result.add(QStringLiteral("menuAudioDir"), CheckSeverity::Error,
                       QStringLiteral("Menu audio %1: %2").arg(file.name, file.detail));
        }
    }
    return result;
}

ValidationResult InputValidator::validateOutputDirectory(const QString& repoRoot, const QString& outputDir)
{
    ValidationResult result;
    const QString root = normalizeRoot(repoRoot);
    if (outputDir.trimmed().isEmpty()) {
        result.add(QStringLiteral("outputDir"), CheckSeverity::Error,
                   QStringLiteral("An output directory is required."));
        return result;
    }
    const QString resolved = resolveAgainst(root, outputDir);
    validateWritableDirectoryPath(resolved, outputDir, QStringLiteral("outputDir"),
                                  QStringLiteral("Output directory"), result);
    return result;
}

ValidationResult InputValidator::validateBuildDirectory(const QString& repoRoot, const QString& buildDir)
{
    ValidationResult result;
    if (buildDir.trimmed().isEmpty())
        return result;

    const QString root = normalizeRoot(repoRoot);
    const QString resolved = resolveAgainst(root, buildDir);
    const QFileInfo info(resolved);
    if (!info.exists()) {
        validateWritableDirectoryPath(resolved, buildDir, QStringLiteral("buildDir"),
                                      QStringLiteral("Build directory"), result);
        return result;
    }
    if (!info.isDir()) {
        result.add(QStringLiteral("buildDir"), CheckSeverity::Error,
                   QStringLiteral("Build path is a file, not a directory: %1").arg(buildDir));
        return result;
    }

    const QString buildNinjaPath = QDir(resolved).filePath(QStringLiteral("build.ninja"));
    const QFileInfo ninjaInfo(buildNinjaPath);
    if (!ninjaInfo.exists() || !ninjaInfo.isFile() || !ninjaInfo.isReadable()) {
        result.add(QStringLiteral("buildDir"), CheckSeverity::Error,
                   QStringLiteral("Existing build directory is not a Meson build tree (missing build.ninja): %1")
                       .arg(buildDir));
        return result;
    }

    const QString projectInfoPath = QDir(resolved).filePath(QStringLiteral("meson-info/intro-projectinfo.json"));
    QFile projectFile(projectInfoPath);
    if (!projectFile.exists() || !projectFile.open(QIODevice::ReadOnly)) {
        result.add(QStringLiteral("buildDir"), CheckSeverity::Error,
                   QStringLiteral("Existing build directory is missing Meson introspection data (meson-info/intro-projectinfo.json): %1")
                       .arg(buildDir));
        return result;
    }
    const QByteArray projectBytes = projectFile.readAll();
    projectFile.close();
    QJsonParseError parseError;
    const QJsonDocument projectDoc = QJsonDocument::fromJson(projectBytes, &parseError);
    if (parseError.error != QJsonParseError::NoError || !projectDoc.isObject()) {
        result.add(QStringLiteral("buildDir"), CheckSeverity::Error,
                   QStringLiteral("Could not read Meson project info for build directory %1.").arg(buildDir));
        return result;
    }
    const QString descriptiveName = projectDoc.object().value(QStringLiteral("descriptive_name")).toString();
    if (descriptiveName != QLatin1String("pico8-virtual-console")) {
        result.add(QStringLiteral("buildDir"), CheckSeverity::Error,
                   QStringLiteral("Build directory belongs to a different Meson project (%1), expected pico8-virtual-console.")
                       .arg(descriptiveName.isEmpty() ? QStringLiteral("unknown") : descriptiveName));
        return result;
    }

    bool sourceRootKnown = false;
    QString sourceRoot;
    const QString mesonInfoPath = QDir(resolved).filePath(QStringLiteral("meson-info/meson-info.json"));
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
            if (!source.isEmpty()) {
                sourceRoot = source;
                sourceRootKnown = true;
            }
        }
    }
    if (!sourceRootKnown) {
        QFile ninjaFile(buildNinjaPath);
        if (ninjaFile.open(QIODevice::ReadOnly)) {
            const QString ninjaText = QString::fromUtf8(ninjaFile.readAll());
            ninjaFile.close();
            const QRegularExpression regenerate(
                QStringLiteral("--internal\\s+regenerate\\s+(.+?)\\s+\\."));
            const QRegularExpressionMatch match = regenerate.match(ninjaText);
            if (match.hasMatch()) {
                sourceRoot = unescapeNinjaPath(match.captured(1).trimmed());
                sourceRootKnown = !sourceRoot.isEmpty();
            }
        }
    }
    if (!sourceRootKnown) {
        result.add(QStringLiteral("buildDir"), CheckSeverity::Error,
                   QStringLiteral("Could not determine the source tree for existing build directory: %1")
                       .arg(buildDir));
        return result;
    }
    if (!samePathOrSourceTree(sourceRoot, root)) {
        result.add(QStringLiteral("buildDir"), CheckSeverity::Error,
                   QStringLiteral("Build directory was configured from a different source tree (%1), expected %2.")
                       .arg(sourceRoot, root));
    }
    return result;
}

ValidationResult InputValidator::validateProfileId(const QString& id)
{
    ValidationResult result;
    if (id.trimmed().isEmpty()) {
        result.add(QStringLiteral("id"), CheckSeverity::Error,
                   QStringLiteral("Profile ID is required."));
        return result;
    }
    if (id == QLatin1String(".") || id == QLatin1String("..")) {
        result.add(QStringLiteral("id"), CheckSeverity::Error,
                   QStringLiteral("Profile ID must not be '.' or '..'."));
        return result;
    }
    for (const QChar c : id) {
        if (c == QLatin1Char('/') || c == QLatin1Char('\\') || c.unicode() < 0x20 || c.unicode() == 0x7F) {
            result.add(QStringLiteral("id"), CheckSeverity::Error,
                       QStringLiteral("Profile ID must not contain path separators or control characters."));
            return result;
        }
    }
    return result;
}

ValidationResult InputValidator::validateProfileName(const QString& name)
{
    ValidationResult result;
    if (name.trimmed().isEmpty()) {
        result.add(QStringLiteral("name"), CheckSeverity::Error,
                   QStringLiteral("Profile name is required."));
        return result;
    }
    QString reason;
    if (!BuildProfile::checkPrintableText(name, &reason))
        addFieldCheck(result, QStringLiteral("name"), QStringLiteral("Profile name"), reason);
    return result;
}

QString InputValidator::stripProductCodePrefix(const QString& productCode)
{
    return BuildProfile::stripProductCodePrefix(productCode);
}

QString InputValidator::canonicalUniqueId(quint32 uniqueId)
{
    return QString::asprintf("0x%05X", uniqueId & 0xFFFFFu);
}

} // namespace p8vc
