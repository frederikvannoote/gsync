#include "syncsetupdialog.h"
#include "ui_syncsetupdialog.h"

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QTemporaryFile>

SyncSetupDialog::SyncSetupDialog(const QString &previousDirectory,
                                 bool previousEncryptionEnabled,
                                 bool encryptionAvailable,
                                 QWidget *parent)
    : QDialog(parent)
    , m_previousDirectory(QDir::cleanPath(QDir::fromNativeSeparators(previousDirectory)))
    , m_previousEncryptionEnabled(previousEncryptionEnabled)
    , m_encryptionAvailable(encryptionAvailable)
    , ui(new Ui::SyncSetupDialog)
{
    ui->setupUi(this);
    ui->directoryEdit->setText(previousDirectory);
    ui->unencryptedRadio->setChecked(!previousEncryptionEnabled || !encryptionAvailable);
    ui->encryptedRadio->setChecked(previousEncryptionEnabled && encryptionAvailable);
    ui->encryptedRadio->setEnabled(encryptionAvailable);
    ui->startSyncButton->setDefault(true);

    connect(ui->browseButton, &QPushButton::clicked, this, &SyncSetupDialog::browseForDirectory);
    connect(ui->cancelButton, &QPushButton::clicked, this, &QDialog::reject);
    connect(ui->startSyncButton, &QPushButton::clicked, this, &SyncSetupDialog::validateAndAccept);
    connect(ui->encryptedRadio, &QRadioButton::toggled, this, &SyncSetupDialog::updateEncryptionFields);
    connect(ui->directoryEdit, &QLineEdit::textChanged, this, &SyncSetupDialog::updateEncryptionFields);
    connect(ui->passphraseEdit, &QLineEdit::textChanged, this, &SyncSetupDialog::updateEncryptionFields);
    connect(ui->confirmPassphraseEdit, &QLineEdit::textChanged, this, &SyncSetupDialog::updateEncryptionFields);
    connect(ui->showPassphraseCheckBox, &QCheckBox::toggled, this, [this](bool show) {
        const auto mode = show ? QLineEdit::Normal : QLineEdit::Password;
        ui->passphraseEdit->setEchoMode(mode);
        ui->confirmPassphraseEdit->setEchoMode(mode);
    });
    ui->statusLabel->setText(m_encryptionAvailable
                                 ? QString()
                                 : tr("Encryption is unavailable in this build. Choose unencrypted storage."));
    updateEncryptionFields();
}

SyncSetupDialog::~SyncSetupDialog()
{
    delete ui;
}

QString SyncSetupDialog::directory() const
{
    return QDir::cleanPath(ui->directoryEdit->text().trimmed());
}

bool SyncSetupDialog::encryptionEnabled() const
{
    return ui->encryptedRadio->isChecked();
}

QString SyncSetupDialog::passphrase() const
{
    return ui->passphraseEdit->text();
}

QString SyncSetupDialog::normalizedDirectory() const
{
    return QDir::cleanPath(QDir::fromNativeSeparators(ui->directoryEdit->text().trimmed()));
}

bool SyncSetupDialog::requiresPassphraseConfirmation() const
{
    return !m_previousEncryptionEnabled
        || normalizedDirectory().compare(m_previousDirectory, Qt::CaseInsensitive) != 0;
}

void SyncSetupDialog::browseForDirectory()
{
    const QString selected = QFileDialog::getExistingDirectory(
        this, tr("Choose sync folder"), ui->directoryEdit->text());
    if (!selected.isEmpty())
        ui->directoryEdit->setText(selected);
}

void SyncSetupDialog::updateEncryptionFields()
{
    const bool encrypted = encryptionEnabled();
    ui->passphraseLabel->setEnabled(encrypted);
    ui->passphraseEdit->setEnabled(encrypted);
    ui->confirmPassphraseEdit->setEnabled(encrypted && requiresPassphraseConfirmation());
    ui->confirmPassphraseLabel->setEnabled(encrypted && requiresPassphraseConfirmation());
    ui->showPassphraseCheckBox->setEnabled(encrypted);
    ui->storageNoteLabel->setEnabled(encrypted);
    if (m_encryptionAvailable)
        ui->statusLabel->clear();
    else
        ui->statusLabel->setText(tr("Encryption is unavailable in this build. Choose unencrypted storage."));

    if (encrypted && requiresPassphraseConfirmation()
        && !ui->confirmPassphraseEdit->text().isEmpty()
        && ui->passphraseEdit->text() != ui->confirmPassphraseEdit->text()) {
        ui->statusLabel->setText(tr("The passphrases do not match."));
    }
}

void SyncSetupDialog::validateAndAccept()
{
    const QString path = normalizedDirectory();
    const QFileInfo directoryInfo(path);
    if (path.isEmpty() || !directoryInfo.exists() || !directoryInfo.isDir()) {
        ui->statusLabel->setText(tr("Choose an existing folder."));
        return;
    }

    QTemporaryFile writeTest(QDir(path).filePath(QStringLiteral(".gsync-write-test-XXXXXX")));
    if (!writeTest.open()) {
        ui->statusLabel->setText(tr("The selected folder is not writable."));
        return;
    }
    writeTest.remove();

    if (encryptionEnabled()) {
        if (!m_encryptionAvailable) {
            ui->statusLabel->setText(tr("Encryption is unavailable in this build."));
            return;
        }
        if (ui->passphraseEdit->text().isEmpty()) {
            ui->statusLabel->setText(tr("Enter a passphrase."));
            return;
        }
        if (requiresPassphraseConfirmation()
            && ui->passphraseEdit->text() != ui->confirmPassphraseEdit->text()) {
            ui->statusLabel->setText(tr("The passphrases do not match."));
            return;
        }
    }

    if (m_previousEncryptionEnabled != encryptionEnabled()
        && normalizedDirectory().compare(m_previousDirectory, Qt::CaseInsensitive) == 0) {
        const auto answer = QMessageBox::warning(
            this,
            tr("Change storage format?"),
            tr("Changing the storage format will replace synced local files from their Google Drive copies. "
               "Local-only changes may be lost. Continue?"),
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::No);
        if (answer != QMessageBox::Yes)
            return;
    }

    QDialog::accept();
}
