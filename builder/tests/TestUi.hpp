#pragma once

#include <QObject>

class TestUi : public QObject {
    Q_OBJECT

private slots:
    void init();
    void cleanup();
    void initialFormAndPrototypeBehaviors();
    void customAssetsBuildAndExportIntegration();
    void overwritePromptRetriesExportWithoutRebuilding();
    void cancellationAndRetryAfterCancel();
    void controllerValidationFailureIsReportedInUi();
    void environmentPreflightRunsOffUiThreadAndCanBeCanceled();
};
