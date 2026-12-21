#pragma once

#include "BuildProfile.hpp"

#include <QString>
#include <QVector>
#include <QtGlobal>

namespace p8vc {

struct PackagedArtifact {
    QString kind;
    QString sourcePath;
    QString fileName;
};

struct ExportedArtifact {
    QString kind;
    QString sourcePath;
    QString outputPath;
    qint64 size = 0;
};

struct ExportResult {
    bool ok = false;
    QVector<ExportedArtifact> artifacts;
    QString error;
    bool requiresOverwrite = false;
};

class ArtifactExporter {
public:
    static ExportResult exportArtifacts(const QVector<PackagedArtifact>& artifacts,
                                        const QString& outputDir,
                                        bool overwriteExisting = false);
    static bool isSafeExportName(const QString& fileName);
    static QString suggestedFileName(const BuildProfile& profile, const QString& extension);
};

} // namespace p8vc
