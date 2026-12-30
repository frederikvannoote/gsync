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
    , m_numberOfItems(0)
    , m_numberOfUnknownItems(0)
    , m_numberOfOutOfSyncItems(0)
    , m_numberOfSyncedItems(0)
    , m_queuedUnknownItems(0)
    , m_queuedOutOfSyncItems(0)
    , m_queuedSyncedItems(0)
    , m_runningSyncs(0)
    , m_maxRunningSyncs(qBound(MinimumParallelSyncs, maxRunningSyncs, MaximumParallelSyncs))
    , m_started(false)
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
    m_queuedFiles.insert(fs);
    updateQueuedStateCount(fs->state(), 1);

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

void GoogleSync::start()
{
    m_started = true;
    m_numberOfItems = m_syncQueue.count();
    Q_EMIT numberOfFilesChanged(m_numberOfItems);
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
    while (m_runningSyncs < m_maxRunningSyncs && !m_syncQueue.isEmpty())
    {
        GoogleFileSync *fs = m_syncQueue.dequeue();
        if (m_queuedFiles.remove(fs))
            updateQueuedStateCount(m_fileStates.value(fs), -1);

        while (!m_syncQueue.isEmpty() && fs->state() == GoogleFileSync::State::SYNCED)
        {
            fs = m_syncQueue.dequeue();
            if (m_queuedFiles.remove(fs))
                updateQueuedStateCount(m_fileStates.value(fs), -1);
        }

        if (fs->state() != GoogleFileSync::State::SYNCED)
        {
            connect(fs, &GoogleFileSync::completed, this, &GoogleSync::onComplete);

            fs->synchronize();

            m_runningSyncs++;
            Q_EMIT runningSyncsChanged(m_runningSyncs);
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

    const GoogleFileSync::State previousState = fileState.value();
    fileState.value() = state;

    if (previousState != state && m_queuedFiles.contains(fs))
    {
        updateQueuedStateCount(previousState, -1);
        updateQueuedStateCount(state, 1);
    }

    scheduleStatusCounts();
}

void GoogleSync::onAnalysisUpdatesAvailable()
{
    if (!m_analysisUpdateTimer.isActive())
        m_analysisUpdateTimer.start();
}

void GoogleSync::processAnalysisUpdates()
{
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

void GoogleSync::updateQueuedStateCount(GoogleFileSync::State state, int change)
{
    switch (state)
    {
    case GoogleFileSync::State::UNKNOWN:
        m_queuedUnknownItems += change;
        break;
    case GoogleFileSync::State::OUTOFSYNC:
        m_queuedOutOfSyncItems += change;
        break;
    case GoogleFileSync::State::SYNCED:
        m_queuedSyncedItems += change;
        break;
    default:
        break;
    }
}

void GoogleSync::scheduleStatusCounts()
{
    if (!m_statusCountTimer.isActive())
        m_statusCountTimer.start();
}

void GoogleSync::emitStatusCounts()
{
    const int numberOfSyncedItems = m_numberOfItems
            - (m_syncQueue.count() - m_queuedSyncedItems);

    if (m_queuedUnknownItems != m_numberOfUnknownItems)
    {
        m_numberOfUnknownItems = m_queuedUnknownItems;
        Q_EMIT unknownItemsChanged(m_numberOfUnknownItems);
    }
    if (m_queuedOutOfSyncItems != m_numberOfOutOfSyncItems)
    {
        m_numberOfOutOfSyncItems = m_queuedOutOfSyncItems;
        Q_EMIT outOfSyncItemsChanged(m_numberOfOutOfSyncItems);
    }
    if (numberOfSyncedItems != m_numberOfSyncedItems)
    {
        m_numberOfSyncedItems = numberOfSyncedItems;
        Q_EMIT syncedItemsChanged(m_numberOfSyncedItems);
    }
}

void GoogleSync::onComplete()
{
    m_runningSyncs--;
    Q_EMIT runningSyncsChanged(m_runningSyncs);

    if (!m_syncQueue.isEmpty())
        QTimer::singleShot(1, this, &GoogleSync::startNextSync);
    else if (m_runningSyncs == 0)
        Q_EMIT completed();
}
