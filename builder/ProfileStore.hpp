#pragma once

#include "BuildProfile.hpp"

#include <QString>
#include <QStringList>
#include <QVector>

#include <optional>

namespace p8vc {

class ProfileStore {
public:
    explicit ProfileStore(const QString& repoRoot, const QString& profilesRoot = {});

    QString profilesRoot() const;
    QString repoRoot() const;

    QVector<BuildProfile> loadAll(QString* error = nullptr) const;
    std::optional<BuildProfile> load(const QString& id, QString* error = nullptr) const;
    bool save(const BuildProfile& profile, QString* error = nullptr);
    bool remove(const QString& id, QString* error = nullptr);

    QString profilePath(const QString& id) const;
    QString defaultBuildDir(const BuildProfile& profile) const;

    QStringList recentCartridges() const;
    void addRecentCartridge(const QString& path);

    QStringList recentProfiles() const;
    void addRecentProfile(const QString& id);

    QVector<BuildProfile> profilesWithUniqueId(const QString& uniqueId,
                                               const QString& exceptId = {}) const;

    QString portablePath(const QString& path) const;
    QString resolvePath(const QString& path) const;

private:
    std::optional<BuildProfile> loadFile(const QString& path, QString* error) const;
    void resolveProfilePaths(BuildProfile& profile) const;
    QString settingsPath() const;

    QString m_repoRoot;
    QString m_profilesRoot;
};

} // namespace p8vc
