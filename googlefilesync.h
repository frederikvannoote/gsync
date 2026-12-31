#pragma once

#include <QObject>
#include <QDir>
#include "lib/src/storageformat.h"
#include "googledrive.h"
#include "googlefile.h"
class GoogleFileDownload;
class QThread;


class GoogleFileSync : public QObject
{
    Q_OBJECT
public:
    GoogleFileSync(GoogleDrive &drive,
                   GoogleFile &file,
                   const QString &baseDir,
                   StorageFormat storageFormat = StorageFormat::RAW,
                   const QString &passphrase = {},
                   QObject *parent = nullptr);
    ~GoogleFileSync() override;

    enum State
    {
        UNKNOWN,
        ANALYZING,
        OUTOFSYNC,
        SYNCING,
        SYNCED
    };
    State state() const;
    void setState(State s);

    int progress() const;

    const GoogleFile& file() const;

    //! @brief Directory where the local file resides.
    QDir localFileDir() const;
    //! @brief Path of the local file.
    QString localFilePath() const;
    QString archiveFilePath() const;
    QString storageFilePath() const;

    static QString toString(State s);
    static QString calculateMd5Sum(const QString &filePath);

public Q_SLOTS:
    void applyAnalysisResult(bool needsSync);
    void synchronize();
    void abort(bool wasRunning);

Q_SIGNALS:
    void started();
    void completed();
    void progressChanged(int value);
    void stateChanged(const State &state);

private Q_SLOTS:
    void onDownloadComplete();
    void onDownloadFailed();
    void onProgressChanged(qint64 value);
    void onFileCopyFinished(bool success, const QString &error);

private:
    GoogleDrive &m_drive;
    GoogleFile m_file;
    const QString m_baseDir;
    const QDir m_localFileDir;
    const QString m_localFilePath;
    const StorageFormat m_storageFormat;
    const QString m_passphrase;

    State m_state;
    int m_progress;
    bool m_syncRequested;
    bool m_aborted;

    GoogleFileDownload *m_pDownload;
    QThread *m_copyThread;
    qint64 m_downloaded;
};
