#include "syncsetupdialog.h"

#include <QDir>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QTemporaryFile>
#include <QVBoxLayout>

SyncSetupDialog::SyncSetupDialog(const QString &previousDirectory,
                                 bool previousEncryptionEnabled,
                                 bool encryptionAvailable,
                                 QWidget *parent)
    : QDialog(parent)
    , m_previousDirectory(QDir::cleanPath(QDir::fromNativeSeparators(previousDirectory)))
    , m_previousEncryptionEnabled(previousEncryptionEnabled)
    , m_encryptionAvailable(encryptionAvailable)
    , m_directoryEdit(new QLineEdit(previousDirectory, this))
    , m_unencryptedRadio(new QRadioButton(tr("Unencrypted"), this))
    , m_encryptedRadio(new QRadioButton(tr("Encrypted"), this))
    , m_passphraseLabel(new QLabel(tr("Passphrase:"), this))
    , m_passphraseEdit(new QLineEdit(this))
    , m_confirmPassphraseEdit(new QLineEdit(this))
    , m_confirmPassphraseLabel(new QLabel(tr("Confirm passphrase:"), this))
    , m_showPassphrase(new QCheckBox(tr("Show passphrase"), this))
    , m_storageNote(new QLabel(
          tr("The passphrase is not saved. If you forget it, encrypted files cannot be recovered."), this))
    , m_statusLabel(new QLabel(this))
{
    setWindowTitle(tr("Set up GSync"));

    auto *mainLayout = new QVBoxLayout(this);
    auto *introLabel = new QLabel(
        tr("Choose where files are synchronized and how they are stored on this computer."), this);
    introLabel->setWordWrap(true);
    mainLayout->addWidget(introLabel);

    auto *directoryLayout = new QHBoxLayout;
    directoryLayout->addWidget(m_directoryEdit, 1);
    auto *browseButton = new QPushButton(tr("Browse…"), this);
    directoryLayout->addWidget(browseButton);
    mainLayout->addWidget(new QLabel(tr("Sync folder:"), this));
    mainLayout->addLayout(directoryLayout);
    connect(browseButton, &QPushButton::clicked, this, &SyncSetupDialog::browseForDirectory);

    auto *storageGroup = new QGroupBox(tr("Local storage"), this);
    auto *storageLayout = new QVBoxLayout(storageGroup);
    m_unencryptedRadio->setChecked(!previousEncryptionEnabled || !encryptionAvailable);
    m_encryptedRadio->setChecked(previousEncryptionEnabled && encryptionAvailable);
    m_encryptedRadio->setEnabled(encryptionAvailable);
    storageLayout->addWidget(m_unencryptedRadio);
    auto *unencryptedDescription = new QLabel(
        tr("Files remain in their normal, directly usable format."), storageGroup);
    unencryptedDescription->setWordWrap(true);
    storageLayout->addWidget(unencryptedDescription);
    storageLayout->addWidget(m_encryptedRadio);
    auto *encryptedDescription = new QLabel(
        tr("File contents are encrypted in .gsync containers and are not directly openable. "
           "File names and sync metadata remain visible. Downloads are temporarily staged in plaintext "
           "before encryption."), storageGroup);
    encryptedDescription->setWordWrap(true);
    storageLayout->addWidget(encryptedDescription);

    auto *passphraseForm = new QFormLayout;
    m_passphraseEdit->setEchoMode(QLineEdit::Password);
    m_confirmPassphraseEdit->setEchoMode(QLineEdit::Password);
    passphraseForm->addRow(m_passphraseLabel, m_passphraseEdit);
    passphraseForm->addRow(m_confirmPassphraseLabel, m_confirmPassphraseEdit);
    storageLayout->addLayout(passphraseForm);

    storageLayout->addWidget(m_showPassphrase);
    connect(m_showPassphrase, &QCheckBox::toggled, this, [this](bool show) {
        const auto mode = show ? QLineEdit::Normal : QLineEdit::Password;
        m_passphraseEdit->setEchoMode(mode);
        m_confirmPassphraseEdit->setEchoMode(mode);
    });

    m_storageNote->setWordWrap(true);
    storageLayout->addWidget(m_storageNote);
    mainLayout->addWidget(storageGroup);

    m_statusLabel->setWordWrap(true);
    m_statusLabel->setStyleSheet(QStringLiteral("color: #b00020;"));
    mainLayout->addWidget(m_statusLabel);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    auto *startButton = buttons->addButton(tr("Start sync"), QDialogButtonBox::AcceptRole);
    startButton->setDefault(true);
    mainLayout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(startButton, &QPushButton::clicked, this, &SyncSetupDialog::validateAndAccept);
    connect(m_encryptedRadio, &QRadioButton::toggled, this, &SyncSetupDialog::updateEncryptionFields);
    connect(m_directoryEdit, &QLineEdit::textChanged, this, &SyncSetupDialog::updateEncryptionFields);
    connect(m_passphraseEdit, &QLineEdit::textChanged, this, &SyncSetupDialog::updateEncryptionFields);
    connect(m_confirmPassphraseEdit, &QLineEdit::textChanged, this, &SyncSetupDialog::updateEncryptionFields);

    updateEncryptionFields();
}

QString SyncSetupDialog::directory() const
{
    return QDir::cleanPath(m_directoryEdit->text().trimmed());
}

bool SyncSetupDialog::encryptionEnabled() const
{
    return m_encryptedRadio->isChecked();
}

QString SyncSetupDialog::passphrase() const
{
    return m_passphraseEdit->text();
}

QString SyncSetupDialog::normalizedDirectory() const
{
    return QDir::cleanPath(QDir::fromNativeSeparators(m_directoryEdit->text().trimmed()));
}

bool SyncSetupDialog::requiresPassphraseConfirmation() const
{
    return !m_previousEncryptionEnabled
        || normalizedDirectory().compare(m_previousDirectory, Qt::CaseInsensitive) != 0;
}

void SyncSetupDialog::browseForDirectory()
{
    const QString selected = QFileDialog::getExistingDirectory(
        this, tr("Choose sync folder"), m_directoryEdit->text());
    if (!selected.isEmpty())
        m_directoryEdit->setText(selected);
}

void SyncSetupDialog::updateEncryptionFields()
{
    const bool encrypted = encryptionEnabled();
    m_passphraseLabel->setVisible(encrypted);
    m_passphraseEdit->setVisible(encrypted);
    m_confirmPassphraseEdit->setVisible(encrypted && requiresPassphraseConfirmation());
    m_confirmPassphraseLabel->setVisible(encrypted && requiresPassphraseConfirmation());
    m_showPassphrase->setVisible(encrypted);
    m_storageNote->setVisible(encrypted);
    m_statusLabel->setText(m_encryptionAvailable
                               ? QString()
                               : tr("Encryption is unavailable in this build. Choose unencrypted storage."));

    if (encrypted && requiresPassphraseConfirmation()
        && !m_confirmPassphraseEdit->text().isEmpty()
        && m_passphraseEdit->text() != m_confirmPassphraseEdit->text()) {
        m_statusLabel->setText(tr("The passphrases do not match."));
    }
}

void SyncSetupDialog::validateAndAccept()
{
    const QString path = normalizedDirectory();
    const QFileInfo directoryInfo(path);
    if (path.isEmpty() || !directoryInfo.exists() || !directoryInfo.isDir()) {
        m_statusLabel->setText(tr("Choose an existing folder."));
        return;
    }

    QTemporaryFile writeTest(QDir(path).filePath(QStringLiteral(".gsync-write-test-XXXXXX")));
    if (!writeTest.open()) {
        m_statusLabel->setText(tr("The selected folder is not writable."));
        return;
    }
    writeTest.remove();

    if (encryptionEnabled()) {
        if (!m_encryptionAvailable) {
            m_statusLabel->setText(tr("Encryption is unavailable in this build."));
            return;
        }
        if (m_passphraseEdit->text().isEmpty()) {
            m_statusLabel->setText(tr("Enter a passphrase."));
            return;
        }
        if (requiresPassphraseConfirmation()
            && m_passphraseEdit->text() != m_confirmPassphraseEdit->text()) {
            m_statusLabel->setText(tr("The passphrases do not match."));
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
