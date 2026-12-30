#include "fileanalyzerunnable.h"
#include "googlefilesync.h"
#include "googlesyncdata.h"
#include "lib/src/syncfile.h"
#include <QFile>
#include <QDebug>
#include <QMutexLocker>

FileAnalyzeRunnable::FileAnalyzeRunnable(QSharedPointer<GoogleSyncData> data,
                                         QObject *parent)
    : QObject{parent}
    , m_data(data)
{
}

void FileAnalyzeRunnable::run()
{
    while (true)
    {
        FileAnalysisRequest request;
        {
            QMutexLocker locker(&m_data->mutex);
            while (m_data->m_analysisQueue.isEmpty() && m_data->m_keepRunning)
                m_data->waitCondition.wait(&m_data->mutex);

            if (!m_data->m_keepRunning)
                return;

            request = m_data->m_analysisQueue.dequeue();
        }

        queueUpdate({FileAnalysisUpdate::Started, request.syncItem, false});
        bool needsSync = false;
        if (request.storageFormat == StorageFormat::ENCRYPTED) {
            if (!QFile::exists(request.archiveFilePath)) {
                needsSync = true;
            } else {
                const SyncFile storedFile = SyncFile::fromFile(request.archiveFilePath);
                needsSync = storedFile.fileId() != request.expectedFileId
                    || storedFile.md5Sum() != request.expectedMd5Sum
                    || storedFile.storageFormat() != StorageFormat::ENCRYPTED
                    || QFile::exists(request.localFilePath);
            }
        } else {
            const QString localMd5Sum = GoogleFileSync::calculateMd5Sum(request.localFilePath);
            needsSync = request.expectedMd5Sum != localMd5Sum;
            if (QFile::exists(request.archiveFilePath)) {
                const SyncFile storedFile = SyncFile::fromFile(request.archiveFilePath);
                if (storedFile.fileId() == request.expectedFileId
                    && storedFile.storageFormat() != StorageFormat::RAW)
                    needsSync = true;
            }
        }
        if (needsSync)
            qInfo() << request.localFilePath << "is out of sync to the file on Google Drive. It does need to be synced.";
        else
            qInfo() << request.localFilePath << "is identical to the file on Google Drive. It does not need to be synced.";

        queueUpdate({FileAnalysisUpdate::Completed, request.syncItem, needsSync});
    }
}

void FileAnalyzeRunnable::queueUpdate(const FileAnalysisUpdate &update)
{
    bool notify = false;
    {
        QMutexLocker locker(&m_data->mutex);
        m_data->m_analysisUpdates.enqueue(update);
        if (!m_data->m_updateNotificationPending)
        {
            m_data->m_updateNotificationPending = true;
            notify = true;
        }
    }

    if (notify)
        emit analysisUpdatesAvailable();
}
