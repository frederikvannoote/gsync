#include <QtTest>
#include "syncfile.h"
#include "encryption.h"
#include <QFile>
#include <QJsonObject>
#include <QTemporaryDir>

class TestSyncFile : public QObject
{
    Q_OBJECT

private slots:
    void testFromFileAndRestore();
    void testEncryptedStoreAndRestore();
};

void TestSyncFile::testFromFileAndRestore()
{
    // Create a temporary source file
    QString tempSource = QDir::temp().filePath("test_source.txt");
    QFile s(tempSource);
    QVERIFY(s.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QByteArray content("Hello GSync\n");
    s.write(content);
    s.close();

    // Create a SyncFile and store it into .gsync
    SyncFile file("id123", "test_source.txt", QCryptographicHash::hash(content, QCryptographicHash::Md5).toHex(), QDateTime::currentDateTime(), StorageFormat::RAW);
    QVERIFY(file.store(tempSource));

    QString gsyncPath = tempSource + ".gsync";
    QVERIFY(QFile::exists(gsyncPath));

    // Parse the .gsync
    SyncFile parsed = SyncFile::fromFile(gsyncPath);
    QCOMPARE(parsed.fileId(), QString("id123"));
    QCOMPARE(parsed.fileName(), QString("test_source.txt"));

    // Restore to another file
    QString restored = QDir::temp().filePath("test_restored.txt");
    QFile::remove(restored);
    QVERIFY(parsed.restore(restored));

    QFile r(restored);
    QVERIFY(r.open(QIODevice::ReadOnly));
    QByteArray restoredContent = r.readAll();
    r.close();
    QCOMPARE(restoredContent, content);

    // Cleanup
    QFile::remove(tempSource);
    QFile::remove(tempSource + ".gsync");
    QFile::remove(restored);
}

void TestSyncFile::testEncryptedStoreAndRestore()
{
    if (!Encryption::isAvailable())
        QSKIP("Encryption backend not available; skipping encrypted storage roundtrip test.");

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString sourcePath = directory.filePath("source.bin");
    const QString archivePath = directory.filePath("encrypted.gsync");
    const QString restoredPath = directory.filePath("restored.bin");
    const QByteArray content("Encrypted GSync data\n");

    QFile source(sourcePath);
    QVERIFY(source.open(QIODevice::WriteOnly));
    QCOMPARE(source.write(content), content.size());
    source.close();

    SyncFile file("id-encrypted", "source.bin",
                  QCryptographicHash::hash(content, QCryptographicHash::Md5).toHex(),
                  QDateTime::currentDateTime(), StorageFormat::ENCRYPTED);
    QVERIFY(file.store(sourcePath, archivePath, QStringLiteral("correct horse battery staple")));

    SyncFile parsed = SyncFile::fromFile(archivePath);
    QVERIFY(parsed.storageFormat() == StorageFormat::ENCRYPTED);
    QVERIFY(parsed.restore(restoredPath, QStringLiteral("correct horse battery staple")));

    QFile restored(restoredPath);
    QVERIFY(restored.open(QIODevice::ReadOnly));
    QCOMPARE(restored.readAll(), content);

    const QString wrongPassphrasePath = directory.filePath("wrong-passphrase.bin");
    QVERIFY(!parsed.restore(wrongPassphrasePath, QStringLiteral("incorrect passphrase")));
}

QTEST_MAIN(TestSyncFile)
#include "test_syncfile.moc"
