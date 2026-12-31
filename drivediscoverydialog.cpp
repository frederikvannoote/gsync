#include "drivediscoverydialog.h"
#include "ui_drivediscoverydialog.h"
#include "googledrive.h"
#include "googlefilelist.h"
#include "googlefile.h"
#include <QPushButton>
#include <QStyle>
#include <QVector>

DriveDiscoveryDialog::DriveDiscoveryDialog(GoogleDrive &drive,
                                           GoogleFileList &files,
                                           QWidget *parent)
    : QDialog(parent)
    , ui(new Ui::DriveDiscoveryDialog)
    , m_drive(drive)
    , m_files(files)
    , m_cancelled(false)
    , m_discoveryFinished(false)
    , m_itemCount(0)
{
    ui->setupUi(this);
    ui->driveIconLabel->setPixmap(
        style()->standardIcon(QStyle::SP_DriveNetIcon).pixmap(48, 48));
    ui->progressBar->setRange(0, 0);
    ui->countLabel->setTextFormat(Qt::PlainText);

    connect(&files, &GoogleFileList::countChanged,
            this, &DriveDiscoveryDialog::onCountChanged);
    connect(&drive, &GoogleDrive::fileDiscoveryFailed,
            this, &DriveDiscoveryDialog::onDiscoveryFailed);
    connect(&drive, &GoogleDrive::fileDiscoveryStopped,
            this, &DriveDiscoveryDialog::onDiscoveryStopped);
    connect(ui->actionButton, &QPushButton::clicked,
            this, &DriveDiscoveryDialog::onButtonClicked);
}

DriveDiscoveryDialog::~DriveDiscoveryDialog()
{
    delete ui;
}

bool DriveDiscoveryDialog::wasCancelled() const
{
    return m_cancelled;
}

QString DriveDiscoveryDialog::errorMessage() const
{
    return m_errorMessage;
}

void DriveDiscoveryDialog::reject()
{
    if (!m_discoveryFinished && m_drive.discoveringFiles()) {
        m_cancelled = true;
        m_drive.stopFileDiscovery();
        if (m_discoveryFinished)
            return;
    }

    if (m_discoveryFinished && m_errorMessage.isEmpty())
        m_cancelled = true;

    QDialog::reject();
}

void DriveDiscoveryDialog::onCountChanged(int count)
{
    m_itemCount = count;
    if (!m_discoveryFinished)
        ui->countLabel->setText(tr("Found %1 Drive items so far").arg(count));
}

void DriveDiscoveryDialog::onDiscoveryFailed(const QString &message)
{
    m_errorMessage = message;
}

void DriveDiscoveryDialog::onDiscoveryStopped()
{
    m_discoveryFinished = true;
    ui->progressBar->hide();

    if (m_cancelled) {
        QDialog::reject();
        return;
    }

    if (!m_errorMessage.isEmpty()) {
        showFailure();
        return;
    }

    int downloadableCount = 0;
    const QVector<GoogleFile> discoveredFiles = m_files.files();
    for (const GoogleFile &file : discoveredFiles) {
        if (!file.type().startsWith(QStringLiteral("application/vnd.google-apps.")))
            ++downloadableCount;
    }

    const int skippedCount = discoveredFiles.size() - downloadableCount;
    ui->titleLabel->setText(tr("Drive scan complete"));
    ui->detailLabel->setText(tr("Your files are ready to sync."));
    ui->countLabel->setText(
        tr("Found %1 Drive items: %2 downloadable files, %3 Google-native items skipped.")
            .arg(discoveredFiles.size())
            .arg(downloadableCount)
            .arg(skippedCount));
    ui->actionButton->setText(tr("Continue"));
}

void DriveDiscoveryDialog::onButtonClicked()
{
    if (m_discoveryFinished) {
        if (m_errorMessage.isEmpty())
            accept();
        else
            QDialog::reject();
        return;
    }

    m_cancelled = true;
    ui->detailLabel->setText(tr("Canceling discovery..."));
    ui->actionButton->setEnabled(false);
    m_drive.stopFileDiscovery();
}

void DriveDiscoveryDialog::showFailure()
{
    ui->titleLabel->setText(tr("Could not discover Google Drive files"));
    ui->detailLabel->setText(tr("The scan stopped because of an error."));
    ui->countLabel->setText(m_errorMessage);
    ui->actionButton->setText(tr("Close"));
}
