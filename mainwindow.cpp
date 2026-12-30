#include "mainwindow.h"
#include "ui_mainwindow.h"
#include "googleauthenticator.h"
#include "googlefilelist.h"
#include "googledrive.h"
#include "googlesync.h"
#include "googlefilesyncmodel.h"
#include "statusfilterproxymodel.h"
#include "progressdelegate.h"
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QToolBar>
#include <QUrl>


MainWindow::MainWindow(GoogleAuthenticator &authenticator,
                       GoogleFileList &files,
                       GoogleDrive &drive,
                       GoogleSync &sync,
                       QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
    , m_authenticator(authenticator)
    , m_files(files)
    , m_drive(drive)
    , m_sync(sync)
    , m_pRunningSyncs(nullptr)
    , m_pToAnalyze(nullptr)
    , m_pSyncedFiles(nullptr)
{
    ui->setupUi(this);
    createStatusBar();

    GoogleFileSyncModel *model = new GoogleFileSyncModel(this);
    StatusFilterProxyModel *proxyModel = new StatusFilterProxyModel(this);
    proxyModel->setDynamicSortFilter(true);
    proxyModel->setSourceModel(model);
    createToolBar(proxyModel);

    connect(ui->actionShowFilesWithUnknownStatus, &QAction::triggered, this, [proxyModel](bool checked) {
        proxyModel->setFilter(StatusFilterProxyModel::FilterUnknown, checked);
    });
    connect(ui->actionShowBeingAnalyzed, &QAction::triggered, this, [proxyModel](bool checked) {
        proxyModel->setFilter(StatusFilterProxyModel::FilterAnalyzing, checked);
    });
    connect(ui->actionShowInSyncFiles, &QAction::triggered, this, [proxyModel](bool checked) {
        proxyModel->setFilter(StatusFilterProxyModel::FilterSynced, checked);
    });
    connect(ui->actionShowOutOfSyncFiles, &QAction::triggered, this, [proxyModel](bool checked) {
        proxyModel->setFilter(StatusFilterProxyModel::FilterNeedsSyncing, checked);
    });
    connect(ui->actionShowSyncingFiles, &QAction::triggered, this, [proxyModel](bool checked) {
        proxyModel->setFilter(StatusFilterProxyModel::FilterSyncing, checked);
    });
    connect(ui->actionQuit, &QAction::triggered, this, [this](bool) {
        close();
    });

    QVector<GoogleFileSync*> fs = m_sync.files();
    model->setFiles(fs);
    ui->tableView->setModel(proxyModel);
    ui->tableView->setItemDelegateForColumn(GoogleFileSyncModel::Progress, new ProgressDelegate(ui->tableView));
    ui->tableView->setSortingEnabled(true);
    ui->tableView->setAlternatingRowColors(true);
    ui->tableView->setShowGrid(false);
    ui->tableView->setTextElideMode(Qt::ElideMiddle);
    ui->tableView->setWordWrap(false);
    ui->tableView->verticalHeader()->setVisible(false);
    ui->tableView->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    ui->tableView->verticalHeader()->setDefaultSectionSize(34);

    QHeaderView *header = ui->tableView->horizontalHeader();
    header->setHighlightSections(false);
    header->setSectionResizeMode(GoogleFileSyncModel::Name, QHeaderView::Interactive);
    header->resizeSection(GoogleFileSyncModel::Name, 280);
    header->setSectionResizeMode(GoogleFileSyncModel::Path, QHeaderView::Stretch);
    header->setSectionResizeMode(GoogleFileSyncModel::Progress, QHeaderView::Interactive);
    header->resizeSection(GoogleFileSyncModel::Progress, 180);
    header->setSectionResizeMode(GoogleFileSyncModel::Status, QHeaderView::ResizeToContents);

    ui->tableView->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(ui->tableView, &QWidget::customContextMenuRequested, this,
            [this](const QPoint &position) {
        const QModelIndex clickedIndex = ui->tableView->indexAt(position);
        if (!clickedIndex.isValid())
            return;

        const QModelIndex nameIndex =
            clickedIndex.sibling(clickedIndex.row(), GoogleFileSyncModel::Name);
        const QString storagePath =
            nameIndex.data(GoogleFileSyncModel::StorageFilePathRole).toString();
        if (storagePath.isEmpty())
            return;

        const QString directory = QFileInfo(storagePath).absolutePath();
        QMenu menu(this);
        QAction *copyPathAction = menu.addAction(tr("Copy local path"));
        QAction *openFolderAction = menu.addAction(tr("Open containing folder"));
        openFolderAction->setEnabled(QFileInfo(directory).isDir());

        QAction *selectedAction =
            menu.exec(ui->tableView->viewport()->mapToGlobal(position));
        if (selectedAction == copyPathAction) {
            QApplication::clipboard()->setText(storagePath);
        } else if (selectedAction == openFolderAction
                   && !QDesktopServices::openUrl(QUrl::fromLocalFile(directory))) {
            QMessageBox::warning(
                this, tr("Could not open folder"),
                tr("Could not open the folder:\n%1").arg(directory));
        }
    });

    connect(&sync, &GoogleSync::numberOfFilesChanged, this, [this](int files) {
        m_pSyncedFiles->setMaximum(files);
    });
    connect(&sync, &GoogleSync::runningSyncsChanged, this, [this](int runningSyncs) {
        m_pRunningSyncs->setText(tr("Running syncs: %1").arg(runningSyncs));
    });
    connect(&sync, &GoogleSync::unknownItemsChanged, this, [this](int unknown) {
        m_pToAnalyze->setText(tr("%1 files to analyze").arg(unknown));
    });
    connect(&sync, &GoogleSync::syncedItemsChanged, this, [this](int synced) {
        m_pSyncedFiles->setValue(synced);
    });
}

MainWindow::~MainWindow()
{
    delete ui;
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    const int pendingSyncs = m_sync.pendingSyncCount();
    if (pendingSyncs == 0) {
        event->accept();
        return;
    }

    QMessageBox confirmation(this);
    confirmation.setIcon(QMessageBox::Question);
    confirmation.setWindowTitle(tr("Syncs are still in progress"));
    confirmation.setText(
        tr("%1 file syncs are running or queued. Wait for them to finish before closing?")
            .arg(pendingSyncs));
    QPushButton *waitButton = confirmation.addButton(
        tr("Wait for syncs"), QMessageBox::AcceptRole);
    confirmation.addButton(tr("Keep app open"), QMessageBox::RejectRole);
    confirmation.setDefaultButton(waitButton);
    confirmation.exec();

    if (confirmation.clickedButton() != waitButton) {
        event->ignore();
        return;
    }

    QProgressDialog waitDialog(
        tr("Finishing file syncs before closing..."),
        tr("Keep app open"), 0, 0, this);
    waitDialog.setWindowTitle(tr("Waiting for syncs"));
    waitDialog.setMinimumDuration(0);
    waitDialog.setWindowModality(Qt::WindowModal);
    connect(&m_sync, &GoogleSync::completed,
            &waitDialog, &QProgressDialog::accept);

    if (m_sync.pendingSyncCount() > 0
        && waitDialog.exec() != QDialog::Accepted) {
        event->ignore();
        return;
    }

    if (m_sync.pendingSyncCount() > 0) {
        event->ignore();
        return;
    }

    event->accept();
}

void MainWindow::createStatusBar()
{
    QStatusBar *statusBar = this->statusBar();

    m_pRunningSyncs = new QLabel(this);
    statusBar->addPermanentWidget(m_pRunningSyncs);

    m_pToAnalyze = new QLabel(this);
    statusBar->addPermanentWidget(m_pToAnalyze);

    m_pSyncedFiles = new QProgressBar(this);
    statusBar->addPermanentWidget(m_pSyncedFiles, 1);
}

void MainWindow::createToolBar(StatusFilterProxyModel *proxyModel)
{
    QToolBar *toolBar = addToolBar(tr("Filters"));

    QSettings settings(QSettings::Format::IniFormat, QSettings::Scope::UserScope, "GSync");
    const int savedMaxRunningSyncs =
        settings.value("MaxRunningSyncs", m_sync.maxRunningSyncs()).toInt();
    m_sync.setMaxRunningSyncs(savedMaxRunningSyncs);

    QLabel *statusFilterLabel = new QLabel(tr("Status:"), toolBar);
    statusFilterLabel->setContentsMargins(4, 0, 0, 0);
    toolBar->addWidget(statusFilterLabel);

    ui->actionShowFilesWithUnknownStatus->setToolTip(
        tr("Include files that have not yet been analyzed."));
    ui->actionShowBeingAnalyzed->setToolTip(
        tr("Include files currently being checked."));
    ui->actionShowOutOfSyncFiles->setToolTip(
        tr("Include files that need to be synchronized."));
    ui->actionShowSyncingFiles->setToolTip(
        tr("Include files currently being synchronized."));
    ui->actionShowInSyncFiles->setToolTip(
        tr("Include files that are already synchronized."));

    toolBar->addAction(ui->actionShowFilesWithUnknownStatus);
    toolBar->addAction(ui->actionShowBeingAnalyzed);
    toolBar->addAction(ui->actionShowOutOfSyncFiles);
    toolBar->addAction(ui->actionShowSyncingFiles);
    toolBar->addAction(ui->actionShowInSyncFiles);

    toolBar->addSeparator();
    QLineEdit *searchBox = new QLineEdit(toolBar);
    searchBox->setClearButtonEnabled(true);
    searchBox->setPlaceholderText(tr("Search files or paths"));
    searchBox->setToolTip(tr("Filter by file name or path"));
    searchBox->setMinimumWidth(180);
    searchBox->setMaximumWidth(280);
    toolBar->addWidget(searchBox);
    connect(searchBox, &QLineEdit::textChanged,
            proxyModel, &StatusFilterProxyModel::setSearchText);

    toolBar->addSeparator();
    QLabel *parallelSyncLabel = new QLabel(tr("Parallel:"), toolBar);
    toolBar->addWidget(parallelSyncLabel);

    QSlider *parallelSyncSlider = new QSlider(Qt::Horizontal, toolBar);
    parallelSyncSlider->setRange(GoogleSync::MinimumParallelSyncs,
                                 GoogleSync::MaximumParallelSyncs);
    parallelSyncSlider->setValue(m_sync.maxRunningSyncs());
    parallelSyncSlider->setFixedWidth(100);
    parallelSyncSlider->setToolTip(
        tr("Maximum number of files syncing at once. Changes take effect immediately."));
    parallelSyncSlider->setAccessibleName(tr("Maximum parallel file syncs"));
    toolBar->addWidget(parallelSyncSlider);

    QLabel *parallelSyncValue = new QLabel(QString::number(m_sync.maxRunningSyncs()), toolBar);
    parallelSyncValue->setMinimumWidth(18);
    parallelSyncValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    toolBar->addWidget(parallelSyncValue);

    connect(parallelSyncSlider, &QSlider::valueChanged, this, [this, parallelSyncValue](int value) {
        parallelSyncValue->setText(QString::number(value));
        m_sync.setMaxRunningSyncs(value);

        QSettings settings(QSettings::Format::IniFormat, QSettings::Scope::UserScope, "GSync");
        settings.setValue("MaxRunningSyncs", value);
    });
}
