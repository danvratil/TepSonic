/*
 * TEPSONIC
 * Copyright 2013 Daniel Vrátil <me@dvratil.cz>
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 3
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Cambridge, MA 02110-1301, USA.
 */

#include "collectionview.h"
#include "collectionproxymodel.h"
#include "collectionitemdelegate.h"
#include "taskmanager.h"

#include <core/collectionmodel.h>

#include <QHeaderView>
#include <QDebug>
#include <QList>
#include <QSet>
#include <QStringList>
#include <QUrl>
#include <QFileInfo>
#include <QDropEvent>
#include <QDrag>
#include <QMimeData>
#include <QKeyEvent>

using namespace TepSonic;

CollectionView::CollectionView(QWidget* parent):
    QTreeView(parent)
{
    setItemDelegate(new CollectionItemDelegate(this));

    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setAcceptDrops(false);
    setDragEnabled(true);
    setDragDropMode(DragOnly);
    setDropIndicatorShown(true);
    setAlternatingRowColors(true);
    setRootIsDecorated(true);

    // Hide the last three columns that cotain filename and additional data
    hideColumn(1);
    hideColumn(2);
    hideColumn(3);

    // Hide the header
    header()->setHidden(true);
}

CollectionView::~CollectionView()
{
}

void CollectionView::disableCollections()
{
    QAbstractItemModel *m = model();
    setModel(nullptr);
    if (m) {
        m->deleteLater();
    }
}

void CollectionView::enableCollections()
{
    if (model()) {
        return;
    }

    CollectionModel *collectionModel = new CollectionModel(this);
    setModel(collectionModel);

    // Refresh the view when the builder finishes re-scanning the library.
    connect(TaskManager::instance(), &TaskManager::collectionsRebuilt,
            collectionModel, &CollectionModel::clear);
}

void CollectionView::startDrag(Qt::DropActions actions)
{
    Q_UNUSED(actions);

    const QModelIndexList indexes = selectedIndexes();

    QMimeData *mimeData = new QMimeData;
    QByteArray encodedData;
    QDataStream stream(&encodedData, QIODevice::WriteOnly);

    QSet<QString> seen;
    for (const QModelIndex &index : indexes) {
        // Only handle column 0 to avoid duplicates from multi-column selection.
        if (index.column() != 0) {
            continue;
        }
        for (const QString &path : collectTracks(index)) {
            if (seen.contains(path)) {
                continue;
            }
            seen.insert(path);
            stream << path;
        }
    }

    mimeData->setData(QLatin1String("data/tepsonic-tracks"), encodedData);
    QDrag *drag = new QDrag(this);
    drag->setMimeData(mimeData);
    drag->exec(Qt::CopyAction);
}

QStringList CollectionView::collectTracks(const QModelIndex &index) const
{
    CollectionModel *collectionModel = qobject_cast<CollectionModel *>(model());
    if (!collectionModel || !index.isValid()) {
        return QStringList();
    }
    return collectionModel->tracksForIndex(index);
}

void CollectionView::keyPressEvent(QKeyEvent* event)
{
    // When 'delete' pressed, remove selected row from collections
    if (event->matches(QKeySequence::Delete) && model() && selectionModel()) {
        const QModelIndex current = selectionModel()->currentIndex();
        if (current.isValid()) {
            model()->removeRow(current.row(), current.parent());
        }
    }

    QTreeView::keyPressEvent(event);
}
