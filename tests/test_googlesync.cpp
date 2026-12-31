#include <QtTest>
#include <QFile>
#include <QSignalSpy>
#include <memory>

#include "googleauthenticator.h"
#include "googlefiledownload.h"
#include "googlefilelist.h"
#include "googledrive.h"
#include "googlefilesync.h"
#include "googlesync.h"

class TestGoogleSync : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void statusCountsFollowCurrentStates();
    void abortingQueuedSyncsPreventsStarting();
    void abortingActiveAnalysisIgnoresDelayedUpdates();
    void cancelDownloadRemovesTemporaryFile();

private:
    std::unique_ptr<GoogleAuthenticator> m_authenticator;
    std::unique_ptr<GoogleFileList> m_fileList;
    std::unique_ptr<GoogleDrive> m_drive;
};

void TestGoogleSync::initTestCase()
{
    m_authenticator = std::make_unique<GoogleAuthenticator>(
        QStringLiteral("test-client"), QStringLiteral("test-secret"));
    m_fileList = std::make_unique<GoogleFileList>();
    m_drive = std::make_unique<GoogleDrive>(*m_fileList, *m_authenticator);
}

void TestGoogleSync::statusCountsFollowCurrentStates()
{
    GoogleSync sync(*m_drive);
    GoogleFile firstFile(QStringLiteral("first"), QStringLiteral("first.bin"),
                         QStringLiteral("expected-md5"), {}, QStringLiteral("application/octet-stream"),
                         QDateTime::currentDateTimeUtc(), 1);
    GoogleFile secondFile(QStringLiteral("second"), QStringLiteral("second.bin"),
                          QStringLiteral("expected-md5"), {}, QStringLiteral("application/octet-stream"),
                          QDateTime::currentDateTimeUtc(), 1);
    sync.add(firstFile);
    sync.add(secondFile);

    const QVector<GoogleFileSync *> files = sync.files();
    QCOMPARE(files.size(), 2);

    QSignalSpy analyzingSpy(&sync, &GoogleSync::analyzingItemsChanged);
    QSignalSpy outOfSyncSpy(&sync, &GoogleSync::outOfSyncItemsChanged);
    QSignalSpy syncingSpy(&sync, &GoogleSync::syncingItemsChanged);
    QSignalSpy syncedSpy(&sync, &GoogleSync::syncedItemsChanged);
    QVERIFY(analyzingSpy.isValid());
    QVERIFY(outOfSyncSpy.isValid());
    QVERIFY(syncingSpy.isValid());
    QVERIFY(syncedSpy.isValid());

    // Stop the analyzers before asserting synthetic state transitions.
    sync.abortSyncs();
    QTRY_COMPARE_WITH_TIMEOUT(outOfSyncSpy.size(), 1, 1000);
    QCOMPARE(outOfSyncSpy.last().at(0).toInt(), 2);

    files.first()->setState(GoogleFileSync::State::ANALYZING);
    QTRY_COMPARE_WITH_TIMEOUT(analyzingSpy.size(), 1, 1000);
    QCOMPARE(analyzingSpy.last().at(0).toInt(), 1);
    QTRY_COMPARE_WITH_TIMEOUT(outOfSyncSpy.size(), 2, 1000);
    QCOMPARE(outOfSyncSpy.last().at(0).toInt(), 1);

    files.first()->setState(GoogleFileSync::State::OUTOFSYNC);
    QTRY_COMPARE_WITH_TIMEOUT(analyzingSpy.size(), 2, 1000);
    QCOMPARE(analyzingSpy.last().at(0).toInt(), 0);
    QTRY_COMPARE_WITH_TIMEOUT(outOfSyncSpy.size(), 3, 1000);
    QCOMPARE(outOfSyncSpy.last().at(0).toInt(), 2);

    files.first()->setState(GoogleFileSync::State::SYNCING);
    QTRY_COMPARE_WITH_TIMEOUT(outOfSyncSpy.size(), 4, 1000);
    QCOMPARE(outOfSyncSpy.last().at(0).toInt(), 1);
    QTRY_COMPARE_WITH_TIMEOUT(syncingSpy.size(), 1, 1000);
    QCOMPARE(syncingSpy.last().at(0).toInt(), 1);

    files.first()->setState(GoogleFileSync::State::SYNCED);
    QTRY_COMPARE_WITH_TIMEOUT(syncingSpy.size(), 2, 1000);
    QCOMPARE(syncingSpy.last().at(0).toInt(), 0);
    QTRY_COMPARE_WITH_TIMEOUT(syncedSpy.size(), 1, 1000);
    QCOMPARE(syncedSpy.last().at(0).toInt(), 1);
}

void TestGoogleSync::abortingQueuedSyncsPreventsStarting()
{
    GoogleSync sync(*m_drive);
    GoogleFile file(QStringLiteral("queued"), QStringLiteral("queued.bin"),
                    QStringLiteral("expected-md5"), {}, QStringLiteral("application/octet-stream"),
                    QDateTime::currentDateTimeUtc(), 1);
    sync.add(file);
    QCOMPARE(sync.pendingSyncCount(), 1);

    QSignalSpy abortSpy(&sync, &GoogleSync::abortCompleted);
    QSignalSpy startedSpy(&sync, &GoogleSync::started);
    QVERIFY(abortSpy.isValid());
    QVERIFY(startedSpy.isValid());

    sync.abortSyncs();
    QCOMPARE(abortSpy.size(), 1);
    QCOMPARE(sync.pendingSyncCount(), 0);

    sync.start();
    QCOMPARE(startedSpy.size(), 0);
    QCOMPARE(sync.runningSyncs(), 0);
}

void TestGoogleSync::abortingActiveAnalysisIgnoresDelayedUpdates()
{
    GoogleSync sync(*m_drive);
    GoogleFile file(QStringLiteral("active"), QStringLiteral("active.bin"),
                    QStringLiteral("expected-md5"), {}, QStringLiteral("application/octet-stream"),
                    QDateTime::currentDateTimeUtc(), 1);
    sync.add(file);
    GoogleFileSync *fileSync = sync.files().first();

    QSignalSpy abortSpy(&sync, &GoogleSync::abortCompleted);
    QVERIFY(abortSpy.isValid());

    sync.start();
    QCOMPARE(sync.runningSyncs(), 1);
    QTest::qSleep(50);

    sync.abortSyncs();
    QCOMPARE(abortSpy.size(), 1);
    QCOMPARE(sync.runningSyncs(), 0);

    QTest::qWait(100);
    QCOMPARE(fileSync->state(), GoogleFileSync::State::OUTOFSYNC);
    QCOMPARE(sync.runningSyncs(), 0);
}

void TestGoogleSync::cancelDownloadRemovesTemporaryFile()
{
    auto *download = new GoogleFileDownload(QStringLiteral("cancelled"));
    download->file.setAutoRemove(false);
    QVERIFY(download->file.open());
    const QString temporaryPath = download->file.fileName();
    QCOMPARE(download->file.write("partial download"), qint64(16));

    m_drive->cancelDownload(download);

    QVERIFY(!QFile::exists(temporaryPath));
}

QTEST_MAIN(TestGoogleSync)
#include "test_googlesync.moc"
