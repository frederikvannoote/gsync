#pragma once

#include <QDialog>

class QLabel;
class QCheckBox;
class QLineEdit;
class QRadioButton;

class SyncSetupDialog : public QDialog
{
    Q_OBJECT
public:
    SyncSetupDialog(const QString &previousDirectory,
                    bool previousEncryptionEnabled,
                    bool encryptionAvailable,
                    QWidget *parent = nullptr);

    QString directory() const;
    bool encryptionEnabled() const;
    QString passphrase() const;

private Q_SLOTS:
    void browseForDirectory();
    void updateEncryptionFields();
    void validateAndAccept();

private:
    QString normalizedDirectory() const;
    bool requiresPassphraseConfirmation() const;

    QString m_previousDirectory;
    bool m_previousEncryptionEnabled;
    bool m_encryptionAvailable;

    QLineEdit *m_directoryEdit;
    QRadioButton *m_unencryptedRadio;
    QRadioButton *m_encryptedRadio;
    QLabel *m_passphraseLabel;
    QLineEdit *m_passphraseEdit;
    QLineEdit *m_confirmPassphraseEdit;
    QLabel *m_confirmPassphraseLabel;
    QCheckBox *m_showPassphrase;
    QLabel *m_storageNote;
    QLabel *m_statusLabel;
};
