#include "statusfilterproxymodel.h"
#include "googlefilesyncmodel.h" // Required to access the model structure
#include "googlefilesync.h"


StatusFilterProxyModel::StatusFilterProxyModel(QObject *parent)
    : QSortFilterProxyModel(parent),
    m_currentFilterState(FilterAll) // Default to showing all files
{
    // The filter accepts all rows by default until a state is set.
}

void StatusFilterProxyModel::setFilterStatus(FilterState state)
{
    if (m_currentFilterState != state)
    {
        m_currentFilterState = state;
        // The invalidate filter signal forces Qt to re-run filterAcceptsRow() for all rows.
        invalidateFilter();
    }
}

void StatusFilterProxyModel::setFilter(FilterStateFlag flag, bool checked)
{
    m_currentFilterState.setFlag(flag, checked);
    invalidateFilter();
}

void StatusFilterProxyModel::setSearchText(const QString &text)
{
    if (m_searchText == text)
        return;

    m_searchText = text;
    invalidateFilter();
}

bool StatusFilterProxyModel::filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const
{
    if (m_currentFilterState != FilterAll) {
        const QModelIndex statusIndex =
            sourceModel()->index(sourceRow, GoogleFileSyncModel::Status, sourceParent);
        const QVariant data =
            sourceModel()->data(statusIndex, GoogleFileSyncModel::CustomRoles::RawStatusRole);
        if (!data.isValid())
            return false;

        const GoogleFileSync::State fileState =
            static_cast<GoogleFileSync::State>(data.toInt());
        FilterStateFlag fileFilterFlag = FilterStateFlag::FilterUnknown;
        switch (fileState) {
        case GoogleFileSync::State::ANALYZING:
            fileFilterFlag = FilterStateFlag::FilterAnalyzing;
            break;
        case GoogleFileSync::State::OUTOFSYNC:
            fileFilterFlag = FilterStateFlag::FilterNeedsSyncing;
            break;
        case GoogleFileSync::State::SYNCING:
            fileFilterFlag = FilterStateFlag::FilterSyncing;
            break;
        case GoogleFileSync::State::SYNCED:
            fileFilterFlag = FilterStateFlag::FilterSynced;
            break;
        case GoogleFileSync::State::UNKNOWN:
        default:
            fileFilterFlag = FilterStateFlag::FilterUnknown;
            break;
        }

        if (!m_currentFilterState.testFlag(fileFilterFlag))
            return false;
    }

    if (m_searchText.isEmpty())
        return true;

    const QModelIndex nameIndex =
        sourceModel()->index(sourceRow, GoogleFileSyncModel::Name, sourceParent);
    const QModelIndex pathIndex =
        sourceModel()->index(sourceRow, GoogleFileSyncModel::Path, sourceParent);
    return sourceModel()->data(nameIndex).toString().contains(m_searchText, Qt::CaseInsensitive)
        || sourceModel()->data(pathIndex).toString().contains(m_searchText, Qt::CaseInsensitive);
}
