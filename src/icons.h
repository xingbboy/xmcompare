#pragma once

#include <QIcon>

enum class IconKind {
    App,
    Home,
    All,
    Diff,
    Same,
    Newer,
    Older,
    Filter,
    FilterOff,
    Rules,
    Copy,
    Expand,
    Collapse,
    Select,
    File,
    Refresh,
    Session,
    PrevSection,
    NextSection,
    Swap,
    Reload,
    Format,
    Edit,
    Partial,
    Minor,
    UpDown,
    Folder,
    TextFile,
    CompareFolder,
    CompareText,
    Check,
    Info,
    Browse,
    UpDir,
    Add,
    Trash,
    ArrowLeft,
    ArrowRight,
    ArrowDown,
    Binary,
    Sync
};

QIcon makeIcon(IconKind kind);
