#include "googlefilesyncmodel.h"
#include "googlefilesync.h"
#include <QColor>
#include <QFileInfo>
#include <QMap>
#include <QPainter>
#include <QPixmap>

namespace {
QIcon createStatusIcon(const QColor &color)
{
    QPixmap pixmap(16, 16);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(color.darker(125));
    painter.setBrush(color);
    painter.drawEllipse(QRect(3, 3, 10, 10));
    return QIcon(pixmap);
}
}

GoogleFileSyncModel::GoogleFileSyncModel(QObject *parent)
    : QAbstractTableModel(parent)
{
    m_statusIcons.insert(static_cast<int>(GoogleFileSync::UNKNOWN),
                         createStatusIcon(QColor("#858C99")));
    m_statusIcons.insert(static_cast<int>(GoogleFileSync::ANALYZING),
                         createStatusIcon(QColor("#3978C5")));
    m_statusIcons.insert(static_cast<int>(GoogleFileSync::OUTOFSYNC),
                         createStatusIcon(QColor("#D58A16")));
    m_statusIcons.insert(static_cast<int>(GoogleFileSync::SYNCING),
                         createStatusIcon(QColor("#3978C5")));
    m_statusIcons.insert(static_cast<int>(GoogleFileSync::SYNCED),
                         createStatusIcon(QColor("#31945C")));

    m_pendingChangesTimer.setSingleShot(true);
    m_pendingChangesTimer.setInterval(16);
    connect(&m_pendingChangesTimer, &QTimer::timeout,
            this, &GoogleFileSyncModel::flushPendingChanges);
}

void GoogleFileSyncModel::setFiles(const QVector<GoogleFileSync*> &files)
{
    // Important: Tells the view that the underlying data structure is about to change entirely.
    m_pendingChangesTimer.stop();
    m_pendingChanges.clear();
    beginResetModel();
    m_files = files;
    m_fileIconsBySuffix.clear();
    rebuildRowLookup();
    for (auto fs : files)
    {
        const QFileInfo fileInfo(fs->file().name());
        const QString suffix = fileInfo.suffix().toLower();
        if (!m_fileIconsBySuffix.contains(suffix))
            m_fileIconsBySuffix.insert(suffix, m_fileIconProvider.icon(fileInfo));

        connect(fs, &GoogleFileSync::stateChanged, this, &GoogleFileSyncModel::onFileSyncStatusUpdate);
        connect(fs, &GoogleFileSync::progressChanged, this, &GoogleFileSyncModel::onFileProgressChanged);
    }
    endResetModel();
}

void GoogleFileSyncModel::rebuildRowLookup()
{
    m_rowForFile.clear();
    m_rowForFile.reserve(m_files.size());
    for (int row = 0; row < m_files.size(); ++row)
        m_rowForFile.insert(m_files.at(row), row);
}

int GoogleFileSyncModel::rowCount(const QModelIndex &parent) const
{
    // Models should not have children, so if parent is valid, row count is 0.
    if (parent.isValid())
        return 0;

    return m_files.count();
}

int GoogleFileSyncModel::columnCount(const QModelIndex &parent) const
{
    if (parent.isValid())
        return 0;

    return Columns::ColumnCount;
}

QVariant GoogleFileSyncModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid())
        return QVariant();

    if (index.row() >= m_files.size() || index.row() < 0)
        return QVariant();

    const GoogleFileSync *fs = m_files.at(index.row());
    switch (role)
    {
    case Qt::DecorationRole:
        if (index.column() == Columns::Name)
            return m_fileIconsBySuffix.value(QFileInfo(fs->file().name()).suffix().toLower());
        if (index.column() == Columns::Status)
            return m_statusIcons.value(static_cast<int>(fs->state()));
        break;
    case Qt::DisplayRole:
    case Qt::EditRole: // Allow proxy model to read this role for sorting/filtering
        switch (index.column())
        {
        case Columns::Name:
            return fs->file().name();
        case Columns::Path:
            return fs->file().path();
        case Columns::Status:
            return GoogleFileSync::toString(fs->state());
        case Columns::Progress:
            if (fs->state() == GoogleFileSync::SYNCING)
                return QString("%1%").arg(fs->progress());
            else
                return QString();
        }
        break;
    case Qt::TextAlignmentRole:
        switch (index.column())
        {
        case Columns::Progress:
            return QVariant(Qt::AlignRight | Qt::AlignVCenter);
        default:
            return QVariant(Qt::AlignLeft | Qt::AlignVCenter);
        }
        break;
    case Qt::ForegroundRole:
        if (index.column() == Columns::Status)
        {
            switch (fs->state())
            {
            case GoogleFileSync::SYNCING:
                return QColor(Qt::blue);
            case GoogleFileSync::SYNCED:
                return QColor(Qt::darkGreen);
            case GoogleFileSync::UNKNOWN:
            default:
                return QColor(Qt::gray);
            }
        }
        break;
    case CustomRoles::RawProgressRole: // Custom role for numeric sorting
        if (index.column() == Columns::Progress)
            return fs->progress();
        break;
    case CustomRoles::RawStatusRole: // Custom role to expose the raw enum state for StatusFilterProxyModel
        if (index.column() == Columns::Status)
            return fs->state(); // Returns the int value of the GoogleFileSync::State enum
        break;
    case CustomRoles::StorageFilePathRole:
        return fs->storageFilePath();
    }

    return QVariant();
}

QVariant GoogleFileSyncModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (role != Qt::DisplayRole)
        return QVariant();

    if (orientation == Qt::Horizontal) {
        switch (section) {
        case Columns::Name:
            return QStringLiteral("File Name");
        case Columns::Path:
            return QStringLiteral("Path");
        case Columns::Progress:
            return QStringLiteral("Progress");
        case Columns::Status:
            return QStringLiteral("Status");
        default:
            break;
        }
    }

    return QAbstractTableModel::headerData(section, orientation, role);
}

/**
 * @brief Implements native sorting for the model.
 */
void GoogleFileSyncModel::sort(int column, Qt::SortOrder order)
{
    // 1. Prepare the model for a data change notification
    Q_EMIT layoutAboutToBeChanged();

    // 2. Use std::sort with a custom comparison lambda
    std::sort(m_files.begin(), m_files.end(),
              [&](const GoogleFileSync *a, const GoogleFileSync *b) {

                  if (!a && !b) return false;
                  if (!a) return (order == Qt::AscendingOrder);
                  if (!b) return (order != Qt::AscendingOrder);

                  QString strA, strB;
                  qint64 numA, numB;
                  bool isNumeric = false;

                  // Get the raw data for comparison based on column
                  switch (column) {
                  case Columns::Progress: // Sort by percentage
                      isNumeric = true;
                      numA = a->progress();
                      numB = b->progress();
                      break;
                  case Columns::Name:
                      isNumeric = false;
                      strA = a->file().name();
                      strB = b->file().name();
                      break;
                  case Columns::Path:
                      isNumeric = false;
                      strA = a->file().path();
                      strB = b->file().path();
                      break;
                  case Columns::Status:
                      isNumeric = true;
                      numA = a->state();
                      numB = b->state();
                      break;
                      // No default needed since all Columns are handled.
                  }

                  bool lessThan = false;
                  if (isNumeric) {
                      if (numA == numB) return false; // Explicitly handle equality
                      bool lessThan = numA < numB;
                      return (order == Qt::AscendingOrder) ? lessThan : !lessThan;
                  } else {
                      int comparisonResult = strA.localeAwareCompare(strB);

                      if (comparisonResult == 0) return false; // Explicitly handle equality

                      bool lessThan = comparisonResult < 0;
                      return (order == Qt::AscendingOrder) ? lessThan : !lessThan;
                  }

                  // 4. Apply the sort order
                  return (order == Qt::AscendingOrder) ? lessThan : !lessThan;
              });

    rebuildRowLookup();

    // 3. Notify the views that the data has been sorted
    Q_EMIT layoutChanged();
}

void GoogleFileSyncModel::onFileSyncStatusUpdate()
{
    GoogleFileSync *fileSync = qobject_cast<GoogleFileSync*>(sender());
    if (!fileSync)
        return;

    queueDataChange(fileSync, StatusChange);
}

void GoogleFileSyncModel::onFileProgressChanged(int value)
{
    Q_UNUSED(value);
    GoogleFileSync *fileSync = qobject_cast<GoogleFileSync*>(sender());
    if (!fileSync)
        return;

    queueDataChange(fileSync, ProgressChange);
}

void GoogleFileSyncModel::queueDataChange(GoogleFileSync *fileSync, int change)
{
    m_pendingChanges[fileSync] |= change;
    if (!m_pendingChangesTimer.isActive())
        m_pendingChangesTimer.start();
}

void GoogleFileSyncModel::flushPendingChanges()
{
    QMap<int, int> changesByRow;
    for (auto it = m_pendingChanges.cbegin(); it != m_pendingChanges.cend(); ++it)
    {
        const auto row = m_rowForFile.constFind(it.key());
        if (row != m_rowForFile.cend())
            changesByRow[row.value()] |= it.value();
    }
    m_pendingChanges.clear();

    int firstRow = -1;
    int lastRow = -1;
    int changes = 0;
    const auto emitRange = [this](int first, int last, int changeFlags) {
        if (changeFlags & (StatusChange | ProgressChange))
        {
            QList<int> roles{Qt::DisplayRole};
            if (changeFlags & ProgressChange)
                roles.append(CustomRoles::RawProgressRole);

            emit dataChanged(index(first, Columns::Progress),
                             index(last, Columns::Progress), roles);
        }

        if (changeFlags & StatusChange)
        {
            emit dataChanged(index(first, Columns::Status),
                             index(last, Columns::Status),
                             {Qt::DisplayRole, Qt::DecorationRole, Qt::ForegroundRole,
                              CustomRoles::RawStatusRole});
        }
    };

    for (auto it = changesByRow.cbegin(); it != changesByRow.cend(); ++it)
    {
        if (firstRow >= 0 && (it.key() != lastRow + 1 || it.value() != changes))
        {
            emitRange(firstRow, lastRow, changes);
            firstRow = -1;
        }

        if (firstRow < 0)
        {
            firstRow = it.key();
            changes = it.value();
        }
        lastRow = it.key();
    }

    if (firstRow >= 0)
        emitRange(firstRow, lastRow, changes);
}
