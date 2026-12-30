#include "googlefilesync.h"
#include "googlefiledownload.h"
#include "lib/src/syncfile.h"
#include <QDir>
#include <QFile>
#include <QDebug>
#include <QMetaObject>
#include <QSaveFile>
#include <QThread>

namespace {
bool copyFileAtomically(const QString &sourcePath, const QString &destinationPath, QString &error)
{
    QFile source(sourcePath);
    if (!source.open(QIODevice::ReadOnly)) {
        error = source.errorString();
        return false;
    }

    QSaveFile destination(destinationPath);
    if (!destination.open(QIODevice::WriteOnly)) {
        error = destination.errorString();
        return false;
    }

    QByteArray buffer(1024 * 1024, Qt::Uninitialized);
    while (!source.atEnd()) {
        const qint64 bytesRead = source.read(buffer.data(), buffer.size());
        if (bytesRead < 0) {
            error = source.errorString();
            destination.cancelWriting();
            return false;
        }
        if (destination.write(buffer.constData(), bytesRead) != bytesRead) {
            error = destination.errorString();
            destination.cancelWriting();
            return false;
        }
    }

    if (!destination.commit()) {
        error = destination.errorString();
        return false;
    }
    return true;
}

bool removePlaintextFile(const QString &path, QString &error)
{
    QFile plaintext(path);
    if (!plaintext.exists() || plaintext.remove())
        return true;

    QFile::setPermissions(path, QFile::permissions(path) | QFileDevice::WriteOwner);
    if (plaintext.remove())
        return true;

    error = QStringLiteral("Could not remove plaintext file '%1': %2")
                .arg(path, plaintext.errorString());
    return false;
}
}

GoogleFileSync::GoogleFileSync(GoogleDrive &drive,
                               GoogleFile &file,
                               const QString &baseDir,
                               StorageFormat storageFormat,
                               const QString &passphrase,
                               QObject *parent)
    : QObject{parent}
    , m_drive(drive)
    , m_file(file)
    , m_baseDir(baseDir)
    , m_localFileDir(QDir(m_baseDir).filePath(m_file.path()))
    , m_localFilePath(m_localFileDir.filePath(m_file.name()))
    , m_storageFormat(storageFormat)
    , m_passphrase(passphrase)
    , m_state(UNKNOWN)
    , m_progress(-1)
    , m_syncRequested(false)
    , m_aborted(false)
    , m_pDownload(nullptr)
    , m_copyThread(nullptr)
    , m_downloaded(0)
{}

GoogleFileSync::~GoogleFileSync()
{
    if (m_copyThread)
    {
        m_copyThread->wait();
        delete m_copyThread;
        m_copyThread = nullptr;
    }

    if (m_pDownload) {
        GoogleFileDownload *download = m_pDownload;
        m_pDownload = nullptr;
        m_drive.cancelDownload(download);
    }
}

void GoogleFileSync::setState(State s)
{
    m_state = s;
    Q_EMIT stateChanged(m_state);
}

int GoogleFileSync::progress() const
{
    return m_progress;
}

const GoogleFile &GoogleFileSync::file() const
{
    return m_file;
}

QDir GoogleFileSync::localFileDir() const
{
    return m_localFileDir;
}

QString GoogleFileSync::localFilePath() const
{
    return m_localFilePath;
}

QString GoogleFileSync::archiveFilePath() const
{
    return m_localFilePath + ".gsync";
}

QString GoogleFileSync::storageFilePath() const
{
    return m_storageFormat == StorageFormat::ENCRYPTED ? archiveFilePath() : m_localFilePath;
}

QString GoogleFileSync::toString(State s)
{
    switch (s)
    {
    case ANALYZING:
        return tr("Analyzing");
    case OUTOFSYNC:
        return tr("Out of sync");
    case SYNCING:
        return tr("Syncing");
    case SYNCED:
        return tr("In sync");
    case UNKNOWN:
    default:
        return tr("Unknown");
    }
}

void GoogleFileSync::applyAnalysisResult(bool needsSync)
{
    if (m_aborted)
        return;

    const bool syncWasRequested = m_syncRequested;
    m_syncRequested = false;

    if (needsSync)
    {
        setState(State::OUTOFSYNC);
        if (syncWasRequested)
            synchronize();
    }
    else
    {
        m_progress = 100;
        setState(State::SYNCED);
        Q_EMIT completed();
    }
}

void GoogleFileSync::synchronize()
{
    if (m_aborted)
        return;

    if (m_state == State::UNKNOWN || m_state == State::ANALYZING)
    {
        m_syncRequested = true;
    }
    else if (m_state == State::OUTOFSYNC)
    {
        m_syncRequested = false;
        m_downloaded = 0;
        m_pDownload = m_drive.download(m_file);
        if (!m_pDownload)
        {
            qCritical() << "Could not start download for" << m_localFilePath;
            setState(State::OUTOFSYNC);
            Q_EMIT completed();
            return;
        }

        connect(m_pDownload, &GoogleFileDownload::completed, this, &GoogleFileSync::onDownloadComplete);
        connect(m_pDownload, &GoogleFileDownload::progress, this, &GoogleFileSync::onProgressChanged);
        connect(m_pDownload, &GoogleFileDownload::failed, this, &GoogleFileSync::onDownloadFailed);

        setState(State::SYNCING);

        m_progress = 0;
        Q_EMIT progressChanged(m_progress);

        Q_EMIT started();
    }
}

void GoogleFileSync::abort(bool wasRunning)
{
    if (m_aborted)
        return;

    m_aborted = true;
    m_syncRequested = false;

    if (m_copyThread)
        return;

    if (m_pDownload) {
        GoogleFileDownload *download = m_pDownload;
        m_pDownload = nullptr;
        m_drive.cancelDownload(download);
    }

    if (m_state != State::SYNCED)
        setState(State::OUTOFSYNC);

    if (wasRunning)
        Q_EMIT completed();
}

void GoogleFileSync::onDownloadComplete()
{
    const QString localFileDir = this->localFileDir().path();
    const QString localFilePath = this->localFilePath();
    const QString storageFilePath = this->storageFilePath();
    const QString downloadedFilePath = m_pDownload->file.fileName();
    const GoogleFile file = m_file;
    const StorageFormat storageFormat = m_storageFormat;
    const QString passphrase = m_passphrase;
    if (!m_pDownload->file.flush())
    {
        const QString error = m_pDownload->file.errorString();
        onFileCopyFinished(false, error);
        return;
    }
    m_pDownload->file.close();

    m_copyThread = QThread::create([this, localFileDir, localFilePath,
                                    storageFilePath, downloadedFilePath, file, storageFormat, passphrase]() {
        QString error;
        bool success = QDir().mkpath(localFileDir);
        if (success)
        {
            if (storageFormat == StorageFormat::ENCRYPTED) {
                SyncFile storedFile(file.id(), file.name(), file.md5Sum(), file.lastModified(),
                                    storageFormat);
                success = storedFile.store(downloadedFilePath, storageFilePath, passphrase);
                if (!success)
                    error = QStringLiteral("Could not encrypt or store downloaded file.");
            } else {
                success = copyFileAtomically(downloadedFilePath, storageFilePath, error);
            }
        }
        else
        {
            error = QStringLiteral("Could not create destination directory: %1").arg(localFileDir);
        }

        QMetaObject::invokeMethod(this, [this, success, error, localFilePath, storageFormat]() mutable {
            if (success && storageFormat == StorageFormat::ENCRYPTED
                && !removePlaintextFile(localFilePath, error)) {
                success = false;
                qCritical() << "Encrypted copy was stored, but plaintext remains:" << error;
            }
            onFileCopyFinished(success, error);
        }, Qt::QueuedConnection);
    });
    m_copyThread->start();
}

void GoogleFileSync::onDownloadFailed()
{
    qCritical() << "Download failed for" << m_localFilePath;
    delete m_pDownload;
    m_pDownload = nullptr;
    setState(State::OUTOFSYNC);
    Q_EMIT completed();
}

void GoogleFileSync::onFileCopyFinished(bool success, const QString &error)
{
    if (m_copyThread)
    {
        m_copyThread->wait();
        delete m_copyThread;
        m_copyThread = nullptr;
    }

    if (!success)
    {
        qCritical() << "Failed to store downloaded file at" << localFilePath() << ":" << error;
        delete m_pDownload;
        m_pDownload = nullptr;
        setState(State::OUTOFSYNC);
        Q_EMIT completed();
        return;
    }

    delete m_pDownload;
    m_pDownload = nullptr;

    setState(State::SYNCED);
    Q_EMIT completed();
}

void GoogleFileSync::onProgressChanged(qint64 value)
{
    qint64 max = 0;
    if (m_pDownload)
        max = m_pDownload->fileSize();

    if (max > 0)
    {
        m_progress = ceil((value*100) / max);

        Q_EMIT progressChanged(m_progress);
    }
}

GoogleFileSync::State GoogleFileSync::state() const
{
    return m_state;
}

/**
 * @brief Utility function to calculate the MD5 hash of a local file.
 * @param filePath The path to the file.
 * @return The MD5 checksum as a hex string, or an empty string on error.
 */
QString GoogleFileSync::calculateMd5Sum(const QString &filePath)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        qCritical() << "Cannot open file for MD5 calculation:" << filePath;
        return QString();
    }

    QCryptographicHash hash(QCryptographicHash::Md5);

    // Read the file in chunks to handle large files efficiently without loading the whole file into memory.
    const int chunkSize = 1024 * 1024; // 1MB chunks
    while (!file.atEnd()) {
        hash.addData(file.read(chunkSize));
    }

    file.close();

    // Return the MD5 hash as a hexadecimal string
    return hash.result().toHex();
}
