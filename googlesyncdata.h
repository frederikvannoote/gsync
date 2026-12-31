#pragma once

#include <QMutex>
#include <QAtomicInt>
#include <QQueue>
#include <QWaitCondition>
#include <QString>
#include "googlefilesync.h"
#include "lib/src/storageformat.h"

struct FileAnalysisRequest
{
    GoogleFileSync *syncItem;
    QString localFilePath;
    QString archiveFilePath;
    QString expectedFileId;
    QString expectedMd5Sum;
    StorageFormat storageFormat;
};

struct FileAnalysisUpdate
{
    enum Type {
        Started,
        Completed
    };

    Type type;
    GoogleFileSync *syncItem;
    bool needsSync;
};

class GoogleSyncData
{
public:
    GoogleSyncData();

    QMutex mutex;
    bool m_keepRunning;
    QAtomicInt jobsCount;
    QWaitCondition waitCondition;
    //! @brief Files waiting for MD5 comparison
    QQueue<FileAnalysisRequest> m_analysisQueue;
    QQueue<FileAnalysisUpdate> m_analysisUpdates;
    bool m_updateNotificationPending = false;
};
