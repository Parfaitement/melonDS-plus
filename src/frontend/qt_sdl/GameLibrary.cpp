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

#include <algorithm>

#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QLocale>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QPushButton>
#include <QSet>
#include <QCollator>
#include <QMap>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QHash>
#include <QUrl>
#include <QVBoxLayout>
#include <QtEndian>

#include "GameLibrary.h"

namespace
{

enum
{
    PathRole = Qt::UserRole + 1,
    DetailRole,
    IconRole,
    ManualRole,
    HeaderRole,
    FolderRole,
    CollapsedRole,
    CountRole,
};

const QStringList kRomPatterns = {"*.nds", "*.dsi", "*.srl"};
const int kMaxScannedFiles = 5000;

bool isRomFile(const QString& path)
{
    const QString suffix = QFileInfo(path).suffix().toLower();
    return suffix == "nds" || suffix == "dsi" || suffix == "srl";
}

QString pathKey(const QString& path)
{
    QString key = QDir::cleanPath(QDir::fromNativeSeparators(path));
#ifdef Q_OS_WIN
    key = key.toLower();
#endif
    return key;
}

// Banner title slot matching the UI language (Japanese, English, French,
// German, Italian, Spanish), English otherwise.
int bannerLanguage()
{
    switch (QLocale().language())
    {
    case QLocale::Japanese: return 0;
    case QLocale::French: return 2;
    case QLocale::German: return 3;
    case QLocale::Italian: return 4;
    case QLocale::Spanish: return 5;
    default: return 1;
    }
}

struct RomInfo
{
    QString title;
    QPixmap icon;
};

QString bannerTitle(const QByteArray& banner, int lang)
{
    const char* base = banner.constData() + 0x240 + lang * 0x100;
    QString raw;
    for (int i = 0; i < 128; i++)
    {
        char16_t c = qFromLittleEndian<quint16>(base + i * 2);
        if (c == 0) break;
        raw += QChar(c);
    }

    QStringList lines;
    for (const QString& line : raw.split('\n'))
    {
        QString l = line.trimmed();
        if (!l.isEmpty()) lines << l;
    }

    // the last line is the publisher
    if (lines.size() >= 2) lines.removeLast();
    return lines.join(' ');
}

QPixmap bannerIcon(const QByteArray& banner)
{
    QRgb palette[16];
    for (int i = 0; i < 16; i++)
    {
        quint16 c = qFromLittleEndian<quint16>(banner.constData() + 0x220 + i * 2);
        int r = c & 0x1F, g = (c >> 5) & 0x1F, b = (c >> 10) & 0x1F;
        palette[i] = qRgba((r << 3) | (r >> 2), (g << 3) | (g >> 2), (b << 3) | (b >> 2), i ? 255 : 0);
    }

    // 32x32, 4bpp, stored as 4x4 tiles of 8x8 pixels
    QImage img(32, 32, QImage::Format_ARGB32);
    const uchar* pixels = reinterpret_cast<const uchar*>(banner.constData() + 0x20);
    for (int tile = 0; tile < 16; tile++)
    {
        int tx = (tile & 3) * 8, ty = (tile >> 2) * 8;
        for (int i = 0; i < 32; i++)
        {
            uchar byte = pixels[tile * 32 + i];
            int x = tx + (i & 3) * 2, y = ty + (i >> 2);
            img.setPixel(x, y, palette[byte & 0xF]);
            img.setPixel(x + 1, y, palette[byte >> 4]);
        }
    }

    // keep the pixel art sharp when it gets drawn at a larger size
    return QPixmap::fromImage(img.scaled(128, 128, Qt::IgnoreAspectRatio, Qt::FastTransformation));
}

RomInfo readRomInfo(const QString& path)
{
    RomInfo info;

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return info;

    QByteArray header = file.read(0x200);
    if (header.size() < 0x200)
        return info;

    info.title = QString::fromLatin1(header.constData(), qstrnlen(header.constData(), 12)).trimmed();

    quint32 bannerOffset = qFromLittleEndian<quint32>(header.constData() + 0x68);
    if (bannerOffset < 0x200 || !file.seek(bannerOffset))
        return info;

    QByteArray banner = file.read(0x840);
    if (banner.size() < 0x840)
        return info;

    quint16 version = qFromLittleEndian<quint16>(banner.constData());
    if (version != 1 && version != 2 && version != 3 && version != 0x103)
        return info;

    QString title = bannerTitle(banner, bannerLanguage());
    if (title.isEmpty()) title = bannerTitle(banner, 1);
    if (!title.isEmpty()) info.title = title;

    info.icon = bannerIcon(banner);
    return info;
}

}

QString ndsBannerTitle(const QByteArray& banner)
{
    if (banner.size() < 0x840) return {};
    QString title = bannerTitle(banner, bannerLanguage());
    if (title.isEmpty()) title = bannerTitle(banner, 1);
    return title;
}

namespace
{

QColor mutedColor(const QPalette& pal)
{
    QColor c = pal.color(QPalette::Text);
    c.setAlphaF(0.6);
    return c;
}

class GameItemDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        QFontMetrics fm(option.font);
        if (index.data(HeaderRole).toBool())
            return QSize(200, fm.height() + 20);
        return QSize(200, std::max(56, fm.height() * 2 + 22));
    }

    void paintHeader(QPainter* p, const QStyleOptionViewItem& opt, const QModelIndex& index) const
    {
        p->save();
        p->setRenderHint(QPainter::Antialiasing);

        const QRect r = opt.rect.adjusted(10, 6, -10, 0);
        const QColor muted = mutedColor(opt.palette);

        // chevron: pointing down when open, right when collapsed
        QPointF c(r.left() + 5, r.center().y() + 0.5);
        QPainterPath chevron;
        if (index.data(CollapsedRole).toBool())
        {
            chevron.moveTo(c + QPointF(-2, -4));
            chevron.lineTo(c + QPointF(2, 0));
            chevron.lineTo(c + QPointF(-2, 4));
        }
        else
        {
            chevron.moveTo(c + QPointF(-4, -2));
            chevron.lineTo(c + QPointF(0, 2));
            chevron.lineTo(c + QPointF(4, -2));
        }
        p->setPen(QPen(muted, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p->setBrush(Qt::NoBrush);
        p->drawPath(chevron);

        QFont nameFont = opt.font;
        nameFont.setWeight(QFont::DemiBold);
        QFontMetrics nameFm(nameFont);
        QFontMetrics countFm(opt.font);

        const QString count = QString::number(index.data(CountRole).toInt());
        const int countWidth = countFm.horizontalAdvance(count);
        const int nameLeft = r.left() + 18;
        const int nameMax = r.right() - countWidth - 24 - nameLeft;
        const QString name = nameFm.elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideMiddle, nameMax);
        const int nameWidth = nameFm.horizontalAdvance(name);

        QColor nameColor = opt.palette.color(QPalette::Text);
        nameColor.setAlphaF(0.85);
        p->setFont(nameFont);
        p->setPen(nameColor);
        p->drawText(QRect(nameLeft, r.top(), nameWidth + 2, r.height()), Qt::AlignLeft | Qt::AlignVCenter, name);

        p->setFont(opt.font);
        p->setPen(muted);
        p->drawText(QRect(r.right() - countWidth, r.top(), countWidth, r.height()), Qt::AlignRight | Qt::AlignVCenter, count);

        // thin rule between the folder name and the game count
        QColor line = opt.palette.color(QPalette::Text);
        line.setAlphaF(0.12);
        const int ruleLeft = nameLeft + nameWidth + 12, ruleRight = r.right() - countWidth - 12;
        if (ruleRight > ruleLeft)
        {
            p->setPen(QPen(line, 1));
            p->drawLine(QPointF(ruleLeft, r.center().y() + 0.5), QPointF(ruleRight, r.center().y() + 0.5));
        }

        p->restore();
    }

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        QStyleOptionViewItem opt(option);
        initStyleOption(&opt, index);

        if (index.data(HeaderRole).toBool())
        {
            paintHeader(p, opt, index);
            return;
        }

        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        p->setRenderHint(QPainter::SmoothPixmapTransform);

        // selection and hover background
        const QRectF bg = QRectF(opt.rect).adjusted(3.5, 2.5, -3.5, -2.5);
        if (opt.state & QStyle::State_Selected)
        {
            QColor fill = opt.palette.color(QPalette::Highlight);
            QColor border = fill;
            fill.setAlphaF(0.22);
            border.setAlphaF(0.9);
            p->setPen(QPen(border, 1));
            p->setBrush(fill);
            p->drawRoundedRect(bg, 6, 6);
        }
        else if (opt.state & QStyle::State_MouseOver)
        {
            QColor fill = opt.palette.color(QPalette::Text);
            fill.setAlphaF(0.06);
            p->setPen(Qt::NoPen);
            p->setBrush(fill);
            p->drawRoundedRect(bg, 6, 6);
        }

        const QRect r = opt.rect.adjusted(10, 0, -10, 0);
        const QRect iconRect(r.left(), r.center().y() - 19, 38, 38);

        QPixmap icon = index.data(IconRole).value<QPixmap>();
        if (!icon.isNull())
        {
            p->drawPixmap(iconRect, icon);
        }
        else
        {
            QColor fill = opt.palette.color(QPalette::Text);
            fill.setAlphaF(0.08);
            QPainterPath path;
            path.addRoundedRect(iconRect, 6, 6);
            p->fillPath(path, fill);
        }

        const int textLeft = iconRect.right() + 12;
        const int textWidth = r.right() - textLeft;

        QFont titleFont = opt.font;
        titleFont.setWeight(QFont::DemiBold);
        QFontMetrics titleFm(titleFont);
        QFontMetrics detailFm(opt.font);

        const int blockHeight = titleFm.height() + 2 + detailFm.height();
        int y = opt.rect.top() + (opt.rect.height() - blockHeight) / 2;

        p->setFont(titleFont);
        p->setPen(opt.palette.color(QPalette::Text));
        p->drawText(QRect(textLeft, y, textWidth, titleFm.height()), Qt::AlignLeft | Qt::AlignVCenter,
                    titleFm.elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight, textWidth));

        y += titleFm.height() + 2;
        p->setFont(opt.font);
        p->setPen(mutedColor(opt.palette));
        p->drawText(QRect(textLeft, y, textWidth, detailFm.height()), Qt::AlignLeft | Qt::AlignVCenter,
                    detailFm.elidedText(index.data(DetailRole).toString(), Qt::ElideMiddle, textWidth));

        p->restore();
    }
};

void setMuted(QLabel* label)
{
    QPalette pal = label->palette();
    pal.setColor(QPalette::WindowText, mutedColor(pal));
    label->setPalette(pal);
}

}

GameLibraryWidget::GameLibraryWidget(Config::Table& cfg, QWidget* parent)
    : QWidget(parent), cfg(cfg)
{
    setAcceptDrops(true);

    model = new QStandardItemModel(this);

    emptyPage = createEmptyPage();
    listPage = createListPage();

    pages = new QStackedWidget(this);
    pages->addWidget(emptyPage);
    pages->addWidget(listPage);

    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(pages);

    refresh();
}

QWidget* GameLibraryWidget::createEmptyPage()
{
    QWidget* page = new QWidget(this);

    QLabel* logo = new QLabel(page);
    const qreal dpr = devicePixelRatioF();
    QPixmap pix = QPixmap(":/melon-logo").scaled(QSize(84, 84) * dpr, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    pix.setDevicePixelRatio(dpr);
    logo->setPixmap(pix);
    logo->setAlignment(Qt::AlignCenter);

    QLabel* title = new QLabel("No games yet", page);
    QFont titleFont = title->font();
    titleFont.setPointSizeF(titleFont.pointSizeF() * 1.35);
    titleFont.setWeight(QFont::DemiBold);
    title->setFont(titleFont);
    title->setAlignment(Qt::AlignCenter);

    QLabel* hint = new QLabel("Choose the folder where you keep your DS games,\nor drop .nds files here.", page);
    hint->setAlignment(Qt::AlignCenter);
    setMuted(hint);

    QPushButton* addFolder = new QPushButton("Choose ROM folder...", page);
    addFolder->setDefault(true);
    connect(addFolder, &QPushButton::clicked, this, &GameLibraryWidget::onAddFolder);

    QPushButton* openRom = new QPushButton("Open a ROM...", page);
    connect(openRom, &QPushButton::clicked, this, &GameLibraryWidget::openROMRequested);

    QHBoxLayout* buttons = new QHBoxLayout();
    buttons->setSpacing(8);
    buttons->addStretch();
    buttons->addWidget(addFolder);
    buttons->addWidget(openRom);
    buttons->addStretch();

    QVBoxLayout* layout = new QVBoxLayout(page);
    layout->setContentsMargins(24, 24, 24, 24);
    layout->addStretch(3);
    layout->addWidget(logo);
    layout->addSpacing(18);
    layout->addWidget(title);
    layout->addSpacing(6);
    layout->addWidget(hint);
    layout->addSpacing(20);
    layout->addLayout(buttons);
    layout->addStretch(4);

    return page;
}

QWidget* GameLibraryWidget::createListPage()
{
    QWidget* page = new QWidget(this);

    search = new QLineEdit(page);
    search->setPlaceholderText("Search");
    search->setClearButtonEnabled(true);
    connect(search, &QLineEdit::textChanged, this, &GameLibraryWidget::populate);

    QMenu* addMenu = new QMenu(page);
    addMenu->addAction("Add ROM folder...", this, &GameLibraryWidget::onAddFolder);
    addMenu->addAction("Add ROM files...", this, &GameLibraryWidget::onAddFiles);
    addMenu->addSeparator();
    folderMenu = addMenu->addMenu("Remove folder");
    addMenu->addSeparator();
    addMenu->addAction("Refresh", this, &GameLibraryWidget::refresh);

    QPushButton* addButton = new QPushButton("Add", page);
    addButton->setMenu(addMenu);

    QHBoxLayout* header = new QHBoxLayout();
    header->setSpacing(6);
    header->addWidget(search, 1);
    header->addWidget(addButton);

    list = new QListView(page);
    list->setModel(model);
    list->setItemDelegate(new GameItemDelegate(list));
    list->setFrameShape(QFrame::NoFrame);
    list->setEditTriggers(QAbstractItemView::NoEditTriggers);
    list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list->setContextMenuPolicy(Qt::CustomContextMenu);
    list->setMouseTracking(true);
    connect(list, &QListView::activated, this, &GameLibraryWidget::onActivated);
    connect(list, &QListView::clicked, this, &GameLibraryWidget::onClicked);
    connect(list, &QListView::customContextMenuRequested, this, &GameLibraryWidget::onContextMenu);

    countLabel = new QLabel(page);
    setMuted(countLabel);

    QVBoxLayout* layout = new QVBoxLayout(page);
    layout->setContentsMargins(10, 10, 10, 8);
    layout->setSpacing(8);
    layout->addLayout(header);
    layout->addWidget(list, 1);
    layout->addWidget(countLabel);

    return page;
}

QStringList GameLibraryWidget::folders()
{
    QStringList ret;
    Config::Array arr = cfg.GetArray("Library.Folders");
    for (size_t i = 0; i < arr.Size(); i++)
    {
        QString path = arr.GetQString(i);
        if (!path.isEmpty()) ret << path;
    }
    return ret;
}

QStringList GameLibraryWidget::files()
{
    QStringList ret;
    Config::Array arr = cfg.GetArray("Library.Files");
    for (size_t i = 0; i < arr.Size(); i++)
    {
        QString path = arr.GetQString(i);
        if (!path.isEmpty()) ret << path;
    }
    return ret;
}

void GameLibraryWidget::setFolders(const QStringList& list)
{
    Config::Array arr = cfg.GetArray("Library.Folders");
    arr.Clear();
    for (int i = 0; i < list.size(); i++)
        arr.SetQString(i, list[i]);
    Config::Save();
}

void GameLibraryWidget::setFiles(const QStringList& list)
{
    Config::Array arr = cfg.GetArray("Library.Files");
    arr.Clear();
    for (int i = 0; i < list.size(); i++)
        arr.SetQString(i, list[i]);
    Config::Save();
}

void GameLibraryWidget::addPaths(const QStringList& paths)
{
    QStringList folderList = folders();
    QStringList fileList = files();

    QSet<QString> known;
    for (const QString& f : folderList) known.insert(pathKey(f));
    for (const QString& f : fileList) known.insert(pathKey(f));

    bool foldersChanged = false, filesChanged = false;
    for (const QString& p : paths)
    {
        QFileInfo fi(p);
        QString path = QDir::cleanPath(QDir::fromNativeSeparators(fi.absoluteFilePath()));
        if (known.contains(pathKey(path))) continue;

        if (fi.isDir())
        {
            folderList << path;
            foldersChanged = true;
        }
        else if (fi.isFile() && isRomFile(path))
        {
            fileList << path;
            filesChanged = true;
        }
        else
            continue;

        known.insert(pathKey(path));
    }

    if (foldersChanged) setFolders(folderList);
    if (filesChanged) setFiles(fileList);
    if (foldersChanged || filesChanged) refresh();
}

void GameLibraryWidget::refresh()
{
    const QStringList folderList = folders();
    const QStringList fileList = files();

    model->clear();

    struct Entry
    {
        QString path;
        bool manual;
        RomInfo info;
    };
    QList<Entry> scannedRoms;
    QSet<QString> seen;

    auto addRom = [&](const QString& path, bool manual)
    {
        QString key = pathKey(path);
        if (seen.contains(key)) return;
        seen.insert(key);

        scannedRoms.append({path, manual, readRomInfo(path)});
    };

    int scanned = 0;
    for (const QString& folder : folderList)
    {
        QDirIterator it(folder, kRomPatterns, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext() && scanned < kMaxScannedFiles)
        {
            addRom(it.next(), false);
            scanned++;
        }
    }

    for (const QString& file : fileList)
    {
        if (QFileInfo::exists(file))
            addRom(file, true);
    }

    // ROM hacks usually keep the banner of the game they're based on: when
    // several entries share a title, the file name tells them apart better
    QHash<QString, int> titleCount;
    for (const Entry& e : scannedRoms)
        titleCount[e.info.title]++;

    QLocale locale;
    entries.clear();
    for (const Entry& e : scannedRoms)
    {
        QFileInfo fi(e.path);
        const QString size = locale.formattedDataSize(fi.size(), 0, QLocale::DataSizeTraditionalFormat);

        QString title = e.info.title, detail = fi.fileName();
        if (title.isEmpty())
            title = fi.completeBaseName();
        else if (titleCount[title] > 1)
        {
            detail = title;
            title = fi.completeBaseName();
        }

        entries.append({e.path, title, QString("%1  \u00B7  %2").arg(detail, size),
                        QDir::cleanPath(QDir::fromNativeSeparators(fi.absolutePath())), e.info.icon, e.manual});
    }

    rebuildFolderMenu();
    populate();
}

// Fills the list from the scanned entries: one header per folder, then its
// games sorted by title. The search text filters games and hides empty folders.
void GameLibraryWidget::populate()
{
    const QString selected = list->currentIndex().data(PathRole).toString();
    const QString filter = search->text().trimmed();

    QMap<QString, QList<const GameEntry*>> groups;
    QHash<QString, QString> groupPath;
    int shown = 0;
    for (const GameEntry& e : entries)
    {
        if (!filter.isEmpty() &&
            !e.title.contains(filter, Qt::CaseInsensitive) &&
            !e.detail.contains(filter, Qt::CaseInsensitive) &&
            !QFileInfo(e.path).fileName().contains(filter, Qt::CaseInsensitive))
            continue;

        const QString key = pathKey(e.folder);
        groups[key].append(&e);
        groupPath[key] = e.folder;
        shown++;
    }

    QCollator collator;
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    collator.setNumericMode(true);

    model->clear();
    QModelIndex toSelect;
    for (auto it = groups.begin(); it != groups.end(); ++it)
    {
        QList<const GameEntry*>& games = it.value();
        std::sort(games.begin(), games.end(), [&](const GameEntry* a, const GameEntry* b)
        {
            return collator.compare(a->title, b->title) < 0;
        });

        const QString path = groupPath[it.key()];
        QString name = QDir(path).dirName();
        if (name.isEmpty()) name = QDir::toNativeSeparators(path);

        // folders stay open while searching so matches are never hidden
        const bool collapsed = filter.isEmpty() && collapsedFolders.contains(it.key());

        QStandardItem* header = new QStandardItem(name);
        header->setData(true, HeaderRole);
        header->setData(it.key(), FolderRole);
        header->setData(collapsed, CollapsedRole);
        header->setData(int(games.size()), CountRole);
        header->setToolTip(QDir::toNativeSeparators(path));
        header->setFlags(Qt::ItemIsEnabled);
        model->appendRow(header);

        if (collapsed) continue;

        for (const GameEntry* e : games)
        {
            QStandardItem* item = new QStandardItem(e->title);
            item->setData(e->path, PathRole);
            item->setData(e->detail, DetailRole);
            item->setData(e->icon, IconRole);
            item->setData(e->manual, ManualRole);
            item->setToolTip(QDir::toNativeSeparators(e->path));
            model->appendRow(item);

            if (e->path == selected)
                toSelect = item->index();
        }
    }

    if (toSelect.isValid())
        list->setCurrentIndex(toSelect);

    const bool libraryEmpty = folders().isEmpty() && files().isEmpty();
    const int total = entries.size();

    if (libraryEmpty)
        countLabel->clear();
    else if (total == 0)
        countLabel->setText("No DS games found in your folders");
    else if (shown != total)
        countLabel->setText(QString("%1 of %2 games").arg(shown).arg(total));
    else
        countLabel->setText(total == 1 ? QString("1 game") : QString("%1 games").arg(total));

    pages->setCurrentWidget(libraryEmpty ? emptyPage : listPage);
}

void GameLibraryWidget::rebuildFolderMenu()
{
    folderMenu->clear();

    const QStringList folderList = folders();
    for (const QString& folder : folderList)
    {
        folderMenu->addAction(QDir::toNativeSeparators(folder), this, [this, folder]()
        {
            QStringList list = folders();
            list.removeAll(folder);
            setFolders(list);
            refresh();
        });
    }

    folderMenu->setEnabled(!folderList.isEmpty());
}

void GameLibraryWidget::onAddFolder()
{
    QString start = cfg.GetQString("LastROMFolder");
    QString dir = QFileDialog::getExistingDirectory(this, "Choose ROM folder", start);
    if (dir.isEmpty()) return;

    addPaths({dir});
}

void GameLibraryWidget::onAddFiles()
{
    QString start = cfg.GetQString("LastROMFolder");
    QStringList picked = QFileDialog::getOpenFileNames(this, "Add ROM files", start,
                                                       "DS ROMs (*.nds *.dsi *.srl)");
    if (picked.isEmpty()) return;

    addPaths(picked);
}

void GameLibraryWidget::onClicked(const QModelIndex& index)
{
    if (!index.data(HeaderRole).toBool()) return;

    const QString key = index.data(FolderRole).toString();
    if (collapsedFolders.contains(key))
        collapsedFolders.remove(key);
    else
        collapsedFolders.insert(key);
    populate();
}

void GameLibraryWidget::onActivated(const QModelIndex& index)
{
    QString path = index.data(PathRole).toString();
    if (!path.isEmpty())
        emit launchRequested(QDir::toNativeSeparators(path));
}

void GameLibraryWidget::onContextMenu(const QPoint& pos)
{
    QModelIndex index = list->indexAt(pos);
    if (!index.isValid() || index.data(HeaderRole).toBool()) return;

    const QString path = index.data(PathRole).toString();

    QMenu menu(this);
    QAction* play = menu.addAction("Play");
    menu.setDefaultAction(play);
    connect(play, &QAction::triggered, this, [this, index]() { onActivated(index); });

    menu.addAction("Show in folder", this, [path]()
    {
#ifdef Q_OS_WIN
        QProcess::startDetached("explorer.exe", {"/select,", QDir::toNativeSeparators(path)});
#else
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
#endif
    });

    if (index.data(ManualRole).toBool())
    {
        menu.addSeparator();
        menu.addAction("Remove from library", this, [this, path]()
        {
            QStringList list = files();
            for (int i = list.size() - 1; i >= 0; i--)
            {
                if (pathKey(list[i]) == pathKey(path))
                    list.removeAt(i);
            }
            setFiles(list);
            refresh();
        });
    }

    menu.exec(list->viewport()->mapToGlobal(pos));
}

void GameLibraryWidget::dragEnterEvent(QDragEnterEvent* event)
{
    if (!event->mimeData()->hasUrls()) return;

    for (const QUrl& url : event->mimeData()->urls())
    {
        QFileInfo fi(url.toLocalFile());
        if (fi.isDir() || (fi.isFile() && isRomFile(fi.filePath())))
        {
            event->acceptProposedAction();
            return;
        }
    }
}

void GameLibraryWidget::dropEvent(QDropEvent* event)
{
    QStringList paths;
    for (const QUrl& url : event->mimeData()->urls())
    {
        if (url.isLocalFile())
            paths << url.toLocalFile();
    }

    addPaths(paths);
    event->acceptProposedAction();
}
