/*
 * TEPSONIC
 * Copyright 2013 Daniel Vrátil <me@dvratil.cz>
 * Copyright 2009 Petr Los <petr_los@centrum.cz>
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

#include "collectionmodel.h"
#include "collectionmodel_p.h"
#include "databasemanager.h"

#include <QtConcurrentRun>
#include <QFutureWatcher>
#include <QFuture>
#include <QTimer>

#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlError>

Q_DECLARE_METATYPE(TepSonic::Node*)

using namespace TepSonic;

// Sentinel internalId for the virtual "Various Artists" node.
static const int VariousArtistsId = 0;

CollectionModel::Private::Private(CollectionModel *parent):
    QObject(),
    root(new Node(0)),
    q(parent)
{
}

CollectionModel::Private::~Private()
{
    delete root;
    qDeleteAll(fakeNodes);
}

Node* CollectionModel::Private::getNode(const QModelIndex &index) const
{
    if (index.isValid()) {
        Node *node = static_cast<Node*>(index.internalPointer());
        return node;
    }

    return root;
}

QModelIndex CollectionModel::Private::indexForNode(Node *node) const
{
    if (!node || node == root) {
        return QModelIndex();
    }
    Node *parent = node->parent;
    return q->createIndex(parent->children.indexOf(node), 0, node);
}

void CollectionModel::Private::populateArtists()
{
    pendingNodes.insert(root);
    QFutureWatcher<Node::List> *watcher = new QFutureWatcher<Node::List>();
    QFuture<Node::List> future = QtConcurrent::run(&CollectionModel::Private::populateArtistsRunnable, this);
    watcher->setFuture(future);
    connect(watcher, &QFutureWatcher<Node::List>::finished,
            this, &CollectionModel::Private::onArtistsPopulated);
}

Node::List CollectionModel::Private::populateArtistsRunnable()
{
    Node::List nodes;
    QSqlDatabase db = DatabaseManager::instance()->connectionForCurrentThread();

    // Virtual "Various Artists" node for multi-artist albums.
    {
        QSqlQuery vaQuery(db);
        if (vaQuery.exec(QLatin1String(
                "SELECT COUNT(*), COALESCE(SUM(`totalLength`), 0) "
                "FROM `view_various_artists`")) && vaQuery.next()) {
            const int albumsCount = vaQuery.value(0).toInt();
            if (albumsCount > 0) {
                ArtistNode *vaNode = new ArtistNode(0);
                vaNode->internalId = VariousArtistsId;
                vaNode->albumsCount = albumsCount;
                vaNode->totalDuration = vaQuery.value(1).toInt();
                vaNode->artistName = tr("Various Artists");
                nodes << vaNode;
            }
        } else if (vaQuery.lastError().isValid()) {
            qWarning() << "Failed to query various artists:" << vaQuery.lastError().text();
        }
    }

    // Artists that have at least one non-VA album. Artists that only appear on
    // compilation albums are represented solely under "Various Artists".
    QSqlQuery query(db);
    query.prepare(QLatin1String(
        "SELECT `id`, `interpret`, `albumsCnt`, `totalLength` "
        "FROM `interprets` "
        "WHERE `id` IN ("
        "    SELECT DISTINCT `interpret` FROM `tracks`"
        "    WHERE `album` NOT IN (SELECT `album` FROM `view_various_artists`)"
        ") "
        "ORDER BY `interpret` ASC"));
    if (!query.exec()) {
        qWarning() << "Failed to execute artists query:" << query.lastError();
    }

    while (query.next()) {
        ArtistNode *node = new ArtistNode(0);
        node->internalId = query.value(0).toInt();
        node->artistName = query.value(1).toString();
        node->albumsCount = query.value(2).toInt();
        node->totalDuration = query.value(3).toInt();
        nodes << node;
    }

    return nodes;
}

void CollectionModel::Private::onArtistsPopulated()
{
    // Can't use qobject_cast on templated classes
    QFutureWatcher<Node::List> *artistsWatcher = static_cast<QFutureWatcher<Node::List>*>(sender());
    const Node::List nodes = artistsWatcher->result();
    qDebug() << "Fetched" << nodes.count() << "artists from collections";

    populatedNodes.insert(root);
    pendingNodes.remove(root);

    if (!nodes.isEmpty()) {
        q->beginInsertRows(QModelIndex(), 0, nodes.count() - 1);
        for (Node *node : nodes) {
            root->addChild(node);
            artists.insert(node->internalId, node);
        }
        q->endInsertRows();
    } else {
        // Notify listeners (e.g. ensurePopulated) that loading finished with no rows.
        Q_EMIT q->layoutChanged();
    }

    if (Node *fakeNode = fakeNodes.take(root)) {
        reverseFakeNodes.remove(fakeNode);
        delete fakeNode;
    }

    artistsWatcher->deleteLater();
}

void CollectionModel::Private::populateAlbums(Node *parentNode)
{
    pendingNodes.insert(parentNode);

    QFutureWatcher<Node::List> *watcher = new QFutureWatcher<Node::List>();
    watcher->setProperty("ParentNode", QVariant::fromValue(parentNode));
    QFuture<Node::List> future = QtConcurrent::run(&CollectionModel::Private::populateAlbumsRunnable, this, parentNode);
    watcher->setFuture(future);
    connect(watcher, &QFutureWatcher<Node::List>::finished,
            this, &CollectionModel::Private::onAlbumsPopulated);
}

Node::List CollectionModel::Private::populateAlbumsRunnable(Node *parentNode)
{
    Node::List nodes;
    QSqlDatabase db = DatabaseManager::instance()->connectionForCurrentThread();

    if (parentNode->internalId == VariousArtistsId) {
        QSqlQuery vaQuery(db);
        if (!vaQuery.exec(QLatin1String(
                "SELECT `view_various_artists`.`album` AS `id`,"
                "       `albums`.`album`,"
                "       `view_various_artists`.`tracksCnt`,"
                "       `view_various_artists`.`totalLength` "
                "FROM `view_various_artists` "
                "LEFT JOIN `albums` ON `view_various_artists`.`album` = `albums`.`id` "
                "ORDER BY `albums`.`album` ASC"))) {
            qWarning() << "Failed to execute VA albums query:" << vaQuery.lastError().text();
            return nodes;
        }

        while (vaQuery.next()) {
            AlbumNode *albumNode = new AlbumNode(0);
            albumNode->internalId = vaQuery.value(0).toInt();
            albumNode->parentId = VariousArtistsId;
            albumNode->albumName = vaQuery.value(1).toString();
            albumNode->tracksCount = vaQuery.value(2).toInt();
            albumNode->totalDuration = vaQuery.value(3).toInt();
            nodes << albumNode;
        }
        return nodes;
    }

    QSqlQuery query(db);
    query.prepare(QLatin1String(
        "SELECT DISTINCT `albums`.`id`,"
        "       `tracks`.`interpret`,"
        "       `albums`.`album`,"
        "       `albums`.`tracksCnt`,"
        "       `albums`.`totalLength` "
        "FROM `tracks` "
        "LEFT JOIN `albums` ON (`tracks`.`album` = `albums`.`id`) "
        "WHERE `tracks`.`interpret` = :interpretId "
        "  AND `albums`.`id` NOT IN (SELECT `album` FROM `view_various_artists`) "
        "ORDER BY `albums`.`album` ASC"));
    query.bindValue(QLatin1String(":interpretId"), parentNode->internalId);
    if (!query.exec())  {
        qWarning() << "Failed to execute albums query:" << query.lastError().text();
        return nodes;
    }
    while (query.next()) {
        AlbumNode *albumNode = new AlbumNode(0);
        albumNode->internalId = query.value(0).toInt();
        albumNode->parentId = query.value(1).toInt();
        albumNode->albumName = query.value(2).toString();
        albumNode->tracksCount = query.value(3).toInt();
        albumNode->totalDuration = query.value(4).toInt();
        nodes << albumNode;
    }

    return nodes;
}

void CollectionModel::Private::onAlbumsPopulated()
{
    QFutureWatcher<Node::List> *albumsWatcher = static_cast<QFutureWatcher<Node::List>*>(sender());
    Node *parentNode = albumsWatcher->property("ParentNode").value<Node*>();
    Node::List nodes = albumsWatcher->result();
    qDebug() << "Fetched" << nodes.count() << "albums for artist" << parentNode->internalId;

    populatedNodes.insert(parentNode);
    pendingNodes.remove(parentNode);

    if (!nodes.isEmpty()) {
        q->beginInsertRows(indexForNode(parentNode), 0, nodes.count() - 1);
        for (Node *node : nodes) {
            parentNode->addChild(node);
            albums.insert(node->internalId, node);
        }
        q->endInsertRows();
    } else {
        Q_EMIT q->layoutChanged();
    }

    if (Node *fakeNode = fakeNodes.take(parentNode)) {
        reverseFakeNodes.remove(fakeNode);
        delete fakeNode;
    }

    albumsWatcher->deleteLater();
}

void CollectionModel::Private::populateTracks(Node *parentNode)
{
    pendingNodes.insert(parentNode);

    QFutureWatcher<Node::List> *watcher = new QFutureWatcher<Node::List>();
    watcher->setProperty("ParentNode", QVariant::fromValue(parentNode));
    QFuture<Node::List> future = QtConcurrent::run(&CollectionModel::Private::populateTracksRunnable, this, parentNode);
    watcher->setFuture(future);
    connect(watcher, &QFutureWatcher<Node::List>::finished,
            this, &CollectionModel::Private::onTracksPopulated);
}

Node::List CollectionModel::Private::populateTracksRunnable(Node *parentNode)
{
    Node::List nodes;
    QSqlDatabase db = DatabaseManager::instance()->connectionForCurrentThread();

    QSqlQuery query(db);
    query.prepare(QLatin1String(
        "SELECT `id`, `albumID`, `trackname`, `filename`, `genre`, `length` "
        "FROM `view_tracks` "
        "WHERE `albumId` = :albumId "
        "ORDER BY `track` ASC"));
    query.bindValue(QLatin1String(":albumId"), parentNode->internalId);
    if (!query.exec()) {
        qWarning() << "Failed to execute tracks query:" << query.lastError().text();
    }
    while (query.next()) {
        TrackNode *trackNode = new TrackNode(0);
        trackNode->internalId = query.value(0).toInt();
        trackNode->parentId = query.value(1).toInt();
        trackNode->trackTitle = query.value(2).toString();
        trackNode->filePath = query.value(3).toString();
        trackNode->genre = query.value(4).toString();
        trackNode->duration = query.value(5).toInt();
        nodes << trackNode;
    }

    return nodes;
}

void CollectionModel::Private::onTracksPopulated()
{
    QFutureWatcher<Node::List> *tracksWatcher = static_cast<QFutureWatcher<Node::List>*>(sender());
    Node *parentNode = tracksWatcher->property("ParentNode").value<Node*>();
    Node::List nodes = tracksWatcher->result();
    qDebug() << "Fetched" << nodes.count() << "tracks for album" << parentNode->internalId;

    populatedNodes.insert(parentNode);
    pendingNodes.remove(parentNode);

    if (!nodes.isEmpty()) {
        q->beginInsertRows(indexForNode(parentNode), 0, nodes.count() - 1);
        for (Node *node : nodes) {
            parentNode->addChild(node);
        }
        q->endInsertRows();
    } else {
        Q_EMIT q->layoutChanged();
    }

    if (Node *fakeNode = fakeNodes.take(parentNode)) {
        reverseFakeNodes.remove(fakeNode);
        delete fakeNode;
    }

    tracksWatcher->deleteLater();
}


CollectionModel::CollectionModel(QObject *parent):
    QAbstractItemModel(parent),
    d(new Private(this))
{
    // Kick off root population so the view is filled without needing an expand.
    QTimer::singleShot(0, this, [this]() {
        if (canFetchMore(QModelIndex())) {
            fetchMore(QModelIndex());
        }
    });
}

CollectionModel::~CollectionModel()
{
    delete d;
}

Qt::DropActions CollectionModel::supportedDragActions() const
{
    return Qt::CopyAction;
}

int CollectionModel::columnCount(const QModelIndex & /* parent */) const
{
    return 1;
}

bool CollectionModel::canFetchMore(const QModelIndex &parent) const
{
    Node *parentNode = d->getNode(parent);
    if (parentNode->nodeType() == TrackNodeType) {
        return false;
    }
    return !d->populatedNodes.contains(parentNode) && !d->pendingNodes.contains(parentNode);
}

void CollectionModel::fetchMore(const QModelIndex &parent)
{
    Node *parentNode = d->getNode(parent);
    if (d->pendingNodes.contains(parentNode) || d->populatedNodes.contains(parentNode)) {
        return;
    }

    switch (parentNode->nodeType()) {
        case CollectionModel::RootNodeType:
            d->populateArtists();
            break;
        case CollectionModel::ArtistNodeType:
            d->populateAlbums(parentNode);
            break;
        case CollectionModel::AlbumNodeType:
            d->populateTracks(parentNode);
            break;
        default:
            break;
    }
}

bool CollectionModel::hasChildren(const QModelIndex &parent) const
{
    Node *parentNode = d->getNode(parent);
    if (parentNode->nodeType() == TrackNodeType) {
        return false;
    }
    if (d->populatedNodes.contains(parentNode)) {
        return !parentNode->children.isEmpty();
    }
    // Not yet loaded: advertise children so the view shows expanders / fetches.
    switch (parentNode->nodeType()) {
        case CollectionModel::RootNodeType:
            return true;
        case CollectionModel::ArtistNodeType:
            return static_cast<ArtistNode*>(parentNode)->albumsCount > 0;
        case CollectionModel::AlbumNodeType:
            return static_cast<AlbumNode*>(parentNode)->tracksCount > 0;
        default:
            return false;
    }
}

int CollectionModel::rowCount(const QModelIndex &parent) const
{
    Node *parentNode = d->getNode(parent);
    if (d->populatedNodes.contains(parentNode)) {
        return parentNode->children.count();
    }
    // Not yet loaded: report 0 rows. hasChildren()/canFetchMore() still tell the
    // view that children exist so expanders work and fetchMore is invoked.
    return 0;
}

QVariant CollectionModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid()) {
        return QVariant();
    }

    Node *node = d->getNode(index);
    if (node->nodeType() == PendingNodeType) {
        return QVariant();
    }

    // Prefer DisplayRole for proxy filtering / default views.
    if (role == Qt::DisplayRole) {
        switch (node->nodeType()) {
            case ArtistNodeType:
                return node->data(ArtistNameRole);
            case AlbumNodeType:
                return node->data(AlbumNameRole);
            case TrackNodeType:
                return node->data(TrackTitleRole);
            default:
                break;
        }
    }

    return node->data(role);
}

Qt::ItemFlags CollectionModel::flags(const QModelIndex &index) const
{
    if (!index.isValid()) {
        return Qt::ItemFlags();
    }

    return Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled;
}

QModelIndex CollectionModel::index(int row, int column, const QModelIndex &parent) const
{
    if (column != 0 || row < 0) {
        return QModelIndex();
    }

    if (parent.isValid() && parent.column() != 0) {
        return QModelIndex();
    }

    Node *parentNode = d->getNode(parent);
    if (d->populatedNodes.contains(parentNode)) {
        if (row >= parentNode->children.count()) {
            return QModelIndex();
        }
        return createIndex(row, column, parentNode->children.at(row));
    }

    // Placeholder while data is still loading.
    Node *fakeNode = d->fakeNodes.value(parentNode);
    if (!fakeNode) {
        fakeNode = new PendingNode(0);
        d->fakeNodes.insert(parentNode, fakeNode);
        d->reverseFakeNodes.insert(fakeNode, parentNode);
    }
    return createIndex(row, column, fakeNode);
}

QModelIndex CollectionModel::parent(const QModelIndex &index) const
{
    if (!index.isValid()) {
        return QModelIndex();
    }

    Node *node = d->getNode(index);
    Node *parentNode = 0;
    if (node->nodeType() == PendingNodeType) {
        parentNode = d->reverseFakeNodes.value(node);
    } else {
        parentNode = node->parent;
    }

    if (!parentNode || parentNode == d->root) {
        return QModelIndex();
    }

    Node *parent2Node = parentNode->parent;
    if (!parent2Node) {
        return QModelIndex();
    }
    const int row = parent2Node->children.indexOf(parentNode);
    if (row < 0) {
        return QModelIndex();
    }
    return createIndex(row, 0, parentNode);
}

Qt::DropActions CollectionModel::supportedDropActions() const
{
    return Qt::CopyAction | Qt::MoveAction;
}

void CollectionModel::clear()
{
    beginResetModel();
    delete d->root;
    d->root = new Node(0);
    d->pendingNodes.clear();
    d->populatedNodes.clear();
    d->artists.clear();
    d->albums.clear();
    qDeleteAll(d->fakeNodes);
    d->fakeNodes.clear();
    d->reverseFakeNodes.clear();
    endResetModel();

    // Re-populate after a rebuild / reset.
    QTimer::singleShot(0, this, [this]() {
        if (canFetchMore(QModelIndex())) {
            fetchMore(QModelIndex());
        }
    });
}

QStringList CollectionModel::getItemChildrenTracks(const QModelIndex &parent)
{
    return tracksForIndex(parent);
}

QStringList CollectionModel::tracksForIndex(const QModelIndex &index) const
{
    QStringList result;
    if (!index.isValid()) {
        return result;
    }

    Node *node = d->getNode(index);
    if (!node || node->nodeType() == PendingNodeType) {
        return result;
    }

    if (node->nodeType() == TrackNodeType) {
        const QString path = node->data(FilePathRole).toString();
        if (!path.isEmpty()) {
            result << path;
        }
        return result;
    }

    QSqlDatabase db = DatabaseManager::instance()->connectionForCurrentThread();
    QSqlQuery query(db);

    if (node->nodeType() == AlbumNodeType) {
        query.prepare(QLatin1String(
            "SELECT `filename` FROM `tracks` "
            "WHERE `album` = :albumId "
            "ORDER BY `track` ASC, `trackname` ASC"));
        query.bindValue(QLatin1String(":albumId"), node->internalId);
    } else if (node->nodeType() == ArtistNodeType) {
        if (node->internalId == VariousArtistsId) {
            query.prepare(QLatin1String(
                "SELECT `tracks`.`filename` FROM `tracks` "
                "WHERE `tracks`.`album` IN (SELECT `album` FROM `view_various_artists`) "
                "ORDER BY `tracks`.`album` ASC, `tracks`.`track` ASC, `tracks`.`trackname` ASC"));
        } else {
            query.prepare(QLatin1String(
                "SELECT `tracks`.`filename` FROM `tracks` "
                "WHERE `tracks`.`interpret` = :interpretId "
                "  AND `tracks`.`album` NOT IN (SELECT `album` FROM `view_various_artists`) "
                "ORDER BY `tracks`.`album` ASC, `tracks`.`track` ASC, `tracks`.`trackname` ASC"));
            query.bindValue(QLatin1String(":interpretId"), node->internalId);
        }
    } else {
        return result;
    }

    if (!query.exec()) {
        qWarning() << "tracksForIndex query failed:" << query.lastError().text();
        return result;
    }

    while (query.next()) {
        const QString path = query.value(0).toString();
        if (!path.isEmpty()) {
            result << path;
        }
    }
    return result;
}
