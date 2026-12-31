#include "googlesync.h"
#include "googlesyncdata.h"
#include "fileanalyzerunnable.h"
#include <QTimer>
#include <QThreadPool>


GoogleSync::GoogleSync(GoogleDrive &drive, int maxRunningSyncs, QObject *parent)
    : QObject{parent}
    , m_drive(drive)
    , m_baseDir()
    , m_statusCountTimer()
    , m_analysisUpdateTimer()
    , m_analysisData(new GoogleSyncData())
    , m_syncQueue()
    , m_numberOfUnknownItems(0)
    , m_numberOfAnalyzingItems(0)
    , m_numberOfOutOfSyncItems(0)
    , m_numberOfSyncingItems(0)
    , m_numberOfSyncedItems(0)
    , m_runningSyncs(0)
    , m_maxRunningSyncs(qBound(MinimumParallelSyncs, maxRunningSyncs, MaximumParallelSyncs))
    , m_started(false)
    , m_aborting(false)
{
    m_analysisData->m_keepRunning = true;
    m_statusCountTimer.setSingleShot(true);
    m_statusCountTimer.setInterval(50);
    connect(&m_statusCountTimer, &QTimer::timeout,
            this, &GoogleSync::emitStatusCounts);
    m_analysisUpdateTimer.setSingleShot(true);
    m_analysisUpdateTimer.setInterval(0);
    connect(&m_analysisUpdateTimer, &QTimer::timeout,
            this, &GoogleSync::processAnalysisUpdates);

    // Start a bunch of analyzers. They will analyze the file asynchronously.
    QThreadPool *pool = QThreadPool::globalInstance();
    for (int i = 0; i < pool->maxThreadCount(); ++i)
    {
        FileAnalyzeRunnable *analyzer = new FileAnalyzeRunnable(m_analysisData);
        connect(analyzer, &FileAnalyzeRunnable::analysisUpdatesAvailable,
                this, &GoogleSync::onAnalysisUpdatesAvailable, Qt::QueuedConnection);
        pool->start(analyzer);
    }
}

GoogleSync::~GoogleSync()
{
    m_syncQueue.clear();

    {
        QMutexLocker<QMutex> locker(&m_analysisData->mutex);
        m_analysisData->m_keepRunning = false;
    }

    m_analysisData->waitCondition.wakeAll();

    QThreadPool::globalInstance()->waitForDone();
}

void GoogleSync::setBaseDir(const QString &baseDirectory)
{
    m_baseDir = baseDirectory;
}

QString GoogleSync::baseDir() const
{
    return m_baseDir;
}

void GoogleSync::setStorageOptions(StorageFormat storageFormat, const QString &passphrase)
{
    m_storageFormat = storageFormat;
    m_passphrase = passphrase;
}

void GoogleSync::setMaxRunningSyncs(int maxRunningSyncs)
{
    const int boundedMax = qBound(MinimumParallelSyncs, maxRunningSyncs, MaximumParallelSyncs);
    if (m_maxRunningSyncs == boundedMax)
        return;

    const bool increased = boundedMax > m_maxRunningSyncs;
    m_maxRunningSyncs = boundedMax;
    if (m_started && increased && !m_syncQueue.isEmpty())
        startNextSync();
}

int GoogleSync::maxRunningSyncs() const
{
    return m_maxRunningSyncs;
}

void GoogleSync::add(GoogleFile &file)
{
    GoogleFileSync *fs = new GoogleFileSync(
        m_drive, file, m_baseDir, m_storageFormat, m_passphrase, this);
    connect(fs, &GoogleFileSync::stateChanged, this, &GoogleSync::onStateChanged);
    m_fileStates.insert(fs, fs->state());

    // Add to analyze queue.
    {
        QMutexLocker locker(&m_analysisData->mutex);
        m_analysisData->m_analysisQueue.enqueue(
                {fs,
                 fs->localFilePath(),
                 fs->archiveFilePath(),
                 fs->file().id(),
                 fs->file().md5Sum(),
                 m_storageFormat});
    }

    // Add to synchronize queue
    m_syncQueue.enqueue(fs);
}

QVector<GoogleFileSync *> GoogleSync::files() const
{
    return m_syncQueue.toVector();
}

int GoogleSync::runningSyncs() const
{
    return m_runningSyncs;
}

int GoogleSync::pendingSyncCount() const
{
    return m_runningSyncs + m_syncQueue.size();
}

void GoogleSync::abortSyncs()
{
    if (m_aborting)
        return;

    const bool hadRunningSyncs = m_runningSyncs > 0;
    m_aborting = true;
    m_syncQueue.clear();

    {
        QMutexLocker<QMutex> locker(&m_analysisData->mutex);
        m_analysisData->m_keepRunning = false;
        m_analysisData->m_analysisQueue.clear();
    }
    m_analysisData->waitCondition.wakeAll();

    const auto files = m_fileStates.keys();
    for (GoogleFileSync *file : files)
        file->abort(m_activeSyncs.contains(file));

    scheduleStatusCounts();
    if (!hadRunningSyncs)
        Q_EMIT abortCompleted();
}

void GoogleSync::start()
{
    if (m_aborting)
        return;

    m_started = true;
    Q_EMIT numberOfFilesChanged(m_syncQueue.count());
    Q_EMIT started();
    scheduleStatusCounts();

    // Start analyzers (protected by mutex)
    {
        QMutexLocker<QMutex> locker(&m_analysisData->mutex);
        QThreadPool *pool = QThreadPool::globalInstance();
        {
            for (int i = 0; i < pool->maxThreadCount(); ++i)
                m_analysisData->waitCondition.wakeOne();
        }
    }

    startNextSync();
}

void GoogleSync::startNextSync()
{
    if (m_aborting)
        return;

    while (m_runningSyncs < m_maxRunningSyncs && !m_syncQueue.isEmpty())
    {
        GoogleFileSync *fs = m_syncQueue.dequeue();

        while (!m_syncQueue.isEmpty() && fs->state() == GoogleFileSync::State::SYNCED)
            fs = m_syncQueue.dequeue();

        if (fs->state() != GoogleFileSync::State::SYNCED)
        {
            connect(fs, &GoogleFileSync::completed, this, &GoogleSync::onComplete);

            m_activeSyncs.insert(fs);
            m_runningSyncs++;
            Q_EMIT runningSyncsChanged(m_runningSyncs);
            fs->synchronize();
        }
    }

    scheduleStatusCounts();

    if (m_syncQueue.isEmpty() && m_runningSyncs == 0)
        Q_EMIT completed();
}

void GoogleSync::onStateChanged(const GoogleFileSync::State &state)
{
    GoogleFileSync *fs = qobject_cast<GoogleFileSync*>(sender());
    if (!fs)
        return;

    auto fileState = m_fileStates.find(fs);
    if (fileState == m_fileStates.end())
        return;

    fileState.value() = state;

    scheduleStatusCounts();
}

void GoogleSync::onAnalysisUpdatesAvailable()
{
    if (!m_analysisUpdateTimer.isActive())
        m_analysisUpdateTimer.start();
}

void GoogleSync::processAnalysisUpdates()
{
    if (m_aborting) {
        QMutexLocker locker(&m_analysisData->mutex);
        m_analysisData->m_analysisUpdates.clear();
        m_analysisData->m_updateNotificationPending = false;
        return;
    }

    QQueue<FileAnalysisUpdate> updates;
    bool hasPendingUpdates = false;
    {
        QMutexLocker locker(&m_analysisData->mutex);
        constexpr int maxUpdatesPerTurn = 100;
        for (int i = 0; i < maxUpdatesPerTurn && !m_analysisData->m_analysisUpdates.isEmpty(); ++i)
            updates.enqueue(m_analysisData->m_analysisUpdates.dequeue());

        hasPendingUpdates = !m_analysisData->m_analysisUpdates.isEmpty();
        if (!hasPendingUpdates)
            m_analysisData->m_updateNotificationPending = false;
    }

    while (!updates.isEmpty())
    {
        const FileAnalysisUpdate update = updates.dequeue();
        if (!update.syncItem)
            continue;

        if (update.type == FileAnalysisUpdate::Started)
            update.syncItem->setState(GoogleFileSync::State::ANALYZING);
        else
            update.syncItem->applyAnalysisResult(update.needsSync);
    }

    if (hasPendingUpdates)
        m_analysisUpdateTimer.start();
}

void GoogleSync::scheduleStatusCounts()
{
    if (!m_statusCountTimer.isActive())
        m_statusCountTimer.start();
}

void GoogleSync::emitStatusCounts()
{
    int unknownItems = 0;
    int analyzingItems = 0;
    int outOfSyncItems = 0;
    int syncingItems = 0;
    int syncedItems = 0;

    for (auto it = m_fileStates.cbegin(); it != m_fileStates.cend(); ++it) {
        switch (it.value()) {
        case GoogleFileSync::State::UNKNOWN:
            ++unknownItems;
            break;
        case GoogleFileSync::State::ANALYZING:
            ++analyzingItems;
            break;
        case GoogleFileSync::State::OUTOFSYNC:
            ++outOfSyncItems;
            break;
        case GoogleFileSync::State::SYNCING:
            ++syncingItems;
            break;
        case GoogleFileSync::State::SYNCED:
            ++syncedItems;
            break;
        }
    }

    if (unknownItems != m_numberOfUnknownItems) {
        m_numberOfUnknownItems = unknownItems;
        Q_EMIT unknownItemsChanged(m_numberOfUnknownItems);
    }
    if (analyzingItems != m_numberOfAnalyzingItems) {
        m_numberOfAnalyzingItems = analyzingItems;
        Q_EMIT analyzingItemsChanged(m_numberOfAnalyzingItems);
    }
    if (outOfSyncItems != m_numberOfOutOfSyncItems) {
        m_numberOfOutOfSyncItems = outOfSyncItems;
        Q_EMIT outOfSyncItemsChanged(m_numberOfOutOfSyncItems);
    }
    if (syncingItems != m_numberOfSyncingItems) {
        m_numberOfSyncingItems = syncingItems;
        Q_EMIT syncingItemsChanged(m_numberOfSyncingItems);
    }
    if (syncedItems != m_numberOfSyncedItems) {
        m_numberOfSyncedItems = syncedItems;
        Q_EMIT syncedItemsChanged(m_numberOfSyncedItems);
    }
}

void GoogleSync::onComplete()
{
    GoogleFileSync *fs = qobject_cast<GoogleFileSync*>(sender());
    if (!fs || !m_activeSyncs.remove(fs))
        return;

    m_runningSyncs--;
    Q_EMIT runningSyncsChanged(m_runningSyncs);

    if (m_aborting) {
        if (m_runningSyncs == 0)
            Q_EMIT abortCompleted();
        return;
    }

    if (!m_syncQueue.isEmpty())
        QTimer::singleShot(1, this, &GoogleSync::startNextSync);
    else if (m_runningSyncs == 0)
        Q_EMIT completed();
}
