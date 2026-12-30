#pragma once

#include <QDialog>

namespace Ui {
class SyncSetupDialog;
}

class SyncSetupDialog : public QDialog
{
    Q_OBJECT
public:
    SyncSetupDialog(const QString &previousDirectory,
                    bool previousEncryptionEnabled,
                    bool encryptionAvailable,
                    QWidget *parent = nullptr);
    ~SyncSetupDialog() override;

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
    Ui::SyncSetupDialog *ui;
};
