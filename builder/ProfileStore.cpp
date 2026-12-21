#include "ProfileStore.hpp"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QSaveFile>
#include <QSettings>

namespace p8vc {
namespace {

constexpr int kMaxRecentEntries = 10;

void setStoreError(QString* error, const QString& message)
{
    if (error)
        *error = message;
}

QString cleanAbsolutePath(const QString& path)
{
    if (path.isEmpty())
        return QString();
    if (QDir::isAbsolutePath(path))
        return QDir::cleanPath(path);
    return QDir::cleanPath(QDir::current().absoluteFilePath(path));
}

bool isAsciiAlnum(QChar c)
{
    const ushort u = c.unicode();
    return (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9');
}

QString sanitizedIdStem(const QString& id)
{
    QString out;
    for (const QChar c : id) {
        const ushort u = c.unicode();
        if (isAsciiAlnum(c) || u == '-' || u == '_') {
            out.append(c);
        } else if (!out.isEmpty() && !out.endsWith(QLatin1Char('-'))) {
            out.append(QLatin1Char('-'));
        }
    }
    while (out.endsWith(QLatin1Char('-')))
        out.chop(1);
    while (out.startsWith(QLatin1Char('-')))
        out.remove(0, 1);
    if (out.size() > 48)
        out.truncate(48);
    if (out.endsWith(QLatin1Char('-')))
        out.chop(1);
    return out;
}

QString hashShortId(const QString& id)
{
    const QByteArray digest = QCryptographicHash::hash(id.toUtf8(), QCryptographicHash::Sha256).toHex();
    return QString::fromLatin1(digest.left(8));
}

QString sanitizeIdForFileName(const QString& id)
{
    bool simple = !id.isEmpty() && id.size() <= 80 && id != QLatin1String(".")
               && id != QLatin1String("..") && !id.startsWith(QLatin1Char('.'));
    if (simple) {
        for (const QChar c : id) {
            const ushort u = c.unicode();
            if (!isAsciiAlnum(c) && u != '-' && u != '_' && u != '.') {
                simple = false;
                break;
            }
        }
    }
    if (simple)
        return id;

    QString stem = sanitizedIdStem(id);
    if (stem.isEmpty())
        stem = QStringLiteral("profile");
    return stem + QLatin1Char('-') + hashShortId(id);
}

QString sanitizeDirNamePart(const QString& name)
{
    QString out;
    for (const QChar c : name) {
        const ushort u = c.unicode();
        if (isAsciiAlnum(c) || u == '-' || u == '_') {
            out.append(c);
        } else if (!out.isEmpty() && !out.endsWith(QLatin1Char('-'))) {
            out.append(QLatin1Char('-'));
        }
    }
    while (out.endsWith(QLatin1Char('-')))
        out.chop(1);
    while (out.startsWith(QLatin1Char('-')))
        out.remove(0, 1);
    if (out.size() > 40)
        out.truncate(40);
    while (out.endsWith(QLatin1Char('-')))
        out.chop(1);
    if (out.isEmpty())
        out = QStringLiteral("profile");
    return out;
}

QString shortIdForDir(const QString& id)
{
    if (id.isEmpty())
        return QStringLiteral("profile");

    bool allAllowed = true;
    QString alnum;
    alnum.reserve(id.size());
    for (const QChar c : id) {
        const ushort u = c.unicode();
        if (isAsciiAlnum(c) || u == '-' || u == '_') {
            if (isAsciiAlnum(c))
                alnum.append(c);
        } else {
            allAllowed = false;
        }
    }
    if (allAllowed && !alnum.isEmpty())
        return alnum.left(8);
    return hashShortId(id);
}

QStringList readRecentList(const QString& settingsPath, const QString& key)
{
    QSettings settings(settingsPath, QSettings::IniFormat);
    settings.beginGroup(QStringLiteral("recent"));
    const QStringList list = settings.value(key).toStringList();
    settings.endGroup();
    return list;
}

void writeRecentList(const QString& profilesRoot, const QString& settingsPath,
                     const QString& key, const QStringList& list)
{
    QDir().mkpath(profilesRoot);
    QSettings settings(settingsPath, QSettings::IniFormat);
    settings.beginGroup(QStringLiteral("recent"));
    settings.setValue(key, list);
    settings.endGroup();
    settings.sync();
}

QStringList updatedRecentList(const QStringList& current, const QString& value)
{
    QStringList list = current;
    list.removeAll(value);
    list.prepend(value);
    while (list.size() > kMaxRecentEntries)
        list.removeLast();
    return list;
}

QString relativeIfInside(const QString& root, const QString& candidate)
{
    const QString cleanRoot = QDir::cleanPath(root);
    const QString cleanCandidate = QDir::cleanPath(candidate);
    if (cleanCandidate == cleanRoot)
        return QStringLiteral(".");
    const QString prefix = cleanRoot.endsWith(QLatin1Char('/')) ? cleanRoot
                                                                : cleanRoot + QLatin1Char('/');
    if (cleanCandidate.startsWith(prefix))
        return cleanCandidate.mid(prefix.size());
    return QString();
}

} // namespace

ProfileStore::ProfileStore(const QString& repoRoot, const QString& profilesRoot)
    : m_repoRoot(cleanAbsolutePath(repoRoot.isEmpty() ? QDir::currentPath() : repoRoot))
    , m_profilesRoot(profilesRoot.isEmpty()
                         ? QDir(m_repoRoot).filePath(QStringLiteral("build/builder/profiles"))
                         : cleanAbsolutePath(profilesRoot))
{
}

QString ProfileStore::profilesRoot() const
{
    return m_profilesRoot;
}

QString ProfileStore::repoRoot() const
{
    return m_repoRoot;
}

QString ProfileStore::settingsPath() const
{
    return QDir(m_profilesRoot).filePath(QStringLiteral("settings.ini"));
}

QString ProfileStore::profilePath(const QString& id) const
{
    if (id.isEmpty())
        return QString();
    return QDir(m_profilesRoot).filePath(sanitizeIdForFileName(id) + QStringLiteral(".json"));
}

QString ProfileStore::portablePath(const QString& path) const
{
    if (path.isEmpty())
        return QString();

    const QString absolute = QDir::isAbsolutePath(path)
                                 ? QDir::cleanPath(path)
                                 : QDir::cleanPath(QDir(m_repoRoot).absoluteFilePath(path));

    QString relative = relativeIfInside(m_repoRoot, absolute);
    if (!relative.isEmpty())
        return relative;

    const QString canonicalRoot = QFileInfo(m_repoRoot).canonicalFilePath();
    const QString canonicalCandidate = QFileInfo(absolute).canonicalFilePath();
    if (!canonicalRoot.isEmpty() && !canonicalCandidate.isEmpty()) {
        relative = relativeIfInside(canonicalRoot, canonicalCandidate);
        if (!relative.isEmpty())
            return relative;
    }

    return absolute;
}

QString ProfileStore::resolvePath(const QString& path) const
{
    if (path.isEmpty())
        return QString();
    if (QDir::isAbsolutePath(path))
        return QDir::cleanPath(path);
    return QDir::cleanPath(QDir(m_repoRoot).filePath(path));
}

std::optional<BuildProfile> ProfileStore::loadFile(const QString& path, QString* error) const
{
    QFile file(path);
    if (!file.exists()) {
        setStoreError(error, QStringLiteral("Profile file was not found: %1").arg(path));
        return std::nullopt;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        setStoreError(error,
                      QStringLiteral("Could not open profile file %1: %2").arg(path, file.errorString()));
        return std::nullopt;
    }
    const QByteArray bytes = file.readAll();
    file.close();

    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        setStoreError(error,
                      QStringLiteral("Profile file %1 is not valid JSON: %2 (offset %3)")
                          .arg(path, parseError.errorString())
                          .arg(parseError.offset));
        return std::nullopt;
    }
    if (!doc.isObject()) {
        setStoreError(error, QStringLiteral("Profile file %1 must contain a JSON object.").arg(path));
        return std::nullopt;
    }

    QString conversionError;
    auto profile = BuildProfile::fromJson(doc.object(), &conversionError);
    if (!profile) {
        setStoreError(error,
                      QStringLiteral("Invalid profile in %1: %2").arg(path, conversionError));
        return std::nullopt;
    }
    resolveProfilePaths(*profile);
    if (error)
        error->clear();
    return profile;
}

void ProfileStore::resolveProfilePaths(BuildProfile& profile) const
{
    profile.cartPath = resolvePath(profile.cartPath);
    profile.customIconPath = resolvePath(profile.customIconPath);
    profile.menuIconsDir = resolvePath(profile.menuIconsDir);
    profile.menuAudioDir = resolvePath(profile.menuAudioDir);
    profile.outputDir = resolvePath(profile.outputDir);
    profile.buildDir = resolvePath(profile.buildDir);
}

QVector<BuildProfile> ProfileStore::loadAll(QString* error) const
{
    if (error)
        error->clear();

    QDir dir(m_profilesRoot);
    if (!dir.exists())
        return {};
    if (!dir.isReadable()) {
        setStoreError(error, QStringLiteral("Profiles directory is not readable: %1").arg(m_profilesRoot));
        return {};
    }

    const QFileInfoList entries = dir.entryInfoList(QStringList() << QStringLiteral("*.json"),
                                                    QDir::Files | QDir::Readable, QDir::Name);
    QVector<BuildProfile> profiles;
    QStringList failures;
    for (const QFileInfo& entry : entries) {
        QString entryError;
        auto profile = loadFile(entry.absoluteFilePath(), &entryError);
        if (!profile) {
            failures.append(entryError);
            continue;
        }
        if (profile->id.trimmed().isEmpty())
            profile->id = entry.completeBaseName();
        profiles.append(*profile);
    }
    if (!failures.isEmpty())
        setStoreError(error, failures.join(QLatin1Char('\n')));
    return profiles;
}

std::optional<BuildProfile> ProfileStore::load(const QString& id, QString* error) const
{
    if (error)
        error->clear();
    if (id.trimmed().isEmpty()) {
        setStoreError(error, QStringLiteral("Profile ID must not be empty."));
        return std::nullopt;
    }
    const QString path = profilePath(id);
    if (path.isEmpty()) {
        setStoreError(error, QStringLiteral("Profile ID is not valid."));
        return std::nullopt;
    }
    QString loadError;
    auto profile = loadFile(path, &loadError);
    if (!profile) {
        setStoreError(error, loadError);
        return std::nullopt;
    }
    if (profile->id.trimmed().isEmpty())
        profile->id = id;
    return profile;
}

bool ProfileStore::save(const BuildProfile& profile, QString* error)
{
    if (error)
        error->clear();
    if (profile.id.trimmed().isEmpty()) {
        setStoreError(error, QStringLiteral("Profile ID must not be empty."));
        return false;
    }
    if (!QDir().mkpath(m_profilesRoot)) {
        setStoreError(error,
                      QStringLiteral("Could not create profiles directory: %1").arg(m_profilesRoot));
        return false;
    }

    BuildProfile stored = profile;
    stored.cartPath = portablePath(stored.cartPath);
    stored.customIconPath = portablePath(stored.customIconPath);
    stored.menuIconsDir = portablePath(stored.menuIconsDir);
    stored.menuAudioDir = portablePath(stored.menuAudioDir);
    stored.outputDir = portablePath(stored.outputDir);
    stored.buildDir = portablePath(stored.buildDir);

    const QString now = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    if (stored.createdAt.trimmed().isEmpty())
        stored.createdAt = now;
    stored.updatedAt = now;

    const QString path = profilePath(profile.id);
    if (path.isEmpty()) {
        setStoreError(error, QStringLiteral("Profile ID is not valid."));
        return false;
    }

    const QByteArray data = QJsonDocument(stored.toJson()).toJson(QJsonDocument::Indented);
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        setStoreError(error,
                      QStringLiteral("Could not open profile file for writing %1: %2")
                          .arg(path, file.errorString()));
        return false;
    }
    if (file.write(data) != data.size()) {
        const QString writeError = file.errorString();
        file.cancelWriting();
        setStoreError(error,
                      QStringLiteral("Could not write profile file %1: %2").arg(path, writeError));
        return false;
    }
    if (!file.commit()) {
        setStoreError(error,
                      QStringLiteral("Could not save profile file %1: %2").arg(path, file.errorString()));
        return false;
    }

    addRecentProfile(profile.id);
    return true;
}

bool ProfileStore::remove(const QString& id, QString* error)
{
    if (error)
        error->clear();
    if (id.trimmed().isEmpty()) {
        setStoreError(error, QStringLiteral("Profile ID must not be empty."));
        return false;
    }
    const QString path = profilePath(id);
    if (path.isEmpty() || !QFileInfo::exists(path)) {
        setStoreError(error, QStringLiteral("Profile '%1' was not found.").arg(id));
        return false;
    }
    if (!QFile::remove(path)) {
        setStoreError(error, QStringLiteral("Could not remove profile file: %1").arg(path));
        return false;
    }

    QStringList recent = recentProfiles();
    if (recent.removeAll(id) > 0)
        writeRecentList(m_profilesRoot, settingsPath(), QStringLiteral("profiles"), recent);
    return true;
}

QString ProfileStore::defaultBuildDir(const BuildProfile& profile) const
{
    const QString namePart = sanitizeDirNamePart(profile.name);
    const QString idPart = shortIdForDir(profile.id);
    return QDir(m_repoRoot).filePath(QStringLiteral("build/builder/%1-%2").arg(namePart, idPart));
}

QStringList ProfileStore::recentCartridges() const
{
    return readRecentList(settingsPath(), QStringLiteral("cartridges"));
}

void ProfileStore::addRecentCartridge(const QString& path)
{
    if (path.trimmed().isEmpty())
        return;
    const QStringList list = updatedRecentList(recentCartridges(), path);
    writeRecentList(m_profilesRoot, settingsPath(), QStringLiteral("cartridges"), list);
}

QStringList ProfileStore::recentProfiles() const
{
    return readRecentList(settingsPath(), QStringLiteral("profiles"));
}

void ProfileStore::addRecentProfile(const QString& id)
{
    if (id.trimmed().isEmpty())
        return;
    const QStringList list = updatedRecentList(recentProfiles(), id);
    writeRecentList(m_profilesRoot, settingsPath(), QStringLiteral("profiles"), list);
}

QVector<BuildProfile> ProfileStore::profilesWithUniqueId(const QString& uniqueId,
                                                         const QString& exceptId) const
{
    QVector<BuildProfile> result;
    bool targetOk = false;
    const quint32 target = BuildProfile::parseUniqueId(uniqueId, &targetOk);
    if (!targetOk)
        return result;

    QString ignoredError;
    const QVector<BuildProfile> profiles = loadAll(&ignoredError);
    for (const BuildProfile& profile : profiles) {
        if (!exceptId.isEmpty() && profile.id == exceptId)
            continue;
        bool profileOk = false;
        const quint32 value = BuildProfile::parseUniqueId(profile.uniqueId, &profileOk);
        if (profileOk && value == target)
            result.append(profile);
    }
    return result;
}

} // namespace p8vc
