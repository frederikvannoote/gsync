#pragma once

#include <QDialog>
#include <QString>

class GoogleDrive;
class GoogleFileList;

namespace Ui {
class DriveDiscoveryDialog;
}

class DriveDiscoveryDialog : public QDialog
{
    Q_OBJECT

public:
    explicit DriveDiscoveryDialog(GoogleDrive &drive,
                                  GoogleFileList &files,
                                  QWidget *parent = nullptr);
    ~DriveDiscoveryDialog() override;

    bool wasCancelled() const;
    QString errorMessage() const;

public Q_SLOTS:
    void reject() override;

private Q_SLOTS:
    void onCountChanged(int count);
    void onDiscoveryFailed(const QString &message);
    void onDiscoveryStopped();
    void onButtonClicked();

private:
    void showFailure();

    Ui::DriveDiscoveryDialog *ui;
    GoogleDrive &m_drive;
    GoogleFileList &m_files;
    bool m_cancelled;
    bool m_discoveryFinished;
    int m_itemCount;
    QString m_errorMessage;
};
