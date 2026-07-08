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

#include "collectionbuilder.h"

#include <core/collectionmodel.h>
#include <core/databasemanager.h>
#include <core/supportedformats.h>

#include <taglib/fileref.h>
#include <taglib/tag.h>
#include <taglib/tstring.h>

#include <QCoreApplication>
#include <QDebug>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlError>
#include <QHash>
#include <QHashIterator>
#include <QThread>

using namespace TepSonic;

namespace {

bool pathIsUnderFolders(const QString &path, const QStringList &folders)
{
    for (const QString &folder : folders) {
        const QString normalized = QDir(folder).absolutePath();
        if (path == normalized || path.startsWith(normalized + QLatin1Char('/'))) {
            return true;
        }
    }
    return false;
}

int ensureRowId(QSqlDatabase &db, const QString &table, const QString &column,
                const QVariant &value)
{
    {
        QSqlQuery query(db);
        query.prepare(QStringLiteral("SELECT `id` FROM `%1` WHERE `%2` = :value")
                      .arg(table, column));
        query.bindValue(QLatin1String(":value"), value);
        if (!query.exec()) {
            qWarning() << "Failed to look up" << table << column << ":"
                       << query.lastError().text();
            return -1;
        }
        if (query.next()) {
            return query.value(0).toInt();
        }
    }

    QSqlQuery insert(db);
    insert.prepare(QStringLiteral("INSERT INTO `%1`(`%2`) VALUES(:value)")
                   .arg(table, column));
    insert.bindValue(QLatin1String(":value"), value);
    if (!insert.exec()) {
        qWarning() << "Failed to insert into" << table << ":"
                   << insert.lastError().text();
        return -1;
    }
    return insert.lastInsertId().toInt();
}

} // namespace

CollectionBuilder::CollectionBuilder():
    QObject(),
    QRunnable()
{
    // QObject must be deleted on the thread that owns it (main thread).
    setAutoDelete(false);
}

void CollectionBuilder::run()
{
    DatabaseManager *dbManager = DatabaseManager::instance();
    if (m_folders.isEmpty() || !dbManager->connectionAvailable()) {
        Q_EMIT buildingFinished();
        return;
    }

    // Normalize folder paths once.
    QStringList folders;
    folders.reserve(m_folders.size());
    for (const QString &folder : m_folders) {
        folders << QDir(folder).absolutePath();
    }
    m_folders.clear();

    Q_EMIT buildingStarted();

    bool collectionsChanged = false;
    qDebug() << "Starting collections update for" << folders;

    // Thread-local connection (Qt SQL connections must not be shared across threads).
    QSqlDatabase db = dbManager->connectionForCurrentThread();
    if (!db.isOpen()) {
        qWarning() << "Collection builder has no open database connection";
        Q_EMIT buildingFinished();
        return;
    }

    // Existing tracks that live under the folders we are scanning.
    QHash<QString, uint> dbFiles;
    {
        QSqlQuery query(db);
        if (!query.exec(QLatin1String("SELECT `filename`, `mtime` FROM `tracks`"))) {
            qWarning() << "Failed to load tracks from DB:" << query.lastError().text();
        } else {
            while (query.next()) {
                const QString filename = query.value(0).toString();
                if (pathIsUnderFolders(filename, folders)) {
                    dbFiles.insert(filename, query.value(1).toUInt());
                }
            }
        }
    }

    const QStringList filters = SupportedFormats::extensionsList();

    db.transaction();

    for (const QString &folder : folders) {
        QDir dirlist(folder);
        dirlist.setNameFilters(filters);

        QDirIterator dirIterator(dirlist, QDirIterator::Subdirectories);
        while (dirIterator.hasNext()) {
            dirIterator.next();
            const QFileInfo fileInfo = dirIterator.fileInfo();
            if (!fileInfo.isFile()) {
                continue;
            }

            const QString absolutePath = fileInfo.absoluteFilePath();
            const uint mtime = fileInfo.lastModified().toSecsSinceEpoch();

            if (!dbFiles.contains(absolutePath)) {
                insertTrack(db, absolutePath);
                collectionsChanged = true;
            } else if (dbFiles.value(absolutePath) != mtime) {
                updateTrack(db, absolutePath);
                collectionsChanged = true;
            }

            dbFiles.remove(absolutePath);
        }
    }

    // Files that are still in the DB map were not found on disk.
    QHashIterator<QString, uint> i(dbFiles);
    while (i.hasNext()) {
        i.next();
        removeTrack(db, i.key());
        collectionsChanged = true;
    }
    dbFiles.clear();

    cleanUpDatabase(db);

    if (!db.commit()) {
        qWarning() << "Failed to commit collection rebuild:" << db.lastError().text();
        db.rollback();
    }

    if (collectionsChanged) {
        Q_EMIT collectionChanged();
    }

    // Drop the thread-local connection if we opened one on a worker thread.
    if (QThread::currentThread() != QCoreApplication::instance()->thread()) {
        const QString name = db.connectionName();
        db = QSqlDatabase(); // release reference before removeDatabase
        QSqlDatabase::removeDatabase(name);
    }

    Q_EMIT buildingFinished();
}

void CollectionBuilder::rebuildFolder(const QStringList &folder)
{
    m_folders.append(folder);
}

void CollectionBuilder::insertTrack(QSqlDatabase &db, const QString &filename)
{
    const QFileInfo fileInfo(filename);
    const QString fname = fileInfo.absoluteFilePath();
    const uint mtime = fileInfo.lastModified().toSecsSinceEpoch();

    const TagLib::FileRef f(fname.toLocal8Bit().constData());
    // FileRef::isNull() is not enough sometimes. Let's check the tag() too...
    if (f.isNull() || !f.tag()) {
        qDebug() << filename << "cannot be registered in the collection (TagLib).";
        return;
    }

    const uint trackNo = f.tag()->track();
    QString interpret = QString::fromUtf8(f.tag()->artist().toCString(true));
    QString album = QString::fromUtf8(f.tag()->album().toCString(true));
    QString title = QString::fromUtf8(f.tag()->title().toCString(true));
    const uint year = f.tag()->year();
    QString genre = QString::fromUtf8(f.tag()->genre().toCString(true));
    const uint length = f.audioProperties() ? f.audioProperties()->lengthInSeconds() : 0;
    const int bitrate = f.audioProperties() ? f.audioProperties()->bitrate() : 0;

    if (interpret.isEmpty()) {
        interpret = tr("Unknown artist");
    }
    if (album.isEmpty()) {
        album = tr("Unknown album");
    }
    if (title.isEmpty()) {
        title = fileInfo.baseName();
    }
    if (genre.isEmpty()) {
        genre = tr("Unknown genre");
    }

    const int albumId = ensureRowId(db, QLatin1String("albums"), QLatin1String("album"), album);
    const int genreId = ensureRowId(db, QLatin1String("genres"), QLatin1String("genre"), genre);
    const int interpretId = ensureRowId(db, QLatin1String("interprets"),
                                        QLatin1String("interpret"), interpret);
    const int yearId = ensureRowId(db, QLatin1String("years"), QLatin1String("year"), year);

    if (albumId < 0 || genreId < 0 || interpretId < 0 || yearId < 0) {
        qWarning() << "Skipping track due to failed dimension insert:" << fname;
        return;
    }

    QSqlQuery query(db);
    query.prepare(QLatin1String(
        "INSERT INTO `tracks`(`filename`,`trackname`,`track`,`length`,"
        "                     `interpret`,`album`,`year`,`genre`,`mtime`,`bitrate`)"
        "VALUES(:filename, :trackname, :track, :length,"
        "       :interpret, :album, :year, :genre, :mtime, :bitrate)"));
    query.bindValue(QLatin1String(":filename"), fname);
    query.bindValue(QLatin1String(":trackname"), title);
    query.bindValue(QLatin1String(":track"), trackNo);
    query.bindValue(QLatin1String(":length"), length);
    query.bindValue(QLatin1String(":interpret"), interpretId);
    query.bindValue(QLatin1String(":album"), albumId);
    query.bindValue(QLatin1String(":year"), yearId);
    query.bindValue(QLatin1String(":genre"), genreId);
    query.bindValue(QLatin1String(":mtime"), mtime);
    query.bindValue(QLatin1String(":bitrate"), bitrate);

    if (!query.exec()) {
        qWarning() << "Failed to insert track" << fname << ":" << query.lastError().text();
    }
}

void CollectionBuilder::updateTrack(QSqlDatabase &db, const QString &filename)
{
    // Re-read tags from scratch.
    removeTrack(db, filename);
    insertTrack(db, filename);
}

void CollectionBuilder::removeTrack(QSqlDatabase &db, const QString &filename)
{
    QSqlQuery query(db);
    query.prepare(QLatin1String("DELETE FROM `tracks` WHERE `filename` = :filename"));
    query.bindValue(QLatin1String(":filename"), QFileInfo(filename).absoluteFilePath());
    if (!query.exec()) {
        qWarning() << "Failed to remove track" << filename << ":" << query.lastError().text();
    }
}

void CollectionBuilder::cleanUpDatabase(QSqlDatabase &db)
{
    // Drop unused dimensions first.
    {
        QSqlQuery query(db);
        query.exec(QLatin1String(
            "DELETE FROM `albums` WHERE `id` NOT IN "
            "(SELECT DISTINCT `album` FROM `tracks` WHERE `album` IS NOT NULL)"));
    }
    {
        QSqlQuery query(db);
        query.exec(QLatin1String(
            "DELETE FROM `genres` WHERE `id` NOT IN "
            "(SELECT DISTINCT `genre` FROM `tracks` WHERE `genre` IS NOT NULL)"));
    }
    {
        QSqlQuery query(db);
        query.exec(QLatin1String(
            "DELETE FROM `interprets` WHERE `id` NOT IN "
            "(SELECT DISTINCT `interpret` FROM `tracks` WHERE `interpret` IS NOT NULL)"));
    }
    {
        QSqlQuery query(db);
        query.exec(QLatin1String(
            "DELETE FROM `years` WHERE `id` NOT IN "
            "(SELECT DISTINCT `year` FROM `tracks` WHERE `year` IS NOT NULL)"));
    }

    // Recompute denormalized counters for albums and artists.
    // Artist stats only count non-VA albums (albums with a single artist).
    {
        QSqlQuery query(db);
        query.exec(QLatin1String(
            "UPDATE `albums` SET"
            "  `tracksCnt` = (SELECT COUNT(*) FROM `tracks` WHERE `tracks`.`album` = `albums`.`id`),"
            "  `totalLength` = (SELECT COALESCE(SUM(`length`), 0) FROM `tracks`"
            "                   WHERE `tracks`.`album` = `albums`.`id`)"));
    }
    {
        QSqlQuery query(db);
        query.exec(QLatin1String(
            "UPDATE `interprets` SET"
            "  `albumsCnt` = ("
            "      SELECT COUNT(DISTINCT `tracks`.`album`) FROM `tracks`"
            "      WHERE `tracks`.`interpret` = `interprets`.`id`"
            "        AND `tracks`.`album` NOT IN (SELECT `album` FROM `view_various_artists`)"
            "  ),"
            "  `totalLength` = ("
            "      SELECT COALESCE(SUM(`tracks`.`length`), 0) FROM `tracks`"
            "      WHERE `tracks`.`interpret` = `interprets`.`id`"
            "        AND `tracks`.`album` NOT IN (SELECT `album` FROM `view_various_artists`)"
            "  )"));
    }
}
