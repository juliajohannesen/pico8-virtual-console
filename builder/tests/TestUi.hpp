#pragma once

#include <QObject>

class TestUi : public QObject {
    Q_OBJECT

private slots:
    void init();
    void cleanup();
    void initialFormAndPrototypeBehaviors();
    void customAssetsBuildAndExportIntegration();
    void savePromptSuggestsTitleAndRemembersFolder();
    void cancelSaveKeepsPackageAndSaveAsSaves();
    void bothFormatsPromptAndSaveSeparately();
    void saveFailureReportsAndKeepsPackageForRetry();
    void temporaryBuildDirectoryLifecycle();
    void cancellationAndRetryAfterCancel();
    void closingDuringBuildCancelsCleanly();
    void controllerValidationFailureIsReportedInUi();
    void environmentPreflightRunsOffUiThreadAndCanBeCanceled();
    void explicitBuildDirStillExportsToOutput();
};
