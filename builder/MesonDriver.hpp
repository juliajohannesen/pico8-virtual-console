#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include <optional>

#include "BuildController.hpp"
#include "BuildProfile.hpp"

namespace p8vc {

class ProfileStore;

struct ProcessCommand {
    QString program;
    QStringList arguments;
    QString workingDirectory;
};

struct BuildStep {
    QString id;
    QString label;
    BuildPhase phase = BuildPhase::Idle;
    ProcessCommand command;
};

class MesonDriver {
public:
    explicit MesonDriver(const QString& repoRoot, const QString& mesonProgram = QStringLiteral("meson"));

    QString repoRoot() const { return m_repoRoot; }
    QString mesonProgram() const { return m_mesonProgram; }

    static QString cartTarget(PackageMode mode);
    static QString ciaTarget(PackageMode mode);
    static QString threeDsxTarget(PackageMode mode);

    QString resolvedBuildDir(const BuildProfile& profile, const ProfileStore* store = nullptr) const;

    QStringList configureArguments(const BuildProfile& profile) const;

    ProcessCommand setupCommand(const BuildProfile& profile) const;
    ProcessCommand reconfigureCommand(const BuildProfile& profile) const;
    QVector<ProcessCommand> configurePlan(const BuildProfile& profile, bool existingDir) const;

    ProcessCommand prepareCartCommand(const BuildProfile& profile) const;
    ProcessCommand buildRuntimeCommand(const BuildProfile& profile) const;
    ProcessCommand packageCommand(const BuildProfile& profile) const;

    BuildStep configureStep(const BuildProfile& profile, bool existingDir) const;
    BuildStep prepareCartStep(const BuildProfile& profile) const;
    BuildStep buildRuntimeStep(const BuildProfile& profile) const;
    BuildStep packageStep(const BuildProfile& profile) const;
    QVector<BuildStep> buildSteps(const BuildProfile& profile) const;

    QStringList expectedMesonArtifacts(const BuildProfile& profile) const;

    bool isMesonBuildDirectory(const QString& dir, QString* error = nullptr) const;
    QJsonObject readBuildOptions(const QString& dir, QString* error = nullptr) const;

    QStringList differences(const QJsonObject& options, const BuildProfile& profile) const;
    void importOptions(const QJsonObject& options, BuildProfile* profile) const;
    std::optional<BuildProfile> importProfile(const QString& buildDir,
                                              const QString& baseProfileId = {}) const;

    // Converts a profile path to a Meson option value: project-relative when
    // inside the repository, absolute otherwise. Never shell-quoted because
    // commands are passed to QProcess as argument lists.
    QString optionPath(const QString& path) const;
    QString resolvePath(const QString& path) const;

private:
    QString m_repoRoot;
    QString m_mesonProgram;
};

} // namespace p8vc
