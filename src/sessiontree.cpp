#include "sessiontree.h"

#include <QFont>

#include "icons.h"

SessionTree::SessionTree(QWidget *parent)
    : QTreeWidget(parent)
{
    setHeaderHidden(true);
    setRootIsDecorated(true);
    setIndentation(14);
    setIconSize(QSize(16, 16));
    setUniformRowHeights(true);
    setAnimated(false);
    setFrameShape(QFrame::NoFrame);
    setAllColumnsShowFocus(true);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setTextElideMode(Qt::ElideRight);
    setStyleSheet(QStringLiteral(
        "QTreeWidget { background-color: #E3E7ED; border: none; }"
        "QTreeWidget::item { padding: 1px 2px; }"
        "QTreeWidget::item:selected { background-color: #B8DDF5; color: #000000; }"
        "QTreeWidget::item:hover:!selected { background-color: #D9E5F1; }"));

    buildNewSection();
    buildSavedSection();

    connect(this, &QTreeWidget::itemClicked, this, &SessionTree::handleItemClicked);
}

void SessionTree::buildNewSection()
{
    QTreeWidgetItem *root = new QTreeWidgetItem(this);
    root->setText(0, QStringLiteral("新建"));
    root->setIcon(0, icons::newSession(16));
    root->setData(0, KindRole, KindRoot);
    QFont rootFont = root->font(0);
    rootFont.setBold(true);
    root->setFont(0, rootFont);

    const CompareType types[] = {CompareType::FolderCompare, CompareType::TextCompare};
    for (CompareType type : types) {
        QTreeWidgetItem *item = new QTreeWidgetItem(root);
        item->setText(0, QStringLiteral("%1(%2)")
                             .arg(compareTypeTitle(type), compareTypeShortcut(type)));
        item->setIcon(0, type == CompareType::FolderCompare ? icons::folderPair(16)
                                                           : icons::textPair(16));
        item->setData(0, KindRole, KindNewSession);
        item->setData(0, TypeRole, static_cast<int>(type));
        item->setToolTip(0, compareTypeDescription(type));
    }

    root->setExpanded(true);
}

void SessionTree::buildSavedSection()
{
    QTreeWidgetItem *root = new QTreeWidgetItem(this);
    root->setText(0, QStringLiteral("自动保存"));
    root->setIcon(0, icons::folder(16));
    root->setData(0, KindRole, KindRoot);
    root->setToolTip(0, QStringLiteral("自动保存的会话"));

    QTreeWidgetItem *today = addGroup(root, QStringLiteral("今天"), true);
    addSession(today,
               QStringLiteral("asynccheck-p0-2026-12-14-18-27-48.log <-> asynccheck-p0-2026-12-14-18-27-48.log"),
               QStringLiteral("D:/work/logs/asynccheck-p0-2026-12-14-18-27-48.log"),
               QStringLiteral("E:/backup/logs/asynccheck-p0-2026-12-14-18-27-48.log"),
               false);
    addSession(today,
               QStringLiteral("framework <-> framework - dist"),
               QStringLiteral("D:/work/framework"),
               QStringLiteral("D:/work/release/framework - dist"),
               true);
    addSession(today,
               QStringLiteral("libcocos2d <-> libcocos2d-luahelper"),
               QStringLiteral("D:/work/libcocos2d"),
               QStringLiteral("D:/work/libcocos2d-luahelper"),
               true);

    QTreeWidgetItem *twoDays = addGroup(root, QStringLiteral("2 天前"), false);
    addSession(twoDays,
               QStringLiteral("config.ini <-> config.ini.new"),
               QStringLiteral("D:/work/config.ini"),
               QStringLiteral("D:/work/config.ini.new"),
               false);
    addSession(twoDays,
               QStringLiteral("script <-> script"),
               QStringLiteral("D:/work/script"),
               QStringLiteral("E:/release/script"),
               true);

    QTreeWidgetItem *threeDays = addGroup(root, QStringLiteral("3 天前"), false);
    addSession(threeDays,
               QStringLiteral("main.cpp <-> main.cpp"),
               QStringLiteral("D:/work/src/main.cpp"),
               QStringLiteral("D:/work/src/main.cpp.bak"),
               false);

    QTreeWidgetItem *older = addGroup(root, QStringLiteral("超过 6 天以前"), false);
    addSession(older,
               QStringLiteral("Package <-> Package"),
               QStringLiteral("D:/work/Package"),
               QStringLiteral("E:/release/Package"),
               true);
    addSession(older,
               QStringLiteral("README.md <-> README.md"),
               QStringLiteral("D:/work/README.md"),
               QStringLiteral("D:/work/README.md.old"),
               false);
    addSession(older,
               QStringLiteral("ui <-> ui"),
               QStringLiteral("D:/work/ui"),
               QStringLiteral("E:/release/ui"),
               true);

    root->setExpanded(true);
}

QTreeWidgetItem *SessionTree::addGroup(QTreeWidgetItem *parent, const QString &title, bool expanded)
{
    QTreeWidgetItem *item = new QTreeWidgetItem(parent);
    item->setText(0, title);
    item->setIcon(0, icons::folder(16));
    item->setData(0, KindRole, KindGroup);
    item->setExpanded(expanded);
    return item;
}

void SessionTree::addSession(QTreeWidgetItem *parent,
                             const QString &title,
                             const QString &leftPath,
                             const QString &rightPath,
                             bool isFolder)
{
    QTreeWidgetItem *item = new QTreeWidgetItem(parent);
    item->setText(0, title);
    item->setIcon(0, isFolder ? icons::folderPair(16) : icons::document(16));
    item->setData(0, KindRole, KindSession);
    item->setData(0, LeftPathRole, leftPath);
    item->setData(0, RightPathRole, rightPath);
    item->setToolTip(0, QStringLiteral("%1\n%2").arg(leftPath, rightPath));
}

void SessionTree::handleItemClicked(QTreeWidgetItem *item, int column)
{
    Q_UNUSED(column);

    if (!item)
        return;

    switch (item->data(0, KindRole).toInt()) {
    case KindRoot:
    case KindGroup:
        item->setExpanded(!item->isExpanded());
        break;
    case KindNewSession:
        emit newSessionRequested(static_cast<CompareType>(item->data(0, TypeRole).toInt()));
        break;
    case KindSession:
        emit sessionActivated(item->text(0),
                              item->data(0, LeftPathRole).toString(),
                              item->data(0, RightPathRole).toString());
        break;
    default:
        break;
    }
}
