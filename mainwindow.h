#pragma once

#include <QMainWindow>
#include <QLabel>
#include <QProgressBar>

namespace Ui {
class MainWindow;
}
class GoogleAuthenticator;
class GoogleFileList;
class GoogleDrive;
class GoogleSync;
class StatusFilterProxyModel;
class QCloseEvent;


class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(GoogleAuthenticator &authenticator,
                        GoogleFileList &files,
                        GoogleDrive &drive,
                        GoogleSync &sync,
                        QWidget *parent = nullptr);
    ~MainWindow();

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void createStatusBar();
    void createToolBar(StatusFilterProxyModel *proxyModel);

    Ui::MainWindow *ui;
    GoogleAuthenticator &m_authenticator;
    GoogleFileList &m_files;
    GoogleDrive &m_drive;
    GoogleSync &m_sync;

    QLabel *m_pRunningSyncs;
    QLabel *m_pUnknownItems;
    QLabel *m_pAnalyzingItems;
    QLabel *m_pOutOfSyncItems;
    QLabel *m_pSyncingItems;
    QLabel *m_pInSyncItems;
    QProgressBar *m_pTotalProgress;
};
