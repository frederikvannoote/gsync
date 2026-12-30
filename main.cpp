#include "mainwindow.h"

#include <QApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QLocale>
#include <QTranslator>
#include <QMessageBox>
#include <QFile>
#include <QProgressDialog>
#include <QSettings>
#include <QEventLoop>
#include <QTemporaryFile>
#include "encryption.h"
#include "googleauthenticator.h"
#include "googledrive.h"
#include "googlefilelist.h"
#include "googlesync.h"
#include "lib/src/storageformat.h"
#include "syncsetupdialog.h"
#include "lib/src/syncfile.h"

namespace {
bool verifyOrCreatePassphraseCheck(const QString &directory,
                                   const QString &passphrase,
                                   QString &error)
{
    const QByteArray verifierContents("GSync encrypted storage passphrase check v1");
    const QString verifierPath = QDir(directory).filePath(".gsync-passphrase-check.gsync");

    if (QFile::exists(verifierPath)) {
        SyncFile verifier = SyncFile::fromFile(verifierPath);
        if (verifier.fileId() != QStringLiteral("gsync-passphrase-check")
            || verifier.storageFormat() != StorageFormat::ENCRYPTED) {
            error = QObject::tr("The passphrase verification file is invalid.");
            return false;
        }

        QTemporaryFile restoredFile;
        if (!restoredFile.open()) {
            error = QObject::tr("Could not create a temporary file to verify the passphrase.");
            return false;
        }
        const QString restoredPath = restoredFile.fileName();
        restoredFile.close();
        if (!verifier.restore(restoredPath, passphrase)) {
            error = QObject::tr("That passphrase does not unlock this encrypted sync folder.");
            return false;
        }

        QFile restored(restoredPath);
        if (!restored.open(QIODevice::ReadOnly) || restored.readAll() != verifierContents) {
            error = QObject::tr("The passphrase verification file could not be read.");
            return false;
        }
        return true;
    }

    QTemporaryFile sourceFile;
    if (!sourceFile.open()
        || sourceFile.write(verifierContents) != verifierContents.size()
        || !sourceFile.flush()) {
        error = QObject::tr("Could not prepare the passphrase verification file.");
        return false;
    }
    const QString sourcePath = sourceFile.fileName();
    sourceFile.close();

    SyncFile verifier(QStringLiteral("gsync-passphrase-check"),
                      QStringLiteral("GSync passphrase check"),
                      QString::fromLatin1(QCryptographicHash::hash(
                          verifierContents, QCryptographicHash::Md5).toHex()),
                      QDateTime::currentDateTime(),
                      StorageFormat::ENCRYPTED);
    if (!verifier.store(sourcePath, verifierPath, passphrase)) {
        error = QObject::tr("Could not create the encrypted passphrase verification file.");
        return false;
    }
    return true;
}
}

int main(int argc, char *argv[])
{
    QApplication a(argc, argv);

    QTranslator translator;
    const QStringList uiLanguages = QLocale::system().uiLanguages();
    for (const QString &locale : uiLanguages) {
        const QString baseName = "GSync_" + QLocale(locale).name();
        if (translator.load(":/i18n/" + baseName)) {
            a.installTranslator(&translator);
            break;
        }
    }

    const QString clientID = qEnvironmentVariable("GSYNC_CLIENT_ID", "YOUR_CLIENT_ID");
    const QString clientSecret = qEnvironmentVariable("GSYNC_CLIENT_SECRET", "YOUR_CLIENT_SECRET");

    // IMPORTANT: Check your configuration before running!
    if (clientID.contains("YOUR") || clientID.contains("YOUR")) {
        qCritical() << "ERROR: Please replace CLIENT_ID and CLIENT_SECRET in main.cpp with your actual credentials.";
        return 1;
    }

    GoogleAuthenticator auth(clientID, clientSecret);
    GoogleFileList files;
    GoogleDrive drive(files, auth);
    GoogleSync sync(drive);

    // Wait for either the stored token refresh or the browser grant to finish.
    QEventLoop authenticationLoop;
    bool authenticated = false;
    QObject::connect(&auth, &GoogleAuthenticator::authenticated, &authenticationLoop, [&]() {
        authenticated = true;
        authenticationLoop.quit();
    });
    QObject::connect(&auth, &GoogleAuthenticator::authenticationFailed,
                     &authenticationLoop, &QEventLoop::quit);

    if (auth.hasToken() && auth.loadToken())
    {
        qInfo() << "Refreshing existing authentication token.";
    }
    else
    {
        QMessageBox::information(nullptr,
                                 QObject::tr("Welcome to GSync"),
                                 QObject::tr("To configure GSync, you need to start by authenticating to your Google Drive. Select the account which you would like to sync."));

        auth.grant();
    }
    authenticationLoop.exec();
    if (!authenticated)
        return 1;

    QSettings settings(QSettings::Format::IniFormat, QSettings::Scope::UserScope, "GSync");
    const QString previousDirectory = settings.value("DestinationDirectory").toString();
    const bool previousEncryptionEnabled = settings.value("StorageEncrypted", false).toBool();
    QString destination;
    QString passphrase;
    bool encryptionEnabled = false;
    while (true) {
        SyncSetupDialog setupDialog(
            previousDirectory, previousEncryptionEnabled, Encryption::isAvailable());
        if (setupDialog.exec() != QDialog::Accepted)
            return 1;

        destination = setupDialog.directory();
        encryptionEnabled = setupDialog.encryptionEnabled();
        passphrase = setupDialog.passphrase();
        if (encryptionEnabled) {
            QString error;
            if (!verifyOrCreatePassphraseCheck(destination, passphrase, error)) {
                QMessageBox::critical(nullptr, QObject::tr("Encrypted storage setup failed"), error);
                continue;
            }
        }
        break;
    }

    settings.setValue("DestinationDirectory", destination);
    settings.setValue("StorageEncrypted", encryptionEnabled);
    sync.setBaseDir(destination);
    sync.setStorageOptions(encryptionEnabled ? StorageFormat::ENCRYPTED : StorageFormat::RAW,
                           passphrase);

    // Discover files in Google Drive.
    {
        QProgressDialog dialog(QObject::tr("Found %1 files.").arg(0),
                               QObject::tr("Cancel"), 0, 0);
        dialog.setWindowTitle(QObject::tr("Discovering files in Google Drive"));
        QObject::connect(&files, &GoogleFileList::countChanged, &dialog, [&dialog](int count) {
            dialog.setLabelText(QObject::tr("Found %1 files.").arg(count));
        });
        QObject::connect(&drive, &GoogleDrive::fileDiscoveryStopped, &dialog, [&dialog]() {
            dialog.accept();
        });

        drive.startFileDiscovery();

        if (dialog.exec() == QProgressDialog::DialogCode::Rejected)
        {
            drive.stopFileDiscovery();
            return 2;
        }
    }

    // Prepare file synchronization
    for (GoogleFile file: files.files())
    {
        if (!file.type().startsWith("application/vnd.google-apps.")) // Google objects cannot be downloaded
        {
            QString path;
            GoogleFile f = file;
            while (!f.parents().isEmpty())
            {
                f = files.file(f.parents().first());
                if (f.isValid())
                {
                    path.prepend(f.name() + "/");
                }
            }

            //qInfo() << "Path of" << file.id() << file.name() << ":" << path;
            file.setPath(path);

            sync.add(file);
        }
    }

    // Start file synchronization
    MainWindow w(auth, files, drive, sync);
    sync.start();
    w.show();

    return a.exec();
}
