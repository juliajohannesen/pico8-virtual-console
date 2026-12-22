#include "ArtifactExporter.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QTemporaryFile>
#include <QUuid>

#if defined(Q_OS_UNIX)
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace p8vc {
namespace {

bool isAsciiAlnum(QChar c)
{
    const ushort u = c.unicode();
    return (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9');
}

bool isForbiddenFileNameChar(QChar c)
{
    const ushort u = c.unicode();
    if (u < 0x20 || u == 0x7F)
        return true;
    switch (u) {
    case '/':
    case '\\':
    case ':':
    case '*':
    case '?':
    case '"':
    case '<':
    case '>':
    case '|':
        return true;
    default:
        return false;
    }
}

QString sanitizeBaseName(const QString& input)
{
    QString out;
    out.reserve(input.size());
    for (int i = 0; i < input.size(); ++i) {
        const QChar c = input.at(i);
        if (c.isHighSurrogate()) {
            if (i + 1 < input.size() && input.at(i + 1).isLowSurrogate()) {
                out.append(c);
                out.append(input.at(++i));
            } else if (!out.endsWith(QLatin1Char('-'))) {
                out.append(QLatin1Char('-'));
            }
            continue;
        }
        if (c.isLowSurrogate()) {
            if (!out.endsWith(QLatin1Char('-')))
                out.append(QLatin1Char('-'));
            continue;
        }
        if (isForbiddenFileNameChar(c)) {
            if (!out.isEmpty() && !out.endsWith(QLatin1Char('-')))
                out.append(QLatin1Char('-'));
            continue;
        }
        if (c.isSpace()) {
            if (!out.isEmpty() && !out.endsWith(QLatin1Char(' ')))
                out.append(QLatin1Char(' '));
            continue;
        }
        out.append(c);
    }

    while (out.contains(QLatin1String("..")))
        out.replace(QLatin1String(".."), QLatin1String("-"));
    const auto trimEdges = [](QString& value) {
        while (!value.isEmpty()
               && (value.front() == QLatin1Char(' ') || value.front() == QLatin1Char('.')
                   || value.front() == QLatin1Char('-')))
            value.remove(0, 1);
        while (!value.isEmpty()
               && (value.back() == QLatin1Char(' ') || value.back() == QLatin1Char('.')
                   || value.back() == QLatin1Char('-')))
            value.chop(1);
    };
    trimEdges(out);

    // Keep the base safely below common filesystem NAME_MAX limits even for
    // multi-byte Unicode titles, without splitting a surrogate pair.
    constexpr int kMaxBaseBytes = 180;
    if (out.toUtf8().size() > kMaxBaseBytes) {
        QString limited;
        int usedBytes = 0;
        for (int i = 0; i < out.size();) {
            const int step = (out.at(i).isHighSurrogate() && i + 1 < out.size()
                              && out.at(i + 1).isLowSurrogate())
                                 ? 2
                                 : 1;
            const QString part = out.mid(i, step);
            const int partBytes = part.toUtf8().size();
            if (usedBytes + partBytes > kMaxBaseBytes)
                break;
            limited.append(part);
            usedBytes += partBytes;
            i += step;
        }
        out = limited;
        trimEdges(out);
    }

    if (out == QLatin1String(".") || out == QLatin1String(".."))
        return QString();
    return out;
}

QString sanitizedExtension(const QString& extension)
{
    QString ext = extension.trimmed();
    while (ext.startsWith(QLatin1Char('.')))
        ext.remove(0, 1);
    QString safe;
    for (const QChar c : ext) {
        if (isAsciiAlnum(c) || c == QLatin1Char('-') || c == QLatin1Char('_'))
            safe.append(c.toLower());
    }
    return safe;
}

QString fallbackFileName(const QString& kind, const QString& sourcePath)
{
    QString ext = sanitizedExtension(kind);
    if (ext.isEmpty())
        ext = sanitizedExtension(QFileInfo(sourcePath).suffix());
    if (ext.isEmpty())
        ext = QStringLiteral("bin");
    return QStringLiteral("p8vc-game.") + ext;
}

QString sanitizeProvidedFileName(const QString& rawName,
                                 const QString& kind,
                                 const QString& sourcePath)
{
    if (ArtifactExporter::isSafeExportName(rawName))
        return rawName;

    QString name = rawName;
    const int lastSlash = qMax(name.lastIndexOf(QLatin1Char('/')),
                               name.lastIndexOf(QLatin1Char('\\')));
    if (lastSlash >= 0)
        name = name.mid(lastSlash + 1);

    const int dot = name.lastIndexOf(QLatin1Char('.'));
    QString base = dot > 0 ? name.left(dot) : name;
    QString ext = dot > 0 ? sanitizedExtension(name.mid(dot + 1)) : QString();

    QString safeBase = sanitizeBaseName(base);
    if (safeBase.isEmpty())
        safeBase = QStringLiteral("p8vc-game");
    if (ext.isEmpty()) {
        ext = sanitizedExtension(kind);
        if (ext.isEmpty())
            ext = sanitizedExtension(QFileInfo(sourcePath).suffix());
        if (ext.isEmpty())
            ext = QStringLiteral("bin");
    }

    QString candidate = safeBase + QLatin1Char('.') + ext;
    if (!ArtifactExporter::isSafeExportName(candidate))
        candidate = fallbackFileName(kind, sourcePath);
    return candidate;
}

QString deriveArtifactFileName(const PackagedArtifact& artifact)
{
    if (!artifact.fileName.trimmed().isEmpty()) {
        return sanitizeProvidedFileName(artifact.fileName.trimmed(),
                                        artifact.kind,
                                        artifact.sourcePath);
    }
    return fallbackFileName(artifact.kind, artifact.sourcePath);
}

QString makeTempPath(const QString& directory, const QString& prefix)
{
    return QDir(directory).filePath(prefix + QStringLiteral("XXXXXX"));
}

#if defined(Q_OS_UNIX)
mode_t defaultFileMode()
{
    const mode_t mask = ::umask(0);
    ::umask(mask);
    return static_cast<mode_t>(0666) & ~mask;
}
#endif

} // namespace

bool ArtifactExporter::isSafeExportName(const QString& fileName)
{
    if (fileName.isEmpty() || fileName == QLatin1String(".") || fileName == QLatin1String(".."))
        return false;
    if (fileName.toUtf8().size() > 240)
        return false;
    if (fileName.startsWith(QLatin1Char(' ')) || fileName.endsWith(QLatin1Char(' ')))
        return false;
    if (fileName.startsWith(QLatin1Char('.')) || fileName.endsWith(QLatin1Char('.')))
        return false;
    for (int i = 0; i < fileName.size(); ++i) {
        const QChar c = fileName.at(i);
        if (c.isHighSurrogate()) {
            if (i + 1 >= fileName.size() || !fileName.at(i + 1).isLowSurrogate())
                return false;
            ++i;
            continue;
        }
        if (c.isLowSurrogate())
            return false;
        if (isForbiddenFileNameChar(c))
            return false;
    }
    return true;
}

QString ArtifactExporter::suggestedFileName(const BuildProfile& profile, const QString& extension)
{
    QString base = sanitizeBaseName(profile.displayTitle);
    if (base.isEmpty())
        base = QStringLiteral("p8vc-game");
    const QString ext = sanitizedExtension(extension);
    if (ext.isEmpty())
        return base;
    return base + QLatin1Char('.') + ext;
}

ExportResult ArtifactExporter::exportArtifacts(const QVector<PackagedArtifact>& artifacts,
                                               const QString& outputDir,
                                               bool overwriteExisting)
{
    ExportResult result;
    if (artifacts.isEmpty()) {
        result.error = QStringLiteral("No artifacts were provided for export.");
        return result;
    }
    if (outputDir.trimmed().isEmpty()) {
        result.error = QStringLiteral("An output directory is required.");
        return result;
    }

    const QString targetDir = QDir::cleanPath(QDir(outputDir).absolutePath());
    const QFileInfo targetInfo(targetDir);
    if (targetInfo.exists() && !targetInfo.isDir()) {
        result.error = QStringLiteral("Output path is not a directory: %1").arg(targetDir);
        return result;
    }

    struct Prepared {
        PackagedArtifact artifact;
        QString sourcePath;
        QString safeName;
        QString destination;
        qint64 sourceSize = 0;
    };
    QVector<Prepared> prepared;
    prepared.reserve(artifacts.size());
    QSet<QString> seenNames;

    // Validate all sources and names before touching the output directory.
    for (const PackagedArtifact& artifact : artifacts) {
        Prepared item;
        item.artifact = artifact;
        if (artifact.sourcePath.trimmed().isEmpty()) {
            result.error = QStringLiteral("Artifact source path is empty.");
            return result;
        }
        const QFileInfo sourceInfo(QFileInfo(artifact.sourcePath).absoluteFilePath());
        item.sourcePath = QDir::cleanPath(sourceInfo.absoluteFilePath());
        if (!sourceInfo.exists() || !sourceInfo.isFile()) {
            result.error = QStringLiteral("Artifact source does not exist or is not a regular file: %1")
                               .arg(artifact.sourcePath);
            return result;
        }
        if (!sourceInfo.isReadable()) {
            result.error = QStringLiteral("Artifact source is not readable: %1").arg(artifact.sourcePath);
            return result;
        }
        item.sourceSize = sourceInfo.size();
        if (item.sourceSize <= 0) {
            result.error = QStringLiteral("Artifact source is empty: %1").arg(artifact.sourcePath);
            return result;
        }
        item.safeName = deriveArtifactFileName(artifact);
        if (!isSafeExportName(item.safeName)) {
            result.error = QStringLiteral("Could not derive a safe export file name from '%1'.")
                               .arg(artifact.fileName);
            return result;
        }
        if (seenNames.contains(item.safeName)) {
            result.error = QStringLiteral("Multiple artifacts would export to the same file name: %1")
                               .arg(item.safeName);
            return result;
        }
        seenNames.insert(item.safeName);
        item.destination = QDir(targetDir).filePath(item.safeName);
        prepared.append(item);
    }

    // Check destination collisions without creating or modifying anything.
    for (const Prepared& item : prepared) {
        const QFileInfo destinationInfo(item.destination);
        if (!destinationInfo.exists() && !destinationInfo.isSymLink())
            continue;
        if (destinationInfo.isDir()) {
            result.error = QStringLiteral("Output destination is a directory: %1").arg(item.destination);
            return result;
        }
        if (!overwriteExisting) {
            result.requiresOverwrite = true;
            result.error = QStringLiteral("Output file already exists: %1").arg(item.destination);
            return result;
        }
    }

    bool createdOutputDir = false;
    if (!QFileInfo::exists(targetDir)) {
        if (!QDir().mkpath(targetDir)) {
            result.error = QStringLiteral("Could not create output directory: %1").arg(targetDir);
            return result;
        }
        createdOutputDir = true;
    }
    const QFileInfo createdInfo(targetDir);
    if (!createdInfo.isDir()) {
        if (createdOutputDir)
            QDir().rmdir(targetDir);
        result.error = QStringLiteral("Output path is not a directory: %1").arg(targetDir);
        return result;
    }
    if (!createdInfo.isWritable()) {
        if (createdOutputDir)
            QDir().rmdir(targetDir);
        result.error = QStringLiteral("Output directory is not writable: %1").arg(targetDir);
        return result;
    }

    // Phase 1: copy every source to a temporary file in the destination directory.
    QVector<QString> tempPaths(prepared.size());
    QVector<qint64> copiedSizes(prepared.size(), 0);
    const auto cleanupTemps = [&tempPaths]() {
        for (const QString& path : tempPaths) {
            if (!path.isEmpty())
                QFile::remove(path);
        }
    };
    const auto failCleanup = [&]() {
        cleanupTemps();
        if (createdOutputDir)
            QDir().rmdir(targetDir);
    };

    for (int i = 0; i < prepared.size(); ++i) {
        const Prepared& item = prepared.at(i);
        QFile source(item.sourcePath);
        if (!source.open(QIODevice::ReadOnly)) {
            failCleanup();
            result.error = QStringLiteral("Could not open artifact source %1: %2")
                               .arg(item.sourcePath, source.errorString());
            return result;
        }
        QTemporaryFile temp(makeTempPath(targetDir, QStringLiteral(".p8vc-export-")));
        temp.setAutoRemove(false);
        if (!temp.open()) {
            const QString openError = temp.errorString();
            source.close();
            failCleanup();
            result.error = QStringLiteral("Could not create temporary export file in %1: %2")
                               .arg(targetDir, openError);
            return result;
        }
        tempPaths[i] = temp.fileName();

        QString copyError;
        qint64 total = 0;
        while (!source.atEnd()) {
            const QByteArray chunk = source.read(1024 * 1024);
            if (chunk.isEmpty() && source.error() != QFileDevice::NoError) {
                copyError = QStringLiteral("Could not read artifact source %1: %2")
                                .arg(item.sourcePath, source.errorString());
                break;
            }
            if (temp.write(chunk) != chunk.size()) {
                copyError = QStringLiteral("Could not write temporary export file for %1: %2")
                                .arg(item.sourcePath, temp.errorString());
                break;
            }
            total += chunk.size();
        }
        if (copyError.isEmpty() && source.error() != QFileDevice::NoError) {
            copyError = QStringLiteral("Could not read artifact source %1: %2")
                            .arg(item.sourcePath, source.errorString());
        }
        if (copyError.isEmpty() && total <= 0) {
            copyError = QStringLiteral("Artifact source is empty: %1").arg(item.sourcePath);
        }
        if (copyError.isEmpty() && !temp.flush()) {
            copyError = QStringLiteral("Could not flush temporary export file for %1: %2")
                            .arg(item.sourcePath, temp.errorString());
        }
        if (copyError.isEmpty()) {
#if defined(Q_OS_UNIX)
            const int fd = static_cast<int>(temp.handle());
            if (fd >= 0) {
                ::fchmod(fd, defaultFileMode());
                ::fsync(fd);
            }
#endif
        }
        temp.close();
        source.close();
        if (!copyError.isEmpty()) {
            failCleanup();
            result.error = copyError;
            return result;
        }
        copiedSizes[i] = total;
    }

    // Phase 2: move existing outputs aside so a failure can restore all of them.
    struct Backup {
        QString destination;
        QString backupPath;
        bool hadOriginal = false;
    };
    QVector<Backup> backups(prepared.size());
    const auto restoreBackups = [&backups, &prepared](int upTo) {
        for (int j = 0; j < upTo; ++j) {
            if (!backups[j].hadOriginal)
                continue;
            QFile::remove(prepared[j].destination);
            QFile::rename(backups[j].backupPath, prepared[j].destination);
        }
    };
    for (int i = 0; i < prepared.size(); ++i) {
        Backup& backup = backups[i];
        backup.destination = prepared.at(i).destination;
        const QFileInfo existingInfo(backup.destination);
        if (!existingInfo.exists() && !existingInfo.isSymLink())
            continue;
        const QString backupPath = QDir(targetDir).filePath(
            QStringLiteral(".p8vc-backup-%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces)));
        if (!QFile::rename(backup.destination, backupPath)) {
            restoreBackups(i);
            failCleanup();
            result.error = QStringLiteral("Could not replace existing output file: %1")
                               .arg(backup.destination);
            return result;
        }
        backup.backupPath = backupPath;
        backup.hadOriginal = true;
    }

    // Phase 3: atomically rename each temporary file into place.
    int installed = 0;
    for (int i = 0; i < prepared.size(); ++i) {
        if (!QFile::rename(tempPaths.at(i), prepared.at(i).destination)) {
            for (int j = 0; j < installed; ++j)
                QFile::remove(prepared.at(j).destination);
            restoreBackups(prepared.size());
            failCleanup();
            result.error = QStringLiteral("Could not move exported file into place: %1")
                               .arg(prepared.at(i).destination);
            return result;
        }
        tempPaths[i].clear();
        ++installed;
    }

    // Phase 4: success; remove backups and report artifacts.
    for (const Backup& backup : backups) {
        if (backup.hadOriginal && !backup.backupPath.isEmpty())
            QFile::remove(backup.backupPath);
    }

    result.ok = true;
    result.error.clear();
    result.requiresOverwrite = false;
    for (int i = 0; i < prepared.size(); ++i) {
        ExportedArtifact exported;
        exported.kind = prepared.at(i).artifact.kind;
        exported.sourcePath = prepared.at(i).sourcePath;
        exported.outputPath = prepared.at(i).destination;
        exported.size = copiedSizes.at(i);
        result.artifacts.append(exported);
    }
    return result;
}

} // namespace p8vc
