#include "googledrive.h"
#include "googleauthenticator.h"
#include "googlefiledownload.h"
#include <QTimer>
#include <QFile>
#include <QFileInfo>
#include <QPointer>


GoogleDrive::GoogleDrive(GoogleFileList &fileList, GoogleAuthenticator &authenticator, QObject *parent)
    : QObject(parent),
    m_files(fileList),
    m_authenticator(authenticator),
    m_fileDiscoveryBusy(false),
    m_netManager()
{
    // Connect the network manager to our reply handler for the file list
    connect(&m_netManager, &QNetworkAccessManager::finished, this, &GoogleDrive::onFileListReplyFinished);
}

GoogleDrive::~GoogleDrive()
{
    const auto downloads = m_activeDownloads.values();
    for (GoogleFileDownload *localFile : downloads)
        cancelDownload(localFile);
}

bool GoogleDrive::discoveringFiles() const
{
    return m_fileDiscoveryBusy;
}

void GoogleDrive::startFileDiscovery()
{
    if (!m_fileDiscoveryBusy)
    {
        m_fileDiscoveryBusy = true;
        Q_EMIT fileDiscoveryStarted();

        // Queue the next retrieval up into the event queue
        QTimer::singleShot(1, this, [this]() {
            retrieveFiles();
        });
    }
}

void GoogleDrive::stopFileDiscovery()
{
    if (m_fileDiscoveryBusy)
    {
        m_fileDiscoveryBusy = false;
        Q_EMIT fileDiscoveryStopped();
    }
}

GoogleFileDownload* GoogleDrive::download(GoogleFile &file)
{
    // Prevent downloading folders or Google native files
    if (file.type().startsWith("application/vnd.google-apps.")) {
        qDebug() << "Skipping download for native Google file:" << file.name();
        return nullptr;
    }

    // Open the local file for writing (and fail if we can't)
    GoogleFileDownload *localFile = new GoogleFileDownload(file.id(), this);
    if (!localFile->file.open())
    {
        qCritical() << "Failed to open file for writing:" << localFile->file.fileName();
        delete localFile;
        return nullptr;
    }

    m_activeDownloads.insert(localFile);
    qDebug() << "Attempting to download file:" << file.name() << "to:" << localFile->file.fileName();
    performDownload(localFile);

    return localFile;
}

void GoogleDrive::cancelDownload(GoogleFileDownload *localFile)
{
    if (!localFile)
        return;

    m_activeDownloads.remove(localFile);
    QNetworkReply *reply = m_downloadReplies.take(localFile);
    if (reply) {
        disconnect(reply, nullptr, this, nullptr);
        reply->abort();
        reply->deleteLater();
    }

    const QString temporaryPath = localFile->file.fileName();
    if (localFile->file.isOpen())
        localFile->file.close();
    delete localFile;
    if (!temporaryPath.isEmpty() && QFile::exists(temporaryPath)
        && !QFile::remove(temporaryPath)) {
        qWarning() << "Could not remove canceled download temporary file:" << temporaryPath;
    }
}

void GoogleDrive::retrieveFiles(const QString &pageToken)
{
    if (!m_fileDiscoveryBusy)
        return;

    qDebug() << "GoogleDrive client attempting to list files...";

    // The Drive API endpoint for listing files
    QUrl driveUrl("https://www.googleapis.com/drive/v3/files");

    QUrlQuery query;
    query.addQueryItem("pageSize", "1000");
    if (!pageToken.isEmpty())
        query.addQueryItem("pageToken", pageToken);
    query.addQueryItem("fields", "nextPageToken, files(id, name, mimeType, size, md5Checksum, parents, modifiedTime)");
    query.addQueryItem("corpora", "user");
    query.addQueryItem("q", "trashed=false");
    driveUrl.setQuery(query);

    QNetworkRequest request(driveUrl);

    // IMPORTANT: Set the Authorization header with the Bearer token
    QString token = m_authenticator.token();
    if (token.isEmpty()) {
        qCritical() << "Access token is empty! Cannot list files.";
        Q_EMIT fileDiscoveryFailed(QStringLiteral("Google Drive authentication returned an empty access token."));
        stopFileDiscovery();
        return;
    }
    request.setRawHeader("Authorization", QString("Bearer %1").arg(token).toUtf8());

    // Send the GET request
    QNetworkReply *reply = m_netManager.get(request);
    reply->setProperty("RequestType", "FileList");
}

void GoogleDrive::onFileListReplyFinished(QNetworkReply *reply)
{
    if (reply->property("RequestType").toString() == "FileList") {
        if (reply->error() != QNetworkReply::NoError) {
            const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            QString errorMessage = reply->errorString();
            if (httpStatus > 0)
                errorMessage += QStringLiteral(" (HTTP %1)").arg(httpStatus);
            qCritical() << "\n--- Drive API Request Failed ---";
            qCritical() << "Error:" << reply->errorString();
            qCritical() << "Network error code:" << reply->error();
            qCritical() << "HTTP status:" << httpStatus;
            qCritical() << "URL:" << reply->url();
            qCritical() << "Response Body:" << reply->readAll();
            qCritical() << "------------------------------\n";
            Q_EMIT fileDiscoveryFailed(errorMessage);
            stopFileDiscovery();
        } else {
            QByteArray responseData = reply->readAll();
            QJsonDocument doc = QJsonDocument::fromJson(responseData);
            if (!doc.isObject() || !doc.object().value(QStringLiteral("files")).isArray()) {
                qWarning() << "Google Drive returned an invalid file-list response:"
                           << responseData;
                Q_EMIT fileDiscoveryFailed(
                    QStringLiteral("Google Drive returned an invalid file-list response."));
                stopFileDiscovery();
                reply->deleteLater();
                return;
            }

            QJsonObject root = doc.object();

            qDebug() << "\n--- Drive File List Received Successfully ---";

            // Queue the next retrieval up into the event queue
            static int a = 0;
            a++;

            QJsonArray files = root["files"].toArray();
            qDebug() << "Total files listed (up to 10):" << files.size();

            for (const QJsonValue &value : files) {
                QJsonObject file = value.toObject();
                QString parentId;
                QStringList parents;
                if (file.contains("parents") && file["parents"].isArray()) {
                    QJsonArray parentsArray = file["parents"].toArray();
                    if (!parentsArray.isEmpty()) {
                        // Files can have multiple parents; we use the first one for simplicity
                        parentId = parentsArray.first().toString();
                        for (const auto& element: parentsArray) {
                            parents.append(element.toVariant().toString());
                        }
                    }
                }

                const QString id = file["id"].toString();
                const QString name = file["name"].toString();
                const QString md5Sum = file["md5Checksum"].toString();
                const QString mimeType = file["mimeType"].toString();
                const int size = file["size"].toInt();
                const QDateTime lastModified = QDateTime::fromString(file["modifiedTime"].toString(), Qt::ISODate);

                GoogleFile gf(id, name, md5Sum, parents, mimeType, lastModified, size);
                m_files.add(gf);

                qDebug() << "  - Name:" << name
                         << "| ID:" << id
                         << "| Type:" << mimeType
                         << "| Size:" << size
                         << "| MD5Checksum:" << md5Sum
                         << "| Parent:" << parentId
                         << "| Last modified:" << lastModified;
            }

            if (m_fileDiscoveryBusy) {
                const QString nextPageToken = root.value("nextPageToken").toString();
                if (!nextPageToken.isEmpty()) {
                    QTimer::singleShot(1, this, [this, nextPageToken]() {
                        retrieveFiles(nextPageToken);
                    });
                } else {
                    qInfo() << "File discovery is complete.";
                    stopFileDiscovery();
                }
            }
        }
        reply->deleteLater();
    }
}

/**
     * @brief Slot called when new data is available during a file download.
     * This streams the incoming data chunk directly to the local file.
     */
void GoogleDrive::onFileDownloadReadyRead()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;

    GoogleFileDownload *localFile = reply->property("LocalFileHandle").value<GoogleFileDownload*>();
    if (localFile)
    {
        const QByteArray data = reply->readAll();
        const int statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (statusCode >= 400)
        {
            QByteArray responseBody = reply->property("ResponseBody").toByteArray();
            responseBody.append(data);
            reply->setProperty("ResponseBody", responseBody);
            return;
        }

        // Handle file size
        if (localFile->fileSize() < 0)
        { // Check if we haven't recorded the size yet
            qint64 totalFileSize = reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();

            // Store the size for progress tracking
            localFile->setFileSize(totalFileSize);
        }

        // Store data
        if (localFile->file.isOpen())
        {
            localFile->file.write(data);
            localFile->increaseDownloaded(data.size());
        }
    }
}

/**
     * @brief Slot called when a file download is completed (successfully or with error).
     * This handles file closure and cleanup.
     */
void GoogleDrive::onFileDownloadFinished()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;

    GoogleFileDownload *localFile = reply->property("LocalFileHandle").value<GoogleFileDownload*>();
    if (localFile)
        m_downloadReplies.remove(localFile);
    QString localPath = reply->property("LocalFilePath").toString();

    if (!localFile) {
        reply->deleteLater();
        return;
    }

    if (reply->error() != QNetworkReply::NoError) {
        const QString errorString = reply->errorString();
        if (errorString.contains("GOAWAY") && localFile->retry() < 10)
        {
            localFile->increaseRetry();

            // Cleanup current download and start over
            qWarning() << "Download of" << localFile->file.fileName() << "failed. Performing a retry. (attempt" << localFile->retry() << ")";

            // Truncate the file. This sets the file size to 0, discarding all content.
            // It also automatically moves the write pointer to the beginning (position 0).
            if (!localFile->file.resize(0)) {
                qCritical() << "Failed to resize temporary file to 0.";
            }

            // Explicitly seek to the beginning (optional after resize(0), but good practice).
            localFile->file.seek(0);

            // Restart the download (with standoff)
            const QPointer<GoogleFileDownload> guardedFile(localFile);
            QTimer::singleShot((2^localFile->retry()) * 60, this, [this, guardedFile]() {
                if (guardedFile && m_activeDownloads.contains(guardedFile))
                    performDownload(guardedFile);
            });
        }
        else
        {
            qCritical() << "\n--- File Download Failed ---";
            qCritical() << "Error:" << errorString;
            qCritical() << "Network error code:" << reply->error();
            qCritical() << "HTTP status:" << reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            qCritical() << "URL:" << reply->url();
            qCritical() << "Response Body:" << reply->property("ResponseBody").toByteArray();
            qCritical() << "--------------------------\n";

            if (localFile)
            {
                localFile->file.close();
                m_activeDownloads.remove(localFile);
                Q_EMIT localFile->failed();
            }
        }
    } else {
        qInfo() << "\n--- File Download Complete! ---";
        qInfo() << "File saved successfully to:" << localPath;
        qInfo() << "File size:" << QFileInfo(localPath).size() << "bytes";
        qInfo() << "-----------------------------\n";

        if (localFile)
        {
            m_activeDownloads.remove(localFile);
            Q_EMIT localFile->completed();
        }
    }

    reply->deleteLater();
}

void GoogleDrive::performDownload(GoogleFileDownload *localFile)
{
    if (!localFile || !m_activeDownloads.contains(localFile))
        return;

    // Prepare the authenticated download request
    // The '?alt=media' parameter is crucial for downloading the file content.
    QUrl downloadUrl(QString("https://www.googleapis.com/drive/v3/files/%1?alt=media").arg(localFile->id()));
    QNetworkRequest request(downloadUrl);
    request.setRawHeader("Authorization", QString("Bearer %1").arg(m_authenticator.token()).toUtf8());

    QNetworkReply *reply = m_netManager.get(request);
    m_downloadReplies.insert(localFile, reply);

    // Set properties and connect streaming signals
    reply->setProperty("RequestType", "FileDownload");
    reply->setProperty("LocalFilePath", localFile->file.fileName());

    // Store the file handle in the reply to manage its lifecycle
    reply->setProperty("LocalFileHandle", QVariant::fromValue(localFile));

    connect(reply, &QNetworkReply::readyRead, this, &GoogleDrive::onFileDownloadReadyRead);
    connect(reply, &QNetworkReply::finished, this, &GoogleDrive::onFileDownloadFinished);
}
