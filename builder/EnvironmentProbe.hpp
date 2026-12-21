#pragma once

#include <QString>
#include <QVector>

namespace p8vc {

enum class CheckStatus { Ok, Info, Warning, Error };

struct EnvironmentCheck {
    QString name;
    CheckStatus status = CheckStatus::Info;
    QString detail;
    QString remedy;
};

struct EnvironmentReport {
    QVector<EnvironmentCheck> checks;

    bool ok() const
    {
        for (const EnvironmentCheck& check : checks) {
            if (check.status == CheckStatus::Error) {
                return false;
            }
        }
        return true;
    }
};

QString checkStatusLabel(CheckStatus status);

class EnvironmentProbe {
public:
    explicit EnvironmentProbe(const QString& repoRoot,
                              const QString& toolboxProgram = QStringLiteral("toolbox"),
                              const QString& mesonProgram = QStringLiteral("meson"),
                              const QString& pythonProgram = QStringLiteral("python3"));

    EnvironmentReport probeHost() const;
    EnvironmentReport probeContainer() const;
    EnvironmentReport probeAll(const QString& buildDir = {}) const;

    static QString repoProbeScript(const QString& repoRoot);

    QString repoRoot() const { return m_repoRoot; }
    QString toolboxProgram() const { return m_toolboxProgram; }
    QString mesonProgram() const { return m_mesonProgram; }
    QString pythonProgram() const { return m_pythonProgram; }

private:
    EnvironmentReport probeContainerInternal(const QString& buildDir) const;
    void appendCacheChecks(EnvironmentReport* report, const QString& buildDir) const;
    void appendHostChecks(EnvironmentReport* report) const;

    QString m_repoRoot;
    QString m_toolboxProgram;
    QString m_mesonProgram;
    QString m_pythonProgram;
};

} // namespace p8vc
