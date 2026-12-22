/*
    Copyright 2016-2025 melonDS team

    This file is part of melonDS.

    melonDS is free software: you can redistribute it and/or modify it under
    the terms of the GNU General Public License as published by the Free
    Software Foundation, either version 3 of the License, or (at your option)
    any later version.

    melonDS is distributed in the hope that it will be useful, but WITHOUT ANY
    WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
    FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.

    You should have received a copy of the GNU General Public License along
    with melonDS. If not, see http://www.gnu.org/licenses/.
*/

#ifndef GAMELIBRARY_H
#define GAMELIBRARY_H

#include <QWidget>
#include <QStringList>
#include <QPixmap>
#include <QSet>

#include "Config.h"

class QLineEdit;
class QListView;
class QLabel;
class QMenu;
class QStackedWidget;
class QStandardItemModel;
class QModelIndex;

// Start page shown while no game is running: lists the DS ROMs found in the
// user's ROM folders (plus files added one by one) with their banner icon and
// title. Double-clicking a game boots it.
class GameLibraryWidget : public QWidget
{
    Q_OBJECT

public:
    explicit GameLibraryWidget(Config::Table& cfg, QWidget* parent = nullptr);

public slots:
    void refresh();

signals:
    void launchRequested(const QString& path);
    void openROMRequested();

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private slots:
    void onAddFolder();
    void onAddFiles();
    void onActivated(const QModelIndex& index);
    void onClicked(const QModelIndex& index);
    void onContextMenu(const QPoint& pos);

private:
    QWidget* createEmptyPage();
    QWidget* createListPage();
    void rebuildFolderMenu();
    void populate();

    QStringList folders();
    QStringList files();
    void setFolders(const QStringList& list);
    void setFiles(const QStringList& list);
    void addPaths(const QStringList& paths);

    Config::Table& cfg;

    QStackedWidget* pages;
    QWidget* emptyPage;
    QWidget* listPage;
    QLineEdit* search;
    QListView* list;
    QLabel* countLabel;
    QMenu* folderMenu;
    QStandardItemModel* model;

    struct GameEntry
    {
        QString path;
        QString title;
        QString detail;
        QString folder;
        QPixmap icon;
        bool manual;
    };
    QList<GameEntry> entries;
    QSet<QString> collapsedFolders;
};

// game title from a DS banner (0x840 bytes), in the UI language when there is one
QString ndsBannerTitle(const QByteArray& banner);

#endif // GAMELIBRARY_H
