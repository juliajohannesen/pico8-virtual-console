#include "BuildProfile.hpp"

#include <QDir>
#include <QFileInfo>
#include <QJsonValue>
#include <QUuid>

#include <cmath>

namespace p8vc {
namespace {

void setReason(QString* reason, const QString& text)
{
    if (reason)
        *reason = text;
}

bool isAsciiAlnum(QChar c)
{
    const ushort u = c.unicode();
    return (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9');
}

bool isHexDigit(QChar c)
{
    const ushort u = c.unicode();
    return (u >= '0' && u <= '9') || (u >= 'a' && u <= 'f') || (u >= 'A' && u <= 'F');
}

QString defaultNameForMode(PackageMode mode)
{
    return mode == PackageMode::StarfallRuntime ? QStringLiteral("Starfall Runtime")
                                                : QStringLiteral("New Game");
}

QString defaultUniqueIdForMode(PackageMode mode)
{
    return mode == PackageMode::StarfallRuntime ? QStringLiteral("0xF8C72")
                                                : QStringLiteral("0xF8C73");
}

bool readStringField(const QJsonObject& obj, const char* key, const QString& displayKey,
                     QString* out, QString* error)
{
    const QJsonValue value = obj.value(QLatin1String(key));
    if (value.isUndefined())
        return true;
    if (!value.isString()) {
        setReason(error, QStringLiteral("Field '%1' must be a string.").arg(displayKey));
        return false;
    }
    *out = value.toString();
    return true;
}

bool readBoolField(const QJsonObject& obj, const char* key, const QString& displayKey,
                   bool* out, QString* error)
{
    const QJsonValue value = obj.value(QLatin1String(key));
    if (value.isUndefined())
        return true;
    if (!value.isBool()) {
        setReason(error, QStringLiteral("Field '%1' must be a boolean.").arg(displayKey));
        return false;
    }
    *out = value.toBool();
    return true;
}

} // namespace

QString packageModeToString(PackageMode mode)
{
    return mode == PackageMode::StarfallRuntime ? QStringLiteral("starfall")
                                                : QStringLiteral("cart");
}

std::optional<PackageMode> packageModeFromString(const QString& text)
{
    const QString lowered = text.trimmed().toLower();
    if (lowered == QLatin1String("cart"))
        return PackageMode::SelectedCart;
    if (lowered == QLatin1String("starfall"))
        return PackageMode::StarfallRuntime;
    return std::nullopt;
}

BuildProfile BuildProfile::create(PackageMode mode, const QString& id)
{
    BuildProfile profile;
    profile.schemaVersion = kCurrentSchemaVersion;
    profile.id = id.isEmpty() ? QUuid::createUuid().toString(QUuid::WithoutBraces) : id;
    profile.name = defaultNameForMode(mode);
    profile.mode = mode;
    profile.applyModeDefaults();
    return profile;
}

BuildProfile BuildProfile::createStarfall(const QString& id)
{
    return create(PackageMode::StarfallRuntime, id);
}

void BuildProfile::applyModeDefaults()
{
    if (mode == PackageMode::StarfallRuntime) {
        displayTitle = QStringLiteral("P8VC Starfall");
        publisher = QStringLiteral("P8VC");
        internalTitle = QStringLiteral("P8VCRun");
        productCode = QStringLiteral("P8VR");
        uniqueId = defaultUniqueIdForMode(mode);
        cartPath = QStringLiteral("carts/starfall.p8");
    } else {
        displayTitle = QStringLiteral("P8VC Game");
        publisher = QStringLiteral("P8VC");
        internalTitle = QStringLiteral("P8VCGame");
        productCode = QStringLiteral("P8VG");
        uniqueId = defaultUniqueIdForMode(mode);
        cartPath = QStringLiteral("carts/starfall.p8");
    }
}

QString BuildProfile::fullTitleId() const
{
    bool ok = false;
    const quint32 value = parseUniqueId(uniqueId, &ok);
    if (!ok)
        return QString();
    return formatFullTitleId(value);
}

QJsonObject BuildProfile::toJson() const
{
    QJsonObject obj;
    obj.insert(QStringLiteral("schemaVersion"), schemaVersion);
    obj.insert(QStringLiteral("id"), id);
    obj.insert(QStringLiteral("name"), name);
    obj.insert(QStringLiteral("mode"), packageModeToString(mode));
    obj.insert(QStringLiteral("cartPath"), cartPath);
    obj.insert(QStringLiteral("displayTitle"), displayTitle);
    obj.insert(QStringLiteral("publisher"), publisher);
    obj.insert(QStringLiteral("internalTitle"), internalTitle);
    obj.insert(QStringLiteral("productCode"), productCode);
    obj.insert(QStringLiteral("uniqueId"), uniqueId);
    obj.insert(QStringLiteral("customIconPath"), customIconPath);
    obj.insert(QStringLiteral("menuIconsDir"), menuIconsDir);
    obj.insert(QStringLiteral("menuAudioDir"), menuAudioDir);
    obj.insert(QStringLiteral("outputDir"), outputDir);
    obj.insert(QStringLiteral("buildDir"), buildDir);
    obj.insert(QStringLiteral("buildCia"), buildCia);
    obj.insert(QStringLiteral("build3dsx"), build3dsx);
    obj.insert(QStringLiteral("vcCandidate"), vcCandidate);
    obj.insert(QStringLiteral("createdAt"), createdAt);
    obj.insert(QStringLiteral("updatedAt"), updatedAt);
    return obj;
}

std::optional<BuildProfile> BuildProfile::fromJson(const QJsonObject& obj, QString* error)
{
    if (error)
        error->clear();

    {
        const QJsonValue value = obj.value(QStringLiteral("schemaVersion"));
        if (!value.isUndefined()) {
            if (!value.isDouble()) {
                setReason(error, QStringLiteral("Field 'schemaVersion' must be an integer."));
                return std::nullopt;
            }
            const double raw = value.toDouble();
            if (!std::isfinite(raw) || raw < 0 || std::floor(raw) != raw) {
                setReason(error, QStringLiteral("Field 'schemaVersion' must be a non-negative integer."));
                return std::nullopt;
            }
            if (raw > static_cast<double>(kCurrentSchemaVersion)) {
                setReason(error, QStringLiteral("Unsupported profile schema version %1 (supported: %2).")
                                      .arg(static_cast<int>(raw))
                                      .arg(kCurrentSchemaVersion));
                return std::nullopt;
            }
        }
    }

    PackageMode mode = PackageMode::SelectedCart;
    {
        const QJsonValue value = obj.value(QStringLiteral("mode"));
        if (!value.isUndefined()) {
            if (!value.isString()) {
                setReason(error, QStringLiteral("Field 'mode' must be a string."));
                return std::nullopt;
            }
            const auto parsed = packageModeFromString(value.toString());
            if (!parsed) {
                setReason(error, QStringLiteral("Invalid package mode '%1' (expected 'cart' or 'starfall').")
                                      .arg(value.toString()));
                return std::nullopt;
            }
            mode = *parsed;
        }
    }

    BuildProfile profile;
    profile.schemaVersion = kCurrentSchemaVersion;
    profile.mode = mode;
    profile.name = defaultNameForMode(mode);
    profile.applyModeDefaults();

    if (!readStringField(obj, "id", QStringLiteral("id"), &profile.id, error))
        return std::nullopt;
    if (!readStringField(obj, "name", QStringLiteral("name"), &profile.name, error))
        return std::nullopt;
    if (!readStringField(obj, "cartPath", QStringLiteral("cartPath"), &profile.cartPath, error))
        return std::nullopt;
    if (!readStringField(obj, "displayTitle", QStringLiteral("displayTitle"), &profile.displayTitle, error))
        return std::nullopt;
    if (!readStringField(obj, "publisher", QStringLiteral("publisher"), &profile.publisher, error))
        return std::nullopt;
    if (!readStringField(obj, "internalTitle", QStringLiteral("internalTitle"), &profile.internalTitle, error))
        return std::nullopt;
    if (!readStringField(obj, "productCode", QStringLiteral("productCode"), &profile.productCode, error))
        return std::nullopt;
    if (!readStringField(obj, "uniqueId", QStringLiteral("uniqueId"), &profile.uniqueId, error))
        return std::nullopt;
    if (!readStringField(obj, "customIconPath", QStringLiteral("customIconPath"), &profile.customIconPath, error))
        return std::nullopt;
    if (!readStringField(obj, "menuIconsDir", QStringLiteral("menuIconsDir"), &profile.menuIconsDir, error))
        return std::nullopt;
    if (!readStringField(obj, "menuAudioDir", QStringLiteral("menuAudioDir"), &profile.menuAudioDir, error))
        return std::nullopt;
    if (!readStringField(obj, "outputDir", QStringLiteral("outputDir"), &profile.outputDir, error))
        return std::nullopt;
    if (!readStringField(obj, "buildDir", QStringLiteral("buildDir"), &profile.buildDir, error))
        return std::nullopt;
    if (!readBoolField(obj, "buildCia", QStringLiteral("buildCia"), &profile.buildCia, error))
        return std::nullopt;
    if (!readBoolField(obj, "build3dsx", QStringLiteral("build3dsx"), &profile.build3dsx, error))
        return std::nullopt;
    if (!readBoolField(obj, "vcCandidate", QStringLiteral("vcCandidate"), &profile.vcCandidate, error))
        return std::nullopt;
    if (!readStringField(obj, "createdAt", QStringLiteral("createdAt"), &profile.createdAt, error))
        return std::nullopt;
    if (!readStringField(obj, "updatedAt", QStringLiteral("updatedAt"), &profile.updatedAt, error))
        return std::nullopt;

    // schemaVersion missing or 0 is a legacy profile; missing fields already
    // received mode defaults above, and the saved profile is upgraded.
    return profile;
}

bool BuildProfile::operator==(const BuildProfile& other) const
{
    return schemaVersion == other.schemaVersion
        && id == other.id
        && name == other.name
        && mode == other.mode
        && cartPath == other.cartPath
        && displayTitle == other.displayTitle
        && publisher == other.publisher
        && internalTitle == other.internalTitle
        && productCode == other.productCode
        && uniqueId == other.uniqueId
        && customIconPath == other.customIconPath
        && menuIconsDir == other.menuIconsDir
        && menuAudioDir == other.menuAudioDir
        && outputDir == other.outputDir
        && buildDir == other.buildDir
        && buildCia == other.buildCia
        && build3dsx == other.build3dsx
        && vcCandidate == other.vcCandidate
        && createdAt == other.createdAt
        && updatedAt == other.updatedAt;
}

bool BuildProfile::operator!=(const BuildProfile& other) const
{
    return !(*this == other);
}

QString BuildProfile::normalizeUniqueId(const QString& uniqueId, bool* ok)
{
    const auto fail = [&]() {
        if (ok)
            *ok = false;
        return QString();
    };

    QString text = uniqueId.trimmed();
    if (text.isEmpty())
        return fail();

    if (text.startsWith(QLatin1String("0x"), Qt::CaseInsensitive))
        text = text.mid(2);
    if (text.isEmpty())
        return fail();

    for (const QChar c : text) {
        if (!isHexDigit(c))
            return fail();
    }

    if (text.size() > 16)
        return fail();
    bool parsed = false;
    const quint64 value = text.toULongLong(&parsed, 16);
    if (!parsed)
        return fail();

    // Accept a full 16-digit title ID (00040000 + (uniqueId << 8)).
    if (text.size() == 16 && (value >> 32) == 0x00040000ULL && (value & 0xFFULL) == 0) {
        const quint32 unique = static_cast<quint32>((value >> 8) & 0xFFFFFULL);
        if (ok)
            *ok = true;
        return QString::asprintf("0x%05X", unique);
    }

    if (value > 0xFFFFFULL)
        return fail();
    if (ok)
        *ok = true;
    return QString::asprintf("0x%05X", static_cast<quint32>(value));
}

quint32 BuildProfile::parseUniqueId(const QString& uniqueId, bool* ok)
{
    bool normalizedOk = false;
    const QString normalized = normalizeUniqueId(uniqueId, &normalizedOk);
    if (!normalizedOk) {
        if (ok)
            *ok = false;
        return 0;
    }
    bool parsed = false;
    const uint value = normalized.mid(2).toUInt(&parsed, 16);
    if (!parsed) {
        if (ok)
            *ok = false;
        return 0;
    }
    if (ok)
        *ok = true;
    return static_cast<quint32>(value);
}

QString BuildProfile::formatFullTitleId(quint32 uniqueId)
{
    const quint32 masked = uniqueId & 0xFFFFFu;
    return QStringLiteral("00040000") + QString::asprintf("%08X", (masked << 8) & 0xFFFFFFFFu);
}

QString BuildProfile::suggestDisplayTitle(const QString& cartPath)
{
    if (cartPath.trimmed().isEmpty())
        return QString();

    QString fileName = QFileInfo(cartPath).fileName();
    if (fileName.isEmpty())
        return QString();

    if (fileName.endsWith(QLatin1String(".p8"), Qt::CaseInsensitive)) {
        fileName.chop(3);
    } else if (fileName.endsWith(QLatin1String(".png"), Qt::CaseInsensitive)) {
        fileName.chop(4);
        if (fileName.endsWith(QLatin1String(".p8"), Qt::CaseInsensitive))
            fileName.chop(3);
    }

    QString spaced;
    spaced.reserve(fileName.size() + 4);
    for (int i = 0; i < fileName.size(); ++i) {
        const QChar c = fileName.at(i);
        if (c == QLatin1Char('_') || c == QLatin1Char('-') || c == QLatin1Char('.') || c.isSpace()) {
            if (!spaced.isEmpty() && !spaced.endsWith(QLatin1Char(' ')))
                spaced.append(QLatin1Char(' '));
            continue;
        }
        if (c.isUpper() && i > 0) {
            const QChar prev = fileName.at(i - 1);
            const QChar next = (i + 1 < fileName.size()) ? fileName.at(i + 1) : QChar();
            if (prev.isLower() || prev.isDigit() || (prev.isUpper() && next.isLower())) {
                if (!spaced.isEmpty() && !spaced.endsWith(QLatin1Char(' ')))
                    spaced.append(QLatin1Char(' '));
            }
        }
        spaced.append(c);
    }

    const QStringList words = spaced.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QStringList titled;
    titled.reserve(words.size());
    for (QString word : words) {
        if (word.isEmpty())
            continue;
        if (word.size() > 1 && (word == word.toUpper() || word == word.toLower())) {
            word = word.left(1).toUpper() + word.mid(1).toLower();
        } else {
            word[0] = word.at(0).toUpper();
        }
        titled.append(word);
    }
    return titled.join(QLatin1Char(' '));
}

bool BuildProfile::isReservedUniqueId(quint32 uniqueId, QString* reason)
{
    if (uniqueId == kCounterUniqueId) {
        setReason(reason, QStringLiteral("Unique ID 0xF8C71 is reserved for the Starfall restore counter."));
        return true;
    }
    if (uniqueId == kStarfallUniqueId) {
        setReason(reason, QStringLiteral("Unique ID 0xF8C72 is reserved for the P8VC Starfall runtime."));
        return true;
    }
    if (reason)
        reason->clear();
    return false;
}

QString BuildProfile::stripProductCodePrefix(const QString& productCode)
{
    QString text = productCode.trimmed();
    if (text.startsWith(QLatin1String("CTR-H-"), Qt::CaseInsensitive))
        text = text.mid(6).trimmed();
    return text;
}

QString BuildProfile::normalizeProductCode(const QString& productCode)
{
    return stripProductCodePrefix(productCode).toUpper();
}

bool BuildProfile::checkShortText(const QString& text, int maxUnits, QString* reason)
{
    if (text.trimmed().isEmpty()) {
        setReason(reason, QStringLiteral("must not be empty"));
        return false;
    }
    if (text.size() > maxUnits) {
        setReason(reason,
                  QStringLiteral("must be at most %1 UTF-16 code units (currently %2)")
                      .arg(maxUnits)
                      .arg(text.size()));
        return false;
    }
    QString printableReason;
    if (!checkPrintableText(text, &printableReason)) {
        setReason(reason, printableReason);
        return false;
    }
    if (reason)
        reason->clear();
    return true;
}

bool BuildProfile::checkDisplayTitle(const QString& text, QString* reason)
{
    return checkShortText(text, kMaxShortTextUnits, reason);
}

bool BuildProfile::checkPublisher(const QString& text, QString* reason)
{
    return checkShortText(text, kMaxShortTextUnits, reason);
}

bool BuildProfile::checkInternalTitle(const QString& text, QString* reason)
{
    if (text.trimmed().isEmpty()) {
        setReason(reason, QStringLiteral("must not be empty"));
        return false;
    }
    if (text.size() > kMaxInternalTitleLength) {
        setReason(reason,
                  QStringLiteral("must be at most %1 characters (currently %2)")
                      .arg(kMaxInternalTitleLength)
                      .arg(text.size()));
        return false;
    }
    for (const QChar c : text) {
        const ushort u = c.unicode();
        const bool allowed = isAsciiAlnum(c) || u == ' ' || u == '.' || u == '_' || u == '-';
        if (!allowed) {
            setReason(reason,
                      QStringLiteral("must contain only printable ASCII letters, digits, spaces, '.', '_' or '-'"));
            return false;
        }
    }
    if (reason)
        reason->clear();
    return true;
}

bool BuildProfile::checkProductCode(const QString& text, QString* reason)
{
    const QString suffix = stripProductCodePrefix(text);
    if (suffix.isEmpty()) {
        setReason(reason, QStringLiteral("must not be empty"));
        return false;
    }
    if (suffix.size() != 4) {
        setReason(reason,
                  QStringLiteral("must be exactly 4 ASCII alphanumeric characters after any CTR-H- prefix (currently %1)")
                      .arg(suffix.size()));
        return false;
    }
    for (const QChar c : suffix) {
        if (c.unicode() > 0x7F || !isAsciiAlnum(c)) {
            setReason(reason, QStringLiteral("must contain only ASCII letters and digits after any CTR-H- prefix"));
            return false;
        }
    }
    if (reason)
        reason->clear();
    return true;
}

bool BuildProfile::checkPrintableText(const QString& text, QString* reason)
{
    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (c.isHighSurrogate()) {
            if (i + 1 >= text.size() || !text.at(i + 1).isLowSurrogate()) {
                setReason(reason, QStringLiteral("contains an invalid Unicode surrogate"));
                return false;
            }
            ++i;
            continue;
        }
        if (c.isLowSurrogate()) {
            setReason(reason, QStringLiteral("contains an invalid Unicode surrogate"));
            return false;
        }
        if (c.isNull() || !c.isPrint()) {
            const QString hex = QString::number(static_cast<ushort>(c.unicode()), 16)
                                    .rightJustified(4, QLatin1Char('0'))
                                    .toUpper();
            setReason(reason,
                      QStringLiteral("contains a non-printable control character (U+%1)").arg(hex));
            return false;
        }
    }
    if (reason)
        reason->clear();
    return true;
}

} // namespace p8vc
