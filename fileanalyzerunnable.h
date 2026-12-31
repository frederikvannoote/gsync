#pragma once

#include <QObject>
#include <QRunnable>
#include <QSharedPointer>
class GoogleFileSync;
class GoogleSyncData;
struct FileAnalysisUpdate;


/**
 * @brief QRunnable implementation to perform a non-blocking MD5 hash calculation.
 *
 * This task runs in a separate thread provided by QThreadPool, ensuring the
 * main application thread remains responsive during file analysis.
 */
class FileAnalyzeRunnable : public QObject, public QRunnable
{
    Q_OBJECT

public:
    FileAnalyzeRunnable(QSharedPointer<GoogleSyncData> data, QObject *parent = nullptr);

    //! @brief The entry point for the thread pool execution.
    void run() override;

signals:
    void analysisUpdatesAvailable();

private:
    void queueUpdate(const FileAnalysisUpdate &update);

    QSharedPointer<GoogleSyncData> m_data;
};
