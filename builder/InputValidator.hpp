#pragma once

#include "BuildProfile.hpp"

#include <QString>
#include <QStringList>
#include <QVector>

namespace p8vc {

enum class CheckSeverity {
    Info,
    Warning,
    Error,
};

QString checkSeverityToString(CheckSeverity severity);

struct ValidationMessage {
    QString field;
    CheckSeverity severity = CheckSeverity::Info;
    QString message;
};

struct ValidationResult {
    QVector<ValidationMessage> messages;

    bool hasErrors() const;
    bool hasWarnings() const;
    QStringList errors() const;
    void add(QString field, CheckSeverity severity, QString message);
};

struct FileCheck {
    QString name;
    QString path;
    bool ok = false;
    QString detail;
};

struct MenuIconsValidation {
    QVector<FileCheck> files;
    bool ok() const;
};

struct MenuAudioValidation {
    QVector<FileCheck> files;
    bool ok() const;
};

class InputValidator {
public:
    explicit InputValidator(const QString& repoRoot);

    QString repoRoot() const;

    ValidationResult validate(const BuildProfile& profile,
                              const QVector<BuildProfile>& existingProfiles = {}) const;

    // Static field validators used by live UI feedback.
    static ValidationResult validateCartridge(const QString& repoRoot, const QString& cartPath);
    static ValidationResult validateDisplayTitle(const QString& displayTitle);
    static ValidationResult validatePublisher(const QString& publisher);
    static ValidationResult validateInternalTitle(const QString& internalTitle);
    static ValidationResult validateProductCode(const QString& productCode);
    static ValidationResult validateUniqueId(const QString& uniqueId,
                                             PackageMode mode,
                                             const QVector<BuildProfile>& existingProfiles = {},
                                             const QString& currentProfileId = {});
    static ValidationResult validateCustomIcon(const QString& repoRoot, const QString& customIconPath);
    static ValidationResult validateMenuIcons(const QString& repoRoot, const QString& menuIconsDir);
    static ValidationResult validateMenuAudio(const QString& repoRoot, const QString& menuAudioDir);
    static ValidationResult validateOutputDirectory(const QString& repoRoot, const QString& outputDir);
    static ValidationResult validateBuildDirectory(const QString& repoRoot, const QString& buildDir);
    static ValidationResult validateProfileId(const QString& id);
    static ValidationResult validateProfileName(const QString& name);

    // Detailed per-file inspections for UI asset panels.
    static MenuIconsValidation inspectMenuIcons(const QString& repoRoot, const QString& menuIconsDir);
    static MenuAudioValidation inspectMenuAudio(const QString& repoRoot, const QString& menuAudioDir);

    static QString stripProductCodePrefix(const QString& productCode);
    static QString canonicalUniqueId(quint32 uniqueId);

private:
    QString m_repoRoot;
};

} // namespace p8vc
