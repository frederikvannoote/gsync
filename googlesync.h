#pragma once

#include <QObject>
#include <QHash>
#include <QQueue>
#include <QSet>
#include <QTimer>
#include "googledrive.h"
#include "googlefile.h"
#include "googlefilesync.h"
#include "lib/src/storageformat.h"
class GoogleSyncData;


class GoogleSync : public QObject
{
    Q_OBJECT
public:
    static constexpr int MinimumParallelSyncs = 1;
    static constexpr int MaximumParallelSyncs = 10;

    explicit GoogleSync(GoogleDrive &drive, int maxRunningSyncs = 10, QObject *parent = nullptr);
    virtual ~GoogleSync();

    void setBaseDir(const QString &baseDirectory);
    QString baseDir() const;
    void setStorageOptions(StorageFormat storageFormat, const QString &passphrase = {});
    void setMaxRunningSyncs(int maxRunningSyncs);
    int maxRunningSyncs() const;

    void add(GoogleFile &file);

    QVector<GoogleFileSync*> files() const;

    int runningSyncs() const;
    int pendingSyncCount() const;
    void abortSyncs();

public Q_SLOTS:
    void start();

Q_SIGNALS:
    void started();
    void completed();
    void abortCompleted();

    void numberOfFilesChanged(int files);
    void runningSyncsChanged(int runningSyncs);
    void unknownItemsChanged(int unknown);
    void analyzingItemsChanged(int analyzing);
    void outOfSyncItemsChanged(int outOfSync);
    void syncingItemsChanged(int syncing);
    void syncedItemsChanged(int inSync);

private Q_SLOTS:
    void startNextSync();
    void onAnalysisUpdatesAvailable();
    void processAnalysisUpdates();
    void onStateChanged(const GoogleFileSync::State &state);
    void onComplete();

private:
    void scheduleStatusCounts();
    void emitStatusCounts();

    GoogleDrive &m_drive;
    QString m_baseDir;
    StorageFormat m_storageFormat = StorageFormat::RAW;
    QString m_passphrase;
    QTimer m_statusCountTimer;
    QTimer m_analysisUpdateTimer;

    QSharedPointer<GoogleSyncData> m_analysisData;

    //! @brief Files waiting for download/sync (after analysis)
    QQueue<GoogleFileSync *> m_syncQueue;
    QHash<GoogleFileSync*, GoogleFileSync::State> m_fileStates;

    int m_numberOfUnknownItems;
    int m_numberOfAnalyzingItems;
    int m_numberOfOutOfSyncItems;
    int m_numberOfSyncingItems;
    int m_numberOfSyncedItems;
    int m_runningSyncs;
    int m_maxRunningSyncs;
    bool m_started;
    bool m_aborting;
    QSet<GoogleFileSync*> m_activeSyncs;
};
