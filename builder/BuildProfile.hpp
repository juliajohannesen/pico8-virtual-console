#pragma once

#include <QJsonObject>
#include <QString>

#include <optional>

namespace p8vc {

enum class PackageMode {
    SelectedCart,
    StarfallRuntime,
};

QString packageModeToString(PackageMode mode);
std::optional<PackageMode> packageModeFromString(const QString& text);

struct BuildProfile {
    static constexpr int kCurrentSchemaVersion = 1;
    static constexpr int kMaxShortTextUnits = 63;
    static constexpr int kMaxInternalTitleLength = 64;
    static constexpr quint32 kCounterUniqueId = 0xF8C71;
    static constexpr quint32 kStarfallUniqueId = 0xF8C72;
    static constexpr quint32 kSharedGameUniqueId = 0xF8C73;

    int schemaVersion = kCurrentSchemaVersion;
    QString id;
    QString name;
    PackageMode mode = PackageMode::SelectedCart;
    QString cartPath;
    QString displayTitle;
    QString publisher = QStringLiteral("P8VC");
    QString internalTitle;
    QString productCode;
    QString uniqueId = QStringLiteral("0xF8C73");
    QString customIconPath;
    QString menuIconsDir;
    QString menuAudioDir;
    QString outputDir;
    QString buildDir;
    bool buildCia = true;
    bool build3dsx = false;
    bool vcCandidate = false;
    QString createdAt;
    QString updatedAt;

    static BuildProfile create(PackageMode mode, const QString& id = {});
    static BuildProfile createStarfall(const QString& id = {});

    void applyModeDefaults();

    QString fullTitleId() const;

    QJsonObject toJson() const;
    static std::optional<BuildProfile> fromJson(const QJsonObject&, QString* error = nullptr);

    bool operator==(const BuildProfile& other) const;
    bool operator!=(const BuildProfile& other) const;

    static QString normalizeUniqueId(const QString& uniqueId, bool* ok = nullptr);
    static quint32 parseUniqueId(const QString& uniqueId, bool* ok = nullptr);
    static QString formatFullTitleId(quint32 uniqueId);
    static QString suggestDisplayTitle(const QString& cartPath);
    static bool isReservedUniqueId(quint32 uniqueId, QString* reason = nullptr);

    static QString stripProductCodePrefix(const QString& productCode);
    static QString normalizeProductCode(const QString& productCode);

    // Central metadata rules shared by the UI and InputValidator.
    static bool checkShortText(const QString& text, int maxUnits, QString* reason = nullptr);
    static bool checkDisplayTitle(const QString& text, QString* reason = nullptr);
    static bool checkPublisher(const QString& text, QString* reason = nullptr);
    static bool checkInternalTitle(const QString& text, QString* reason = nullptr);
    static bool checkProductCode(const QString& text, QString* reason = nullptr);
    static bool checkPrintableText(const QString& text, QString* reason = nullptr);
};

} // namespace p8vc
