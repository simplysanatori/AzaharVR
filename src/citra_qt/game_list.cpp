// Copyright 2015-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv3 or any later version
// Refer to the LICENSE.txt file included.

#include <iostream>
#include <QActionGroup>
#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QList>
#include <QMenu>
#include <QMessageBox>
#include <QModelIndex>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <QScreen>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QThreadPool>
#include <QToolButton>
#include <QTreeView>
#include <fmt/format.h>
#include "citra_qt/citra_qt.h"
#include "citra_qt/compatibility_list.h"
#include "citra_qt/frame_texture_pack.h" // AzaharFrame
#include "citra_qt/frame_texture_parts.h" // AzaharFrame texparts
#include "citra_qt/game_list.h"
#include "citra_qt/game_list_p.h"
#include "citra_qt/game_list_worker.h"
#include "citra_qt/uisettings.h"
#include "common/frame_product.h"
#include "common/alt_core_types.h"
#include "common/common_paths.h"
#include "common/file_util.h"
#include "common/logging/log.h"
#include "common/settings.h"
#include "core/core.h"
#include "core/loader/loader.h" // AzaharFrame texparts
#ifdef ENABLE_ALT_CORES
#include "frame_xr/menu/badge_seal.h"
#endif
#include "core/file_sys/archive_extsavedata.h"
#include "core/file_sys/archive_source_sd_savedata.h"
#include "core/hle/service/am/am.h"
#include "core/hle/service/fs/archive.h"
#include "qcursor.h"

// On Mac OS X, the Return key does not trigger the activation signal for some reason. Fix it.
void GameListTreeView::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Return) {
        const QModelIndex idx = currentIndex();
        if (idx.isValid()) {
            emit activated(idx);
            return;
        }
    }
    QTreeView::keyPressEvent(event);
}

void GameListTreeView::setFocusFromKeyboard() {
    setFocus(Qt::TabFocusReason);
    // if something is selected, we are good to go
    if (selectionModel()->hasSelection())
        return;

    // if something is indexed but not selected, we want to select that
    QModelIndex target = currentIndex();

    // ...unless it is not visible in which case we want to select the first fully visible game
    const QRect viewport_rect = viewport()->rect();
    const bool current_target_visible =
        target.isValid() && target.parent().isValid() && viewport_rect.contains(visualRect(target));
    if (!current_target_visible) {
        target = indexAt(viewport_rect.topLeft());
        if (!viewport_rect.contains(visualRect(target)))
            target = indexBelow(target);
        while (target.isValid() && !target.parent().isValid()) {
            target = indexBelow(target);
        }
    }
    // ... unless there are no such games, in which case we just select the first game
    if (!target.isValid()) {
        for (int i = 0; i < model()->rowCount(); i++) {
            const QModelIndex folder = model()->index(i, 0);
            if (model()->rowCount(folder) > 0) {
                target = model()->index(0, 0, folder);
                break;
            }
        }
    }

    if (target.isValid()) {
        setCurrentIndex(target);
        selectionModel()->select(target,
                                 QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        scrollTo(target);
    }
}

GameListSearchField::KeyReleaseEater::KeyReleaseEater(GameList* gamelist, QObject* parent)
    : QObject(parent), gamelist{gamelist} {}

// EventFilter in order to process systemkeys while editing the searchfield
bool GameListSearchField::KeyReleaseEater::eventFilter(QObject* obj, QEvent* event) {
    // Up/Down/Tab: hand focus to the tree view, selecting a game if need be
    if (event->type() == QEvent::KeyPress) {
        const auto* press = static_cast<QKeyEvent*>(event);
        if (press->key() == Qt::Key_Up || press->key() == Qt::Key_Down ||
            press->key() == Qt::Key_Tab) {
            gamelist->tree_view->setFocusFromKeyboard();
            return true; // consume so the line edit doesn't also handle it
        }
        return QObject::eventFilter(obj, event);
    }

    // If it isn't a KeyRelease event then continue with standard event processing
    if (event->type() != QEvent::KeyRelease)
        return QObject::eventFilter(obj, event);

    QKeyEvent* keyEvent = static_cast<QKeyEvent*>(event);
    QString edit_filter_text = gamelist->search_field->edit_filter->text().toLower();

    // If the searchfield's text hasn't changed special function keys get checked
    // If no function key changes the searchfield's text the filter doesn't need to get reloaded
    if (edit_filter_text == edit_filter_text_old) {
        switch (keyEvent->key()) {
        // Escape: Resets the searchfield
        case Qt::Key_Escape: {
            if (edit_filter_text_old.isEmpty()) {
                return QObject::eventFilter(obj, event);
            } else {
                gamelist->search_field->edit_filter->clear();
                edit_filter_text.clear();
            }
            break;
        }
        // Return and Enter
        // If the enter key gets pressed first checks how many and which entry is visible
        // If there is only one result launch this game
        case Qt::Key_Return:
        case Qt::Key_Enter: {
            if (gamelist->search_field->visible == 1) {
                const QString file_path = gamelist->GetLastFilterResultItem();

                // To avoid loading error dialog loops while confirming them using enter
                // Also users usually want to run a different game after closing one
                gamelist->search_field->edit_filter->clear();
                edit_filter_text.clear();
                emit gamelist->GameChosen(file_path);
            } else {
                return QObject::eventFilter(obj, event);
            }
            break;
        }
        default:
            return QObject::eventFilter(obj, event);
        }
    }
    edit_filter_text_old = edit_filter_text;
    return QObject::eventFilter(obj, event);
}

void GameListSearchField::setFilterResult(int visible, int total) {
    this->visible = visible;
    this->total = total;

    label_filter_result->setText(QStringLiteral("%1/%2").arg(visible).arg(total));
}

bool GameListSearchField::IsEmpty() const {
    return edit_filter->text().isEmpty();
}

QString GameListSearchField::Text() const {
    return edit_filter->text();
}

QString GameList::GetLastFilterResultItem() const {
    QString file_path;
    const int folderCount = item_model->rowCount();

    for (int i = 0; i < folderCount; ++i) {
        const QStandardItem* folder = item_model->item(i, 0);
        const QModelIndex folder_index = folder->index();
        const int children_count = folder->rowCount();

        for (int j = 0; j < children_count; ++j) {
            if (tree_view->isRowHidden(j, folder_index)) {
                continue;
            }

            const QStandardItem* child = folder->child(j, 0);
            file_path = child->data(GameListItemPath::FullPathRole).toString();
        }
    }

    return file_path;
}

void GameListSearchField::clear() {
    edit_filter->clear();
}

void GameListSearchField::setFocus() {
    if (edit_filter->isVisible()) {
        edit_filter->setFocus();
    }
}

GameListSearchField::GameListSearchField(GameList* parent) : QWidget{parent} {
    auto* const key_release_eater = new KeyReleaseEater(parent, this);
    layout_filter = new QHBoxLayout;
    layout_filter->setContentsMargins(8, 8, 8, 8);
    label_filter = new QLabel;
    edit_filter = new QLineEdit;
    edit_filter->clear();
    edit_filter->installEventFilter(key_release_eater);
    edit_filter->setClearButtonEnabled(true);
    connect(edit_filter, &QLineEdit::textChanged, parent, &GameList::OnTextChanged);
    label_filter_result = new QLabel;
    button_filter_close = new QToolButton(this);
    button_filter_close->setText(QStringLiteral("X"));
    button_filter_close->setCursor(Qt::ArrowCursor);
    button_filter_close->setStyleSheet(
        QStringLiteral("QToolButton{ border: none; padding: 0px; color: "
                       "#000000; font-weight: bold; background: #F0F0F0; }"
                       "QToolButton:hover{ border: none; padding: 0px; color: "
                       "#EEEEEE; font-weight: bold; background: #E81123}"));
    connect(button_filter_close, &QToolButton::clicked, parent, &GameList::OnFilterCloseClicked);
    layout_filter->setSpacing(10);
    layout_filter->addWidget(label_filter);
    layout_filter->addWidget(edit_filter);
    layout_filter->addWidget(label_filter_result);
    layout_filter->addWidget(button_filter_close);
    setLayout(layout_filter);
    RetranslateUI();
}

/**
 * Checks if all words separated by spaces are contained in another string
 * This offers a word order insensitive search function
 *
 * @param String that gets checked if it contains all words of the userinput string
 * @param String containing all words getting checked
 * @return true if the haystack contains all words of userinput
 */
static bool ContainsAllWords(const QString& haystack, const QString& userinput) {
    const QStringList userinput_split = userinput.split(QLatin1Char{' '}, Qt::SkipEmptyParts);

    return std::all_of(userinput_split.begin(), userinput_split.end(),
                       [&haystack](const QString& s) { return haystack.contains(s); });
}

// Syncs the expanded state of Game Directories with settings to persist across sessions
void GameList::OnItemExpanded(const QModelIndex& item) {
    const auto type = item.data(GameListItem::TypeRole).value<GameListItemType>();
    const bool is_dir = type == GameListItemType::CustomDir ||
                        type == GameListItemType::InstalledDir ||
                        type == GameListItemType::SystemDir;

    if (!is_dir) {
        return;
    }

    UISettings::values.game_dirs[item.data(GameListDir::GameDirRole).toInt()].expanded =
        tree_view->isExpanded(item);
}

// Event in order to filter the gamelist after editing the searchfield
void GameList::OnTextChanged(const QString& new_text) {
    const int folder_count = tree_view->model()->rowCount();
    QString edit_filter_text = new_text.toLower();
    QStandardItem* folder;
    int children_total = 0;

    // If the searchfield is empty every item is visible
    // Otherwise the filter gets applied
    if (edit_filter_text.isEmpty()) {
        tree_view->setRowHidden(0, item_model->invisibleRootItem()->index(),
                                UISettings::values.favorited_ids.size() == 0);
        int shown_total = 0;
        for (int i = 1; i < folder_count; ++i) {
            folder = item_model->item(i, 0);
            const QModelIndex folder_index = folder->index();
            const int children_count = folder->rowCount();
            for (int j = 0; j < children_count; ++j) {
                ++children_total;
#ifdef ENABLE_ALT_CORES
                const bool shown = PassesSystemFilter(folder->child(j, 0));
                tree_view->setRowHidden(j, folder_index, !shown);
                shown_total += shown ? 1 : 0;
#else
                tree_view->setRowHidden(j, folder_index, false);
                ++shown_total;
#endif
            }
        }
#ifdef ENABLE_ALT_CORES
        // the Favorites row's copies follow the chip too
        if (folder_count > 0 && item_model->item(0, 0) != nullptr &&
            item_model->item(0, 0)->type() == static_cast<int>(GameListItemType::Favorites)) {
            const QStandardItem* favorites = item_model->item(0, 0);
            for (int j = 0; j < favorites->rowCount(); ++j) {
                tree_view->setRowHidden(j, favorites->index(),
                                        !PassesSystemFilter(favorites->child(j, 0)));
            }
        }
#endif
        search_field->setFilterResult(shown_total, children_total);
    } else {
        tree_view->setRowHidden(0, item_model->invisibleRootItem()->index(), true);
        int result_count = 0;
        for (int i = 1; i < folder_count; ++i) {
            folder = item_model->item(i, 0);
            const QModelIndex folder_index = folder->index();
            const int children_count = folder->rowCount();
            for (int j = 0; j < children_count; ++j) {
                ++children_total;
                const QStandardItem* child = folder->child(j, 0);
                const QString file_path =
                    child->data(GameListItemPath::FullPathRole).toString().toLower();
                const QString file_title =
                    child->data(GameListItemPath::LongTitleRole).toString().toLower();
                const QString file_program_id =
                    child->data(GameListItemPath::ProgramIdRole).toString().toLower();

                // Only items which filename in combination with its title contains all words
                // that are in the searchfield will be visible in the gamelist
                // The search is case insensitive because of toLower()
                // I decided not to use Qt::CaseInsensitive in containsAllWords to prevent
                // multiple conversions of edit_filter_text for each game in the gamelist
                const QString file_name =
                    file_path.mid(file_path.lastIndexOf(QLatin1Char{'/'}) + 1) + QLatin1Char{' '} +
                    file_title;
                if ((ContainsAllWords(file_name, edit_filter_text) ||
                     (file_program_id.length() == 16 &&
                      edit_filter_text.contains(file_program_id)))
#ifdef ENABLE_ALT_CORES
                    && PassesSystemFilter(child)
#endif
                ) {
                    tree_view->setRowHidden(j, folder_index, false);
                    ++result_count;
                } else {
                    tree_view->setRowHidden(j, folder_index, true);
                }
                search_field->setFilterResult(result_count, children_total);
            }
        }
    }
}

void GameList::OnUpdateThemedIcons() {
    for (int i = 0; i < item_model->invisibleRootItem()->rowCount(); i++) {
        QStandardItem* child = item_model->invisibleRootItem()->child(i);

        const int icon_size = IconSizes.at(UISettings::values.game_list_icon_size.GetValue());
        switch (child->data(GameListItem::TypeRole).value<GameListItemType>()) {
        case GameListItemType::InstalledDir:
            child->setData(QIcon::fromTheme(QStringLiteral("sd_card")).pixmap(icon_size),
                           Qt::DecorationRole);
            break;
        case GameListItemType::SystemDir:
            child->setData(QIcon::fromTheme(QStringLiteral("chip")).pixmap(icon_size),
                           Qt::DecorationRole);
            break;
        case GameListItemType::CustomDir: {
            const UISettings::GameDir& game_dir =
                UISettings::values.game_dirs[child->data(GameListDir::GameDirRole).toInt()];
            const QString icon_name = QFileInfo::exists(game_dir.path)
                                          ? QStringLiteral("folder")
                                          : QStringLiteral("bad_folder");
            child->setData(QIcon::fromTheme(icon_name).pixmap(icon_size), Qt::DecorationRole);
            break;
        }
        case GameListItemType::AddDir:
            child->setData(QIcon::fromTheme(QStringLiteral("plus")).pixmap(icon_size),
                           Qt::DecorationRole);
            break;
        case GameListItemType::Favorites:
            child->setData(
                QIcon::fromTheme(QStringLiteral("star"))
                    .pixmap(icon_size)
                    .scaled(icon_size, icon_size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation),
                Qt::DecorationRole);
            break;
        default:
            break;
        }
    }
}

void GameList::OnFilterCloseClicked() {
    main_window->filterBarSetChecked(false);
}

class CartridgeIconDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override {
        QStyleOptionViewItem opt(option);
        initStyleOption(&opt, index);

        QStyle* style = opt.widget ? opt.widget->style() : QApplication::style();

        // Draw the default item (background, text, selection, etc.), the text only as far as what
        // is drawn at the row's right edge
        const int reserved = ReservedWidth(index, opt);
        if (reserved > 0) {
            QStyleOptionViewItem row(opt);
            row.text.clear();
            row.icon = QIcon();
            row.features &=
                ~(QStyleOptionViewItem::HasDisplay | QStyleOptionViewItem::HasDecoration);
            style->drawControl(QStyle::CE_ItemViewItem, &row, painter, opt.widget);
            QStyleOptionViewItem text(opt);
            text.rect.setRight(std::max(opt.rect.left(), opt.rect.right() - reserved));
            style->drawControl(QStyle::CE_ItemViewItem, &text, painter, opt.widget);
        } else {
            style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, opt.widget);
        }

        // Draw cartridge inserted icon
        if (HasCartridge(index)) {
            QPixmap pixmap = QIcon::fromTheme(QStringLiteral("cartridge")).pixmap(24);

            QSize pmSize = pixmap.size() / pixmap.devicePixelRatio();

            QRect pmRect(opt.rect.right() - pmSize.width() - kMargin,
                         opt.rect.center().y() - pmSize.height() / 2, pmSize.width(),
                         pmSize.height());

            painter->drawPixmap(pmRect, pixmap);
        }

#ifdef ENABLE_ALT_CORES
        // The badges from the row's right edge, Two Screens first
        int right = opt.rect.right() - kMargin;
        if (index.data(GameListItemPath::TwoScreensRole).toBool()) {
            right = DrawTwoScreensGlyph(painter, opt, right);
        }
        if (index.data(GameListItemPath::PokeDaisyRole).toBool()) {
            DrawPokeDaisySeal(painter, opt, right);
        }
#endif
    }

private:
    static constexpr int kMargin = 12; ///< from the row's right edge
    static constexpr int kGap = 8;     ///< between the badges, and to the text

    static bool HasCartridge(const QModelIndex& index) {
        return index.data(GameListItemPath::CanInsertRole).value<quint32>() &&
               UISettings::values.inserted_cartridge.GetValue() ==
                   index.data(GameListItemPath::FullPathRole).value<QString>().toStdString();
    }

    /// The room that what is drawn at the row's right edge takes, with the gap to the text; 0
    /// without any.
    static int ReservedWidth(const QModelIndex& index, const QStyleOptionViewItem& opt) {
        int width = 0;
        if (HasCartridge(index)) {
            width = std::max(width, 24 + kMargin + kGap);
        }
#ifdef ENABLE_ALT_CORES
        const int badge = BadgeHeight(opt);
        int badges = 0;
        if (badge >= 8 && index.data(GameListItemPath::TwoScreensRole).toBool()) {
            badges += (badge - 2) / 2 * 4 / 3 + kGap;
        }
        if (badge >= 12 && index.data(GameListItemPath::PokeDaisyRole).toBool()) {
            badges += badge + kGap;
        }
        if (badges > 0) {
            width = std::max(width, badges + kMargin);
        }
#endif
        return width;
    }

#ifdef ENABLE_ALT_CORES
    static QColor InkOf(const QStyleOptionViewItem& opt) {
        return opt.palette.color(opt.state & QStyle::State_Selected ? QPalette::HighlightedText
                                                                    : QPalette::Text);
    }
    static int BadgeHeight(const QStyleOptionViewItem& opt) {
        return std::min(20, opt.rect.height() - 4);
    }

    /// Two stacked rectangles ending at `right`. Returns where the badge before them ends.
    static int DrawTwoScreensGlyph(QPainter* painter, const QStyleOptionViewItem& opt, int right) {
        const int total_h = BadgeHeight(opt);
        if (total_h < 8) {
            return right;
        }
        const int gap = 2;
        const int rect_h = (total_h - gap) / 2;
        const int rect_w = rect_h * 4 / 3;
        const int x = right - rect_w;
        const int y = opt.rect.center().y() - total_h / 2;
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(QPen(InkOf(opt), 1.5));
        painter->setBrush(Qt::NoBrush);
        painter->drawRoundedRect(QRectF(x, y, rect_w, rect_h), 2, 2);
        painter->drawRoundedRect(QRectF(x, y + rect_h + gap, rect_w, rect_h), 2, 2);
        painter->restore();
        return x - kGap;
    }

    /// The PokeDaisy badge (menu/badge_seal.h), ending at `right`.
    static void DrawPokeDaisySeal(QPainter* painter, const QStyleOptionViewItem& opt, int right) {
        namespace Seal = FrameXr::Menu::Seal;
        const qreal size = BadgeHeight(opt);
        if (size < 12) {
            return;
        }
        const qreal r = size / 2;
        const QPointF c(right - r, opt.rect.center().y() + 0.5);
        const auto circle = [&c](qreal radius, QPointF at = {}) {
            QPainterPath path;
            path.addEllipse(c + at, radius, radius);
            return path;
        };
        QPainterPath seal = circle(r * Seal::kBody);
        for (int i = 0; i < Seal::kLobes; ++i) {
            const auto [x, y] = Seal::Lobe(i);
            seal = seal.united(circle(r * Seal::kLobe, {r * x, r * y}));
        }
        QPainterPath cut;
        cut.addRect(QRectF(c.x() - r * Seal::kBody, c.y() - r * Seal::kBand / 2,
                           r * Seal::kBody * 2, r * Seal::kBand));
        cut = cut.united(circle(r * Seal::kButtonGap)).subtracted(circle(r * Seal::kButton));
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->fillPath(seal.subtracted(cut), InkOf(opt));
        painter->restore();
    }
#endif
};

GameList::GameList(PlayTime::PlayTimeManager& play_time_manager_, GMainWindow* parent)
    : QWidget{parent}, play_time_manager{play_time_manager_} {
    watcher = new QFileSystemWatcher(this);
    connect(watcher, &QFileSystemWatcher::directoryChanged, this, &GameList::RefreshGameDirectory,
            Qt::UniqueConnection);

    this->main_window = parent;
    layout = new QVBoxLayout;
    tree_view = new GameListTreeView;
    search_field = new GameListSearchField(this);
    item_model = new QStandardItemModel(tree_view);
    tree_view->setModel(item_model);

    tree_view->setAlternatingRowColors(true);
    tree_view->setSelectionMode(QHeaderView::SingleSelection);
    tree_view->setSelectionBehavior(QHeaderView::SelectRows);
    tree_view->setVerticalScrollMode(QHeaderView::ScrollPerPixel);
    tree_view->setHorizontalScrollMode(QHeaderView::ScrollPerPixel);
    tree_view->setSortingEnabled(true);
    tree_view->setEditTriggers(QHeaderView::NoEditTriggers);
    tree_view->setContextMenuPolicy(Qt::CustomContextMenu);
    tree_view->setStyleSheet(QStringLiteral("QTreeView{ border: none; }"));
    tree_view->setItemDelegateForColumn(0, new CartridgeIconDelegate(tree_view));
    tree_view->header()->setContextMenuPolicy(Qt::CustomContextMenu);
    UpdateColumnVisibility();

    item_model->insertColumns(0, COLUMN_COUNT);
    RetranslateUI();
    item_model->setSortRole(GameListItemPath::SortRole);

    connect(main_window, &GMainWindow::UpdateThemedIcons, this, &GameList::OnUpdateThemedIcons);
    connect(main_window, &GMainWindow::InstalledTitlesChanged, this,
            &GameList::RefreshGameDirectory);
    connect(tree_view, &QTreeView::activated, this, &GameList::ValidateEntry);
    connect(tree_view, &QTreeView::customContextMenuRequested, this, &GameList::PopupContextMenu);
    connect(tree_view, &QTreeView::expanded, this, &GameList::OnItemExpanded);
    connect(tree_view, &QTreeView::collapsed, this, &GameList::OnItemExpanded);
    connect(tree_view->header(), &QHeaderView::customContextMenuRequested, this,
            &GameList::PopupHeaderContextMenu);

    // We must register all custom types with the Qt Automoc system so that we are able to use
    // it with signals/slots. In this case, QList falls under the umbrells of custom types.
    qRegisterMetaType<QList<QStandardItem*>>("QList<QStandardItem*>");

    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

#ifdef ENABLE_ALT_CORES
    BuildSystemChips();
#endif
    layout->addWidget(tree_view);
    layout->addWidget(search_field);
    setLayout(layout);
}

GameList::~GameList() {
    emit ShouldCancelWorker();
}

void GameList::SetFilterFocus() {
    if (tree_view->model()->rowCount() > 0) {
        search_field->setFocus();
    }
}

void GameList::SetFilterVisible(bool visibility) {
    search_field->setVisible(visibility);
}

void GameList::SetDirectoryWatcherEnabled(bool enabled) {
    if (enabled) {
        connect(watcher, &QFileSystemWatcher::directoryChanged, this,
                &GameList::RefreshGameDirectory, Qt::UniqueConnection);
    } else {
        disconnect(watcher, &QFileSystemWatcher::directoryChanged, this,
                   &GameList::RefreshGameDirectory);
    }
}

void GameList::ClearFilter() {
    search_field->clear();
}

void GameList::AddDirEntry(GameListDir* entry_items) {
    item_model->invisibleRootItem()->appendRow(entry_items);
    tree_view->setExpanded(
        entry_items->index(),
        UISettings::values.game_dirs[entry_items->data(GameListDir::GameDirRole).toInt()].expanded);
}

void GameList::AddEntry(const QList<QStandardItem*>& entry_items, GameListDir* parent) {
    parent->appendRow(entry_items);
}

void GameList::ValidateEntry(const QModelIndex& item) {
    const auto selected = item.sibling(item.row(), 0);

    switch (selected.data(GameListItem::TypeRole).value<GameListItemType>()) {
    case GameListItemType::Game: {
        QString file_path = selected.data(GameListItemPath::FullPathRole).toString();
        if (file_path.isEmpty())
            return;
        // AzaharFrame ctgp7b: an installed title's .app as the title has it now. A game can install
        // a title again while it runs (CTGP-7's launcher does on its first run: a new content ID),
        // and the row kept the path of the list's last scan; that file is gone. The row started
        // nothing, without a word, until Azahar was started again.
        const QString current = QString::fromStdString(Service::AM::ListedContentPath(
            file_path.toStdString(),
            static_cast<Service::FS::MediaType>(
                selected.data(GameListItemPath::MediaTypeRole).toUInt()),
            selected.data(GameListItemPath::ProgramIdRole).toULongLong()));
        if (current != file_path) {
            LOG_WARNING(Frontend, "game list: {} is gone{}", file_path.toStdString(),
                        current.isEmpty() ? ", the list is scanned again"
                                          : "; the title's content now: " + current.toStdString());
            // the rows again (now, or once the game it starts stops)
            RefreshIfPending(true);
            if (current.isEmpty()) {
                return;
            }
            file_path = current;
        }
        const QFileInfo file_info(file_path);
        if (!file_info.exists() || file_info.isDir())
            return;
        // Users usually want to run a different game after closing one
        search_field->clear();
        emit GameChosen(file_path);
        break;
    }
    case GameListItemType::AddDir:
        emit AddDirectory();
        break;
    default:
        break;
    }
}

bool GameList::IsEmpty() const {
    for (int i = 0; i < item_model->rowCount(); i++) {
        const QStandardItem* child = item_model->invisibleRootItem()->child(i);
        const auto type = static_cast<GameListItemType>(child->type());

        if (!child->hasChildren() &&
            (type == GameListItemType::InstalledDir || type == GameListItemType::SystemDir)) {
            item_model->invisibleRootItem()->removeRow(child->row());
            i--;
        }
    }

    return !item_model->invisibleRootItem()->hasChildren();
}

void GameList::DonePopulating(const QStringList& watch_list) {
    emit ShowList(!IsEmpty());

    item_model->invisibleRootItem()->appendRow(new GameListAddDir());

    // Add favorites row
    item_model->invisibleRootItem()->insertRow(0, new GameListFavorites());
    tree_view->setRowHidden(0, item_model->invisibleRootItem()->index(),
                            UISettings::values.favorited_ids.size() == 0);
    tree_view->expand(item_model->invisibleRootItem()->child(0)->index());
    for (const auto id : UISettings::values.favorited_ids) {
        AddFavorite(id);
    }

    // Clear out the old directories to watch for changes and add the new ones
    auto watch_dirs = watcher->directories();
    if (!watch_dirs.isEmpty()) {
        watcher->removePaths(watch_dirs);
    }
    // Workaround: Add the watch paths in chunks to allow the gui to refresh
    // This prevents the UI from stalling when a large number of watch paths are added
    // Also artificially caps the watcher to a certain number of directories
    constexpr qsizetype LIMIT_WATCH_DIRECTORIES = 5000;
    constexpr int SLICE_SIZE = 25;
    const qsizetype len = std::min(watch_list.length(), LIMIT_WATCH_DIRECTORIES);
    for (qsizetype i = 0; i < len; i += SLICE_SIZE) {
        watcher->addPaths(watch_list.mid(i, i + SLICE_SIZE));
        QCoreApplication::processEvents();
    }
    tree_view->setEnabled(true);
    const int folderCount = tree_view->model()->rowCount();
    int children_total = 0;
    for (int i = 1; i < folderCount; ++i) {
        children_total += item_model->item(i, 0)->rowCount();
    }
    search_field->setFilterResult(children_total, children_total);
    if (children_total > 0) {
        search_field->setFocus();
    }
    item_model->sort(tree_view->header()->sortIndicatorSection(),
                     tree_view->header()->sortIndicatorOrder());
#ifdef ENABLE_ALT_CORES
    UpdateSystemChips();
#endif

    // resize all columns except for Name to fit their contents
    for (int i = 1; i < COLUMN_COUNT; i++) {
        tree_view->resizeColumnToContents(i);
    }
    tree_view->header()->setStretchLastSection(true);

    emit PopulatingCompleted();
}

// Creating a pop-up on a secondary screen that has a different DPI causes the pop-up to appear
// in the wrong position. So first set the screen the menu should appear in before creatig it, so
// that it uses the correct DPI.
static void ExecContextMenu(QMenu& menu, const QPoint& global_pos) {
    if (QScreen* screen = QGuiApplication::screenAt(global_pos)) {
        menu.setScreen(screen);
    }
    menu.exec(global_pos);
}

void GameList::PopupContextMenu(const QPoint& menu_location) {
    QModelIndex item = tree_view->indexAt(menu_location);
    if (!item.isValid())
        return;

    const auto selected = item.sibling(item.row(), 0);
    QMenu context_menu;
    switch (selected.data(GameListItem::TypeRole).value<GameListItemType>()) {
    case GameListItemType::Game:
        AddGamePopup(context_menu, selected.data(GameListItemPath::FullPathRole).toString(),
                     selected.data(GameListItemPath::TitleRole).toString(),
                     selected.data(GameListItemPath::ProgramIdRole).toULongLong(),
                     selected.data(GameListItemPath::ExtdataIdRole).toULongLong(),
                     static_cast<Service::FS::MediaType>(
                         selected.data(GameListItemPath::MediaTypeRole).toUInt()),
                     selected.data(GameListItemPath::CanInsertRole).toUInt() != 0);
        break;
    case GameListItemType::CustomDir:
        AddPermDirPopup(context_menu, selected);
        AddCustomDirPopup(context_menu, selected);
        break;
    case GameListItemType::InstalledDir:
    case GameListItemType::SystemDir:
        AddPermDirPopup(context_menu, selected);
        break;
    case GameListItemType::Favorites:
        AddFavoritesPopup(context_menu);
        break;
    default:
        break;
    }

    ExecContextMenu(context_menu, tree_view->viewport()->mapToGlobal(menu_location));
}

void GameList::PopupHeaderContextMenu(const QPoint& menu_location) {
    const QModelIndex item = tree_view->indexAt(menu_location);
    if (!item.isValid()) {
        return;
    }

    QMenu context_menu;
    static const QMap<QString, Settings::Setting<bool>*> columns{
        {tr("Compatibility"), &UISettings::values.show_compat_column},
        {tr("Region"), &UISettings::values.show_region_column},
        {tr("File type"), &UISettings::values.show_type_column},
        {tr("Size"), &UISettings::values.show_size_column},
#ifdef ENABLE_ALT_CORES
        {tr("System"), &UISettings::values.show_system_column},
#endif
        {tr("Play time"), &UISettings::values.show_play_time_column}};

    QActionGroup* column_group = new QActionGroup(this);
    column_group->setExclusive(false);
    for (const auto& key : columns.keys()) {
        QAction* action = column_group->addAction(context_menu.addAction(key));
        action->setCheckable(true);
        action->setChecked(columns[key]->GetValue());
        connect(action, &QAction::toggled, [this, key](bool value) {
            *columns[key] = !columns[key]->GetValue();
            UpdateColumnVisibility();
        });
    }

    ExecContextMenu(context_menu, tree_view->viewport()->mapToGlobal(menu_location));
}

void GameList::UpdateColumnVisibility() {
    tree_view->setColumnHidden(COLUMN_COMPATIBILITY, !UISettings::values.show_compat_column);
    tree_view->setColumnHidden(COLUMN_REGION, !UISettings::values.show_region_column);
    tree_view->setColumnHidden(COLUMN_FILE_TYPE, !UISettings::values.show_type_column);
    tree_view->setColumnHidden(COLUMN_SIZE, !UISettings::values.show_size_column);
    tree_view->setColumnHidden(COLUMN_PLAY_TIME, !UISettings::values.show_play_time_column);
#ifdef ENABLE_ALT_CORES
    // only once a DS, GBA or Game Boy game is listed
    tree_view->setColumnHidden(COLUMN_SYSTEM,
                               !(UISettings::values.show_system_column && has_alt_games));
#endif
}

#ifdef ENABLE_OPENGL
void ForEachOpenGLCacheFile(u64 program_id, auto func) {
    for (const std::string_view cache_type : {"separable", "conventional"}) {
        const std::string path = fmt::format("{}opengl/precompiled/{}/{:016X}.bin",
                                             FileUtil::GetUserPath(FileUtil::UserPath::ShaderDir),
                                             cache_type, program_id);
        QFile file{QString::fromStdString(path)};
        func(file);
    }
    const std::string path =
        fmt::format("{}opengl/transferable/{:016X}.bin",
                    FileUtil::GetUserPath(FileUtil::UserPath::ShaderDir), program_id);
    QFile file{QString::fromStdString(path)};
    func(file);
}
#endif

#ifdef ENABLE_VULKAN
void ForEachVulkanCacheFile(u64 program_id, auto func) {
    for (const std::string_view cache_type : {"vs", "fs", "gs", "pl"}) {
        const std::string path = fmt::format("{}vulkan/transferable/{:016X}_{}.vkch",
                                             FileUtil::GetUserPath(FileUtil::UserPath::ShaderDir),
                                             program_id, cache_type);
        QFile file{QString::fromStdString(path)};
        func(file);
    }

    FileUtil::ForeachDirectoryEntry(
        nullptr,
        fmt::format("{}vulkan/pipeline", FileUtil::GetUserPath(FileUtil::UserPath::ShaderDir)),
        [program_id, &func]([[maybe_unused]] u64* num_entries_out, const std::string& directory,
                            const std::string& virtual_name) {
            if (virtual_name.starts_with(fmt::format("{:016X}", program_id))) {
                QFile file{QString::fromStdString(directory + DIR_SEP + virtual_name)};
                func(file);
            }

            return true;
        });
}
#endif

void GameList::AddGamePopup(QMenu& context_menu, const QString& path, const QString& name,
                            u64 program_id, u64 extdata_id, Service::FS::MediaType media_type,
                            bool can_insert) {
    QAction* favorite = context_menu.addAction(tr("Favorite"));
    bool is_inserted =
        can_insert && UISettings::values.inserted_cartridge.GetValue() == path.toStdString();
    QAction* cartridge_insert = nullptr;
    if (can_insert) {
        cartridge_insert =
            context_menu.addAction(is_inserted ? tr("Eject Cartridge") : tr("Insert Cartridge"));
    }
    context_menu.addSeparator();
    QMenu* open_menu = context_menu.addMenu(tr("Open"));
    QAction* open_application_location = open_menu->addAction(tr("Application Location"));
    open_menu->addSeparator();
    QAction* open_save_location = open_menu->addAction(tr("Save Data Location"));
    QAction* open_extdata_location = open_menu->addAction(tr("Extra Data Location"));
    QAction* open_update_location = open_menu->addAction(tr("Update Data Location"));
    QAction* open_dlc_location = open_menu->addAction(tr("DLC Data Location"));
    open_menu->addSeparator();
    QAction* open_texture_dump_location = open_menu->addAction(tr("Texture Dump Location"));
    QAction* open_texture_load_location = open_menu->addAction(tr("Custom Texture Location"));
    QAction* open_mods_location = open_menu->addAction(tr("Mods Location"));

    QAction* dump_romfs = context_menu.addAction(tr("Dump RomFS"));

    QMenu* shader_menu = context_menu.addMenu(tr("Disk Shader Cache"));
    QAction* open_shader_cache_location = shader_menu->addAction(tr("Open Shader Cache Location"));
    shader_menu->addSeparator();
#ifdef ENABLE_OPENGL
    QAction* delete_opengl_disk_shader_cache =
        shader_menu->addAction(tr("Delete OpenGL Shader Cache"));
#endif
#ifdef ENABLE_VULKAN
    QAction* delete_vulkan_disk_shader_cache =
        shader_menu->addAction(tr("Delete Vulkan Shader Cache"));
#endif

    QMenu* uninstall_menu = context_menu.addMenu(tr("Uninstall"));
    QAction* uninstall_all = uninstall_menu->addAction(tr("Everything"));
    uninstall_menu->addSeparator();
    QAction* uninstall_game = uninstall_menu->addAction(tr("Application"));
    QAction* uninstall_update = uninstall_menu->addAction(tr("Update"));
    QAction* uninstall_dlc = uninstall_menu->addAction(tr("DLC"));

    QAction* remove_play_time_data = context_menu.addAction(tr("Remove Play Time Data"));

#if !defined(__APPLE__)
    QMenu* shortcut_menu = context_menu.addMenu(tr("Create Shortcut"));
    QAction* create_desktop_shortcut = shortcut_menu->addAction(tr("Add to Desktop"));
    QAction* create_applications_menu_shortcut =
        shortcut_menu->addAction(tr("Add to Applications Menu"));
#endif

#ifdef ENABLE_DEVELOPER_OPTIONS
    context_menu.addSeparator();
    QAction* stress_test_launch = context_menu.addAction(tr("Stress Test: App Launch"));
#endif

    context_menu.addSeparator();
    QAction* properties = context_menu.addAction(tr("Properties"));

    const u32 program_id_high = (program_id >> 32) & 0xFFFFFFFF;
    // TODO: Use proper bitmasks for these kinds of checks.
    const bool is_application = program_id_high == 0x00040000 || program_id_high == 0x00040002 ||
                                program_id_high == 0x00040010;

#ifdef ENABLE_OPENGL
    bool opengl_cache_exists = false;
    ForEachOpenGLCacheFile(
        program_id, [&opengl_cache_exists](QFile& file) { opengl_cache_exists |= file.exists(); });
#endif

#ifdef ENABLE_VULKAN
    bool vulkan_cache_exists = false;
    ForEachVulkanCacheFile(
        program_id, [&vulkan_cache_exists](QFile& file) { vulkan_cache_exists |= file.exists(); });
#endif

    favorite->setVisible(program_id != 0);
    favorite->setCheckable(true);
    favorite->setChecked(UISettings::values.favorited_ids.contains(program_id));

    std::string sdmc_dir = FileUtil::GetUserPath(FileUtil::UserPath::SDMCDir);
    open_save_location->setEnabled(
        is_application && FileUtil::Exists(FileSys::ArchiveSource_SDSaveData::GetSaveDataPathFor(
                              sdmc_dir, program_id)));

    if (extdata_id) {
        open_extdata_location->setEnabled(
            is_application &&
            FileUtil::Exists(FileSys::GetExtDataPathFromId(sdmc_dir, extdata_id)));
    } else {
        open_extdata_location->setVisible(false);
    }

    const auto update_program_id = program_id | 0xE00000000;
    const auto dlc_program_id = program_id | 0x8C00000000;

    const auto is_installed =
        media_type == Service::FS::MediaType::NAND || media_type == Service::FS::MediaType::SDMC;
    const auto has_update =
        is_application && FileUtil::Exists(Service::AM::GetTitlePath(Service::FS::MediaType::SDMC,
                                                                     update_program_id) +
                                           "content/");
    const auto has_dlc =
        is_application &&
        FileUtil::Exists(Service::AM::GetTitlePath(Service::FS::MediaType::SDMC, dlc_program_id) +
                         "content/");

    if (Common::AltCore::IsAltKey(program_id)) {
        // a DS, GBA or Game Boy game: nothing of the 3DS's saves, shaders or installs applies
        open_menu->menuAction()->setVisible(false);
        dump_romfs->setVisible(false);
        shader_menu->menuAction()->setVisible(false);
        uninstall_menu->menuAction()->setVisible(false);
#if !defined(__APPLE__)
        shortcut_menu->menuAction()->setVisible(false);
#endif
#ifdef ENABLE_DEVELOPER_OPTIONS
        stress_test_launch->setVisible(false);
#endif
    }

    open_application_location->setEnabled(is_installed);
    open_update_location->setEnabled(has_update);
    open_dlc_location->setEnabled(has_dlc);
    open_texture_dump_location->setEnabled(is_application);
    open_texture_load_location->setEnabled(is_application);
    open_mods_location->setEnabled(is_application);
    dump_romfs->setEnabled(is_application);

#ifdef ENABLE_FRAME_XR
    // AzaharFrame: convert the title's texture pack to ASTC, or go back to the original one
#ifdef AZAHARVR_PC // AzaharVR: on a PC only Use Original (its GPU reads no ASTC)
    if (is_application && FrameTexturePack::HasPack(program_id) &&
        FrameTexturePack::IsOptimized(program_id)) {
#else
    if (is_application && FrameTexturePack::HasPack(program_id)) {
#endif
        // AzaharFrame texlayers: with several packs on, these act on the top one: named
        const QString top = FrameTexturePack::TopPackName(program_id);
        const QString optimize_for = QString::fromLatin1(Common::FrameProduct::kHeadset);
        auto* texture_pack = new QAction(FrameTexturePack::IsOptimized(program_id)
                                             ? (top.isEmpty() ? tr("Use Original Texture Pack")
                                                              : tr("Use Original %1").arg(top))
                                             : (top.isEmpty() ? tr("Optimize Texture Pack for %1...").arg(optimize_for)
                                                              : tr("Optimize %1 for %2...").arg(top, optimize_for)),
                                         &context_menu);
        context_menu.insertAction(shader_menu->menuAction(), texture_pack);
        connect(texture_pack, &QAction::triggered, this,
                [this, program_id, name] { FrameTexturePack::Run(this, program_id, name); });
#ifndef AZAHARVR_PC // AzaharVR: never on a PC: the PNG pack is the one it can show
        // AzaharFrame ui3: optimized, the original can go (its own guard decides when)
        if (!FrameTexturePack::RemovableOriginal(program_id).empty()) {
            auto* remove = new QAction(tr("Remove Original Texture Pack..."), &context_menu);
            context_menu.insertAction(shader_menu->menuAction(), remove);
            connect(remove, &QAction::triggered, this, [this, program_id] {
                u64 running = 0;
                Core::System& system = Core::System::GetInstance();
                if (system.IsPoweredOn()) {
                    system.GetAppLoader().ReadProgramId(running);
                }
                FrameTexturePack::RemoveOriginal(this, program_id, running == program_id);
            });
        }
#endif
    }
    // AzaharFrame texparts: the pack's parts (the Emulation menu has it for the running game);
    // texlayers: the game's packs too, on or off
    if (is_application && FrameTexturePack::HasAnyPack(program_id)) {
        auto* customize = new QAction(tr("Customize Texture Pack..."), &context_menu);
        context_menu.insertAction(shader_menu->menuAction(), customize);
        connect(customize, &QAction::triggered, this, [this, program_id] {
            u64 running = 0;
            Core::System& system = Core::System::GetInstance();
            if (system.IsPoweredOn()) {
                system.GetAppLoader().ReadProgramId(running);
            }
            FrameTexturePartsDialog::Open(this, program_id, running == program_id);
        });
    }
#endif

#ifdef ENABLE_OPENGL
    delete_opengl_disk_shader_cache->setEnabled(opengl_cache_exists);
#endif

#ifdef ENABLE_VULKAN
    delete_vulkan_disk_shader_cache->setEnabled(vulkan_cache_exists);
#endif

    uninstall_all->setEnabled(is_installed || has_update || has_dlc);
    uninstall_game->setEnabled(is_installed);
    uninstall_update->setEnabled(has_update);
    uninstall_dlc->setEnabled(has_dlc);

    connect(favorite, &QAction::triggered, [this, program_id]() { ToggleFavorite(program_id); });
    connect(open_save_location, &QAction::triggered, this, [this, program_id] {
        emit OpenFolderRequested(program_id, GameListOpenTarget::SAVE_DATA);
    });
    connect(open_extdata_location, &QAction::triggered, this, [this, extdata_id] {
        emit OpenFolderRequested(extdata_id, GameListOpenTarget::EXT_DATA);
    });
    if (cartridge_insert) {
        connect(cartridge_insert, &QAction::triggered, this, [this, path, is_inserted] {
            if (is_inserted) {
                UISettings::values.inserted_cartridge.SetValue("");
            } else {
                UISettings::values.inserted_cartridge.SetValue(path.toStdString());
            }
            tree_view->viewport()->update();
        });
    }
    connect(open_application_location, &QAction::triggered, this, [this, program_id] {
        emit OpenFolderRequested(program_id, GameListOpenTarget::APPLICATION);
    });
    connect(open_update_location, &QAction::triggered, this, [this, program_id] {
        emit OpenFolderRequested(program_id, GameListOpenTarget::UPDATE_DATA);
    });
    connect(open_texture_dump_location, &QAction::triggered, this, [this, program_id] {
        if (FileUtil::CreateFullPath(fmt::format("{}textures/{:016X}/",
                                                 FileUtil::GetUserPath(FileUtil::UserPath::DumpDir),
                                                 program_id))) {
            emit OpenFolderRequested(program_id, GameListOpenTarget::TEXTURE_DUMP);
        }
    });
    connect(open_texture_load_location, &QAction::triggered, this, [this, program_id] {
        if (FileUtil::CreateFullPath(fmt::format("{}textures/{:016X}/",
                                                 FileUtil::GetUserPath(FileUtil::UserPath::LoadDir),
                                                 program_id))) {
            emit OpenFolderRequested(program_id, GameListOpenTarget::TEXTURE_LOAD);
        }
    });
    connect(open_mods_location, &QAction::triggered, this, [this, program_id] {
        if (FileUtil::CreateFullPath(fmt::format("{}mods/{:016X}/",
                                                 FileUtil::GetUserPath(FileUtil::UserPath::LoadDir),
                                                 program_id))) {
            emit OpenFolderRequested(program_id, GameListOpenTarget::MODS);
        }
    });
    connect(open_dlc_location, &QAction::triggered, this, [this, program_id] {
        const u64 trimmed_id = program_id & 0xFFFFFFF;
        const std::string dlc_path =
            fmt::format("{}Nintendo 3DS/00000000000000000000000000000000/"
                        "00000000000000000000000000000000/title/0004008c/{:08x}/content/",
                        FileUtil::GetUserPath(FileUtil::UserPath::SDMCDir), trimmed_id);
        fmt::print("DLC path {}\n", dlc_path);
        if (FileUtil::CreateFullPath(dlc_path)) {
            emit OpenFolderRequested(trimmed_id, GameListOpenTarget::DLC_DATA);
        }
    });
    connect(dump_romfs, &QAction::triggered, this,
            [this, path, program_id] { emit DumpRomFSRequested(path, program_id); });
    connect(remove_play_time_data, &QAction::triggered,
            [this, program_id]() { emit RemovePlayTimeRequested(program_id); });
#ifdef ENABLE_DEVELOPER_OPTIONS
    connect(stress_test_launch, &QAction::triggered,
            [this, path]() { emit StartingLaunchStressTest(path); });
#endif
    connect(properties, &QAction::triggered, this,
            [this, path]() { emit OpenPerGameGeneralRequested(path); });
    connect(open_shader_cache_location, &QAction::triggered, this, [this, program_id] {
        if (FileUtil::CreateFullPath(FileUtil::GetUserPath(FileUtil::UserPath::ShaderDir))) {
            emit OpenFolderRequested(program_id, GameListOpenTarget::SHADER_CACHE);
        }
    });
#ifdef ENABLE_OPENGL
    connect(delete_opengl_disk_shader_cache, &QAction::triggered, this, [program_id] {
        ForEachOpenGLCacheFile(program_id, [](QFile& file) { file.remove(); });
    });
#endif
#ifdef ENABLE_VULKAN
    connect(delete_vulkan_disk_shader_cache, &QAction::triggered, this, [program_id] {
        ForEachVulkanCacheFile(program_id, [](QFile& file) { file.remove(); });
    });
#endif
    connect(uninstall_all, &QAction::triggered, this, [=, this] {
        QMessageBox::StandardButton answer = QMessageBox::question(
            this, QStringLiteral("Azahar"),
            tr("Are you sure you want to completely uninstall '%1'?\n\nThis will "
               "delete the application if installed, as well as any installed updates or DLC.")
                .arg(name),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer == QMessageBox::Yes) {
            std::vector<std::tuple<Service::FS::MediaType, u64, QString>> titles;
            if (is_installed) {
                titles.emplace_back(media_type, program_id, name);
            }
            if (has_update) {
                titles.emplace_back(Service::FS::MediaType::SDMC, update_program_id,
                                    tr("%1 (Update)").arg(name));
            }
            if (has_dlc) {
                titles.emplace_back(Service::FS::MediaType::SDMC, dlc_program_id,
                                    tr("%1 (DLC)").arg(name));
            }
            main_window->UninstallTitles(titles);
        }
    });
    connect(uninstall_game, &QAction::triggered, this, [this, name, media_type, program_id] {
        QMessageBox::StandardButton answer =
            QMessageBox::question(this, QStringLiteral("Azahar"),
                                  tr("Are you sure you want to uninstall '%1'?").arg(name),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer == QMessageBox::Yes) {
            std::vector<std::tuple<Service::FS::MediaType, u64, QString>> titles;
            titles.emplace_back(media_type, program_id, name);
            main_window->UninstallTitles(titles);
        }
    });
    connect(uninstall_update, &QAction::triggered, this, [this, name, update_program_id] {
        QMessageBox::StandardButton answer = QMessageBox::question(
            this, QStringLiteral("Azahar"),
            tr("Are you sure you want to uninstall the update for '%1'?").arg(name),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer == QMessageBox::Yes) {
            std::vector<std::tuple<Service::FS::MediaType, u64, QString>> titles;
            titles.emplace_back(Service::FS::MediaType::SDMC, update_program_id,
                                tr("%1 (Update)").arg(name));
            main_window->UninstallTitles(titles);
        }
    });
    connect(uninstall_dlc, &QAction::triggered, this, [this, name, dlc_program_id] {
        QMessageBox::StandardButton answer = QMessageBox::question(
            this, QStringLiteral("Azahar"),
            tr("Are you sure you want to uninstall all DLC for '%1'?").arg(name),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer == QMessageBox::Yes) {
            std::vector<std::tuple<Service::FS::MediaType, u64, QString>> titles;
            titles.emplace_back(Service::FS::MediaType::SDMC, dlc_program_id,
                                tr("%1 (DLC)").arg(name));
            main_window->UninstallTitles(titles);
        }
    });
    // TODO: Implement shortcut creation for macOS
#if !defined(__APPLE__)
    connect(create_desktop_shortcut, &QAction::triggered, [this, program_id, path]() {
        emit CreateShortcut(program_id, path.toStdString(), GameListShortcutTarget::Desktop);
    });
    connect(create_applications_menu_shortcut, &QAction::triggered, [this, program_id, path]() {
        emit CreateShortcut(program_id, path.toStdString(), GameListShortcutTarget::Applications);
    });
#endif
}

void GameList::AddCustomDirPopup(QMenu& context_menu, QModelIndex selected) {
    UISettings::GameDir& game_dir =
        UISettings::values.game_dirs[selected.data(GameListDir::GameDirRole).toInt()];

    QAction* deep_scan = context_menu.addAction(tr("Scan Subfolders"));
    QAction* delete_dir = context_menu.addAction(tr("Remove Application Directory"));

    deep_scan->setCheckable(true);
    deep_scan->setChecked(game_dir.deep_scan);

    connect(deep_scan, &QAction::triggered, this, [this, &game_dir] {
        game_dir.deep_scan = !game_dir.deep_scan;
        PopulateAsync(UISettings::values.game_dirs);
        emit GameDirsChanged(); // AzaharFrame
    });
    connect(delete_dir, &QAction::triggered, this, [this, &game_dir, selected] {
        UISettings::values.game_dirs.removeOne(game_dir);
        item_model->invisibleRootItem()->removeRow(selected.row());
        emit GameDirsChanged(); // AzaharFrame
    });
}

void GameList::AddPermDirPopup(QMenu& context_menu, QModelIndex selected) {
    const int game_dir_index = selected.data(GameListDir::GameDirRole).toInt();

    QAction* move_up =
        context_menu.addAction(tr("Move Up").prepend(QString::fromWCharArray(L"\u25b2 ")));
    QAction* move_down =
        context_menu.addAction(tr("Move Down").prepend(QString::fromWCharArray(L"\u25bc ")));
    QAction* open_directory_location = context_menu.addAction(tr("Open Directory Location"));

    const int row = selected.row();

    move_up->setEnabled(row > 1);
    move_down->setEnabled(row < item_model->rowCount() - 2);

    connect(move_up, &QAction::triggered, this, [this, selected, row, game_dir_index] {
        const int other_index = selected.sibling(row - 1, 0).data(GameListDir::GameDirRole).toInt();
        // swap the items in the settings
        std::swap(UISettings::values.game_dirs[game_dir_index],
                  UISettings::values.game_dirs[other_index]);
        // swap the indexes held by the QVariants
        GetModel()->setData(selected, QVariant(other_index), GameListDir::GameDirRole);
        GetModel()->setData(selected.sibling(row - 1, 0), QVariant(game_dir_index),
                            GameListDir::GameDirRole);
        // move the treeview items
        QList<QStandardItem*> item = item_model->takeRow(row);
        item_model->invisibleRootItem()->insertRow(row - 1, item);
        tree_view->setExpanded(selected, UISettings::values.game_dirs[game_dir_index].expanded);
    });

    connect(move_down, &QAction::triggered, this, [this, selected, row, game_dir_index] {
        const int other_index = selected.sibling(row + 1, 0).data(GameListDir::GameDirRole).toInt();
        // swap the items in the settings
        std::swap(UISettings::values.game_dirs[game_dir_index],
                  UISettings::values.game_dirs[other_index]);
        // swap the indexes held by the QVariants
        GetModel()->setData(selected, QVariant(other_index), GameListDir::GameDirRole);
        GetModel()->setData(selected.sibling(row + 1, 0), QVariant(game_dir_index),
                            GameListDir::GameDirRole);
        // move the treeview items
        const QList<QStandardItem*> item = item_model->takeRow(row);
        item_model->invisibleRootItem()->insertRow(row + 1, item);
        tree_view->setExpanded(selected, UISettings::values.game_dirs[game_dir_index].expanded);
    });

    connect(open_directory_location, &QAction::triggered, this, [this, game_dir_index] {
        emit OpenDirectory(UISettings::values.game_dirs[game_dir_index].path);
    });
}

void GameList::AddFavoritesPopup(QMenu& context_menu) {
    QAction* clear = context_menu.addAction(tr("Clear"));

    connect(clear, &QAction::triggered, [this] {
        for (const auto id : UISettings::values.favorited_ids) {
            RemoveFavorite(id);
        }
        UISettings::values.favorited_ids.clear();
        tree_view->setRowHidden(0, item_model->invisibleRootItem()->index(), true);
    });
}

void GameList::LoadCompatibilityList() {
    QFile compat_list{QStringLiteral(":compatibility_list/compatibility_list.json")};

    if (!compat_list.open(QFile::ReadOnly | QFile::Text)) {
        LOG_ERROR(Frontend, "Unable to open application compatibility list");
        return;
    }

    if (compat_list.size() == 0) {
        LOG_WARNING(Frontend, "Application compatibility list is empty");
        return;
    }

    const QByteArray content = compat_list.readAll();
    if (content.isEmpty()) {
        LOG_ERROR(Frontend, "Unable to completely read application compatibility list");
        return;
    }

    const QJsonDocument json = QJsonDocument::fromJson(content);
    const QJsonArray arr = json.array();

    for (const QJsonValue& value : arr) {
        const QJsonObject game = value.toObject();
        const QString compatibility_key = QStringLiteral("compatibility");

        if (!game.contains(compatibility_key) || !game[compatibility_key].isDouble()) {
            continue;
        }

        const int compatibility = game[compatibility_key].toInt();
        const QString directory = game[QStringLiteral("directory")].toString();
        const QJsonArray ids = game[QStringLiteral("releases")].toArray();

        for (const QJsonValue& id_ref : ids) {
            const QJsonObject id_object = id_ref.toObject();
            const QString id = id_object[QStringLiteral("id")].toString();

            compatibility_list.emplace(id.toUpper().toStdString(),
                                       std::make_pair(QString::number(compatibility), directory));
        }
    }
}

void GameList::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        RetranslateUI();
    }

    QWidget::changeEvent(event);
}

void GameList::RetranslateUI() {
    item_model->setHeaderData(COLUMN_NAME, Qt::Horizontal, tr("Name"));
    item_model->setHeaderData(COLUMN_COMPATIBILITY, Qt::Horizontal, tr("Compatibility"));
    item_model->setHeaderData(COLUMN_REGION, Qt::Horizontal, tr("Region"));
    item_model->setHeaderData(COLUMN_FILE_TYPE, Qt::Horizontal, tr("File type"));
    item_model->setHeaderData(COLUMN_SIZE, Qt::Horizontal, tr("Size"));
    item_model->setHeaderData(COLUMN_PLAY_TIME, Qt::Horizontal, tr("Play time"));
#ifdef ENABLE_ALT_CORES
    item_model->setHeaderData(COLUMN_SYSTEM, Qt::Horizontal, tr("System"));
    if (chips.size() == 5) {
        const QString labels[5] = {tr("All"), tr("3DS"), tr("DS"), tr("Game Boy Advance"),
                                   tr("Game Boy / Color")};
        for (int i = 0; i < 5; ++i) {
            chips[i]->setText(labels[i]);
            chips[i]->setAccessibleName(labels[i]);
        }
    }
#endif
}

void GameListSearchField::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        RetranslateUI();
    }

    QWidget::changeEvent(event);
}

void GameListSearchField::RetranslateUI() {
    label_filter->setText(tr("Filter:"));
    edit_filter->setPlaceholderText(tr("Enter pattern to filter"));
}

QStandardItemModel* GameList::GetModel() const {
    return item_model;
}

void GameList::PopulateAsync(QVector<UISettings::GameDir>& game_dirs) {
    tree_view->setEnabled(false);

    // Update the columns in case UISettings has changed
    UpdateColumnVisibility();

    // Stop the old worker first. Entries it already queued still arrive after Cancel() (a queued
    // call is not dropped by disconnecting), so each worker's signals carry its generation and the
    // ones of a replaced worker are dropped below, before they touch the rows deleted here.
    emit ShouldCancelWorker();
    const u32 generation = ++populate_generation;
    LOG_INFO(Frontend, "game list: scanning the folders (scan {})", generation); // AzaharVR

    // Delete any rows that might already exist if we're repopulating
    item_model->removeRows(0, item_model->rowCount());
    search_field->clear();

    GameListWorker* worker = new GameListWorker(game_dirs, compatibility_list, play_time_manager);

    connect(
        worker, &GameListWorker::EntryReady, this,
        [this, generation](QList<QStandardItem*> entry_items, GameListDir* parent) {
            if (generation != populate_generation) {
                qDeleteAll(entry_items); // never reached the model, nothing else owns them
                return;
            }
            AddEntry(entry_items, parent);
        },
        Qt::QueuedConnection);
    connect(
        worker, &GameListWorker::DirEntryReady, this,
        [this, generation](GameListDir* entry_items) {
            if (generation != populate_generation) {
                delete entry_items;
                return;
            }
            AddDirEntry(entry_items);
        },
        Qt::QueuedConnection);
    connect(
        worker, &GameListWorker::Finished, this,
        [this, generation](const QStringList& watch_list) {
            if (generation != populate_generation) {
                return;
            }
            DonePopulating(watch_list);
        },
        Qt::QueuedConnection);
    // Use DirectConnection here because worker->Cancel() is thread-safe and we want it to
    // cancel without delay.
    connect(this, &GameList::ShouldCancelWorker, worker, &GameListWorker::Cancel,
            Qt::DirectConnection);

    QThreadPool::globalInstance()->start(worker);
    current_worker = std::move(worker);
}

void GameList::SaveInterfaceLayout() {
    UISettings::values.gamelist_header_state = tree_view->header()->saveState();
}

void GameList::LoadInterfaceLayout() {
    auto* header = tree_view->header();

    if (header->restoreState(UISettings::values.gamelist_header_state)) {
        return;
    }

    // We are using the name column to display icons and titles
    // so make it as large as possible as default.
#ifdef AZAHARVR_PC // AzaharVR: the header is not laid out yet here (a fresh install got 120 px);
                   // at least the Frame's width, 448 px
    header->resizeSection(COLUMN_NAME, header->width() > 448 ? header->width() : 448);
#else
    header->resizeSection(COLUMN_NAME, header->width());
#endif
}

const QStringList GameList::supported_file_extensions = {
    QStringLiteral("3dsx"), QStringLiteral("elf"),  QStringLiteral("axf"),   QStringLiteral("cci"),
    QStringLiteral("cxi"),  QStringLiteral("app"),  QStringLiteral("z3dsx"), QStringLiteral("zcci"),
    QStringLiteral("zcxi"), QStringLiteral("bcci"), QStringLiteral("3ds"),
    QStringLiteral("bcxi"),
#ifdef ENABLE_ALT_CORES
    QStringLiteral("nds"),  QStringLiteral("dsi"),  QStringLiteral("gba"),   QStringLiteral("gb"),
    QStringLiteral("gbc"),  QStringLiteral("zip"),
#endif
};

void GameList::RefreshGameDirectory() {
    // Do not scan directories when the system is powered on, it will be
    // repopulated on shutdown anyways.
    if (Core::System::GetInstance().IsPoweredOn() || AltGameRunning()) {
        // AzaharFrame ctgp7b: not on every shutdown (a game that stops by itself, Close Game in
        // VR): kept for RefreshIfPending, which the shutdown calls
        refresh_pending = true;
        return;
    }

    const auto time_now = std::chrono::steady_clock::now();

    // Max of 1 refresh every 1 second.
    if (time_last_refresh + std::chrono::seconds(1) > time_now) {
        return;
    }

    time_last_refresh = time_now;

    if (!UISettings::values.game_dirs.isEmpty() && current_worker != nullptr) {
        LOG_INFO(Frontend, "Change detected in the applications directory. Reloading game list.");
        PopulateAsync(UISettings::values.game_dirs);
    }
}

bool GameList::RefreshIfPending(bool force) {
    if (force) {
        refresh_pending = true;
    }
    if (!refresh_pending || Core::System::GetInstance().IsPoweredOn() || AltGameRunning()) {
        return false; // a game runs: when it stops
    }
    refresh_pending = false;
    if (UISettings::values.game_dirs.isEmpty()) {
        return false;
    }
    LOG_INFO(Frontend, "game list: scanned again (a folder changed while a game ran)");
    time_last_refresh = std::chrono::steady_clock::now();
    PopulateAsync(UISettings::values.game_dirs);
    return true;
}

#ifdef ENABLE_ALT_CORES
namespace {
constexpr int kChipCount = 5;
} // Anonymous namespace

void GameList::BuildSystemChips() {
    chip_bar = new QWidget(this);
    chip_bar->setVisible(false);
    auto* row = new QHBoxLayout(chip_bar);
    row->setContentsMargins(8, 6, 8, 6);
    row->setSpacing(8);
    chip_bar->setStyleSheet(QStringLiteral(
        "QToolButton{ border: 1px solid palette(mid); border-radius: 14px; padding: 4px 14px;"
        " background: transparent; }"
        "QToolButton:hover{ background: palette(alternate-base); }"
        "QToolButton:checked{ background: palette(highlight); color: palette(highlighted-text);"
        " border-color: palette(highlight); }"
        "QToolButton:focus{ border-color: palette(text); }"
        "QToolButton:checked:focus{ border-color: palette(highlighted-text); }"));
    for (int i = 0; i < kChipCount; ++i) {
        auto* chip = new QToolButton(chip_bar);
        chip->setCheckable(true);
        chip->setAutoExclusive(true); // arrow keys move between chips, Space picks one
        chip->setFocusPolicy(Qt::TabFocus);
        chip->setMinimumHeight(28);
        chip->setCursor(Qt::PointingHandCursor);
        chips.append(chip);
        row->addWidget(chip);
        connect(chip, &QToolButton::toggled, this, [this, i](bool checked) {
            if (!checked) {
                return;
            }
            system_filter = static_cast<FrameCores::SystemFilter>(i);
            UISettings::values.game_list_system_filter.SetValue(i);
            ApplySystemFilter();
        });
    }
    row->addStretch();
    {
        const QSignalBlocker blocker(chips[0]); // the saved choice is kept: UpdateSystemChips
        chips[0]->setChecked(true);
    }
    layout->addWidget(chip_bar);
    RetranslateUI(); // the chips' labels
}

void GameList::UpdateSystemChips() {
    // how many games each chip would show
    int counts[kChipCount] = {};
    for (int i = 1; i < item_model->rowCount(); ++i) {
        const QStandardItem* folder = item_model->item(i, 0);
        for (int j = 0; j < folder->rowCount(); ++j) {
            const QStandardItem* child = folder->child(j, 0);
            const auto system = static_cast<FrameCores::GameSystem>(
                child->data(GameListItemPath::SystemRole).toInt());
            ++counts[0];
            for (int f = 1; f < kChipCount; ++f) {
                counts[f] += FrameCores::FilterMatches(static_cast<FrameCores::SystemFilter>(f),
                                                       system)
                                 ? 1
                                 : 0;
            }
        }
    }
    has_alt_games = counts[0] > counts[1];
    for (int f = 0; f < kChipCount; ++f) {
        chips[f]->setVisible(f == 0 || counts[f] > 0);
    }

    // the saved choice, when something shows under it
    int chosen = UISettings::values.game_list_system_filter.GetValue();
    if (!has_alt_games || chosen < 0 || chosen >= kChipCount || counts[chosen] == 0) {
        chosen = 0;
    }
    system_filter = static_cast<FrameCores::SystemFilter>(chosen);
    chips[chosen]->blockSignals(true);
    chips[chosen]->setChecked(true);
    chips[chosen]->blockSignals(false);
    chip_bar->setVisible(has_alt_games);
    UpdateColumnVisibility();
    if (system_filter != FrameCores::SystemFilter::All) {
        ApplySystemFilter();
    }
}

void GameList::ApplySystemFilter() {
    OnTextChanged(search_field->Text());
}

bool GameList::PassesSystemFilter(const QStandardItem* item) const {
    if (system_filter == FrameCores::SystemFilter::All) {
        return true;
    }
    return FrameCores::FilterMatches(
        system_filter,
        static_cast<FrameCores::GameSystem>(item->data(GameListItemPath::SystemRole).toInt()));
}

void GameList::SetAltGameRunning(bool running) {
    alt_game_running = running;
}

void GameList::AltGameStopped(u64 program_id) {
    alt_game_running = false;
    // play time in the rows (the list's own copies and the Favorites copies)
    const qulonglong seconds = play_time_manager.GetPlayTime(program_id);
    for (int i = 0; i < item_model->rowCount(); ++i) {
        const QStandardItem* folder = item_model->item(i, 0);
        if (folder == nullptr) {
            continue;
        }
        for (int j = 0; j < folder->rowCount(); ++j) {
            if (folder->child(j, 0)->data(GameListItemPath::ProgramIdRole).toULongLong() ==
                program_id) {
                if (QStandardItem* cell = folder->child(j, COLUMN_PLAY_TIME)) {
                    // a Favorites copy is a plain item: both roles; the list's own item sets both
                    // from the second call
                    cell->setData(ReadableDuration(seconds), Qt::DisplayRole);
                    cell->setData(seconds, GameListItemPlayTime::PlayTimeRole);
                }
            }
        }
    }
    RefreshIfPending();
}
#endif

#ifdef ENABLE_ALT_CORES
std::vector<FrameXr::Menu::GameEntry> GameList::TabRows() const {
    std::vector<FrameXr::Menu::GameEntry> rows;
    for (int i = 1; i < item_model->rowCount(); ++i) { // row 0 is Favorites, copies of the others
        const QStandardItem* folder = item_model->item(i, 0);
        for (int j = 0; folder != nullptr && j < folder->rowCount(); ++j) {
            const QStandardItem* item = folder->child(j, 0);
            if (item == nullptr || item->type() != static_cast<int>(GameListItemType::Game)) {
                continue;
            }
            const auto text = [item](int role) { return item->data(role).toString().toStdString(); };
            FrameXr::Menu::GameEntry g;
            const QString path = item->data(GameListItemPath::FullPathRole).toString();
            g.path = path.toStdString();
            g.real_path = text(GameListItemPath::RealPathRole);
            g.title = text(GameListItemPath::TileTitleRole);
            if (g.title.empty()) {
                g.title = item->data(GameListItemPath::TitleRole).toString().simplified().toStdString();
            }
            g.file_name = QFileInfo(path).completeBaseName().toStdString();
            const QStandardItem* region = folder->child(j, COLUMN_REGION);
            if (region != nullptr && !region->text().contains(QRegularExpression(
                                         QStringLiteral("[\n,]")))) { // one region only
                g.region = region->text().toStdString();
            }
            g.key = item->data(GameListItemPath::ProgramIdRole).toULongLong();
            g.system = static_cast<Common::GameSystem>(
                item->data(GameListItemPath::SystemRole).toInt());
            g.two_screens = item->data(GameListItemPath::TwoScreensRole).toBool();
            g.pokedaisy = item->data(GameListItemPath::PokeDaisyRole).toBool();
            g.icon = item->data(GameListItemPath::TileIconRole).value<GameListItemPath::TileIcon>();
            rows.push_back(std::move(g));
        }
    }
    return rows;
}
#endif

void GameList::ToggleFavorite(u64 program_id) {
    if (!UISettings::values.favorited_ids.contains(program_id)) {
        tree_view->setRowHidden(0, item_model->invisibleRootItem()->index(),
                                !search_field->IsEmpty());
        UISettings::values.favorited_ids.append(program_id);
        AddFavorite(program_id);
        item_model->sort(tree_view->header()->sortIndicatorSection(),
                         tree_view->header()->sortIndicatorOrder());
#ifdef ENABLE_ALT_CORES
        if (system_filter != FrameCores::SystemFilter::All) {
            ApplySystemFilter();
        }
#endif
    } else {
        UISettings::values.favorited_ids.removeOne(program_id);
        RemoveFavorite(program_id);
        if (UISettings::values.favorited_ids.size() == 0) {
            tree_view->setRowHidden(0, item_model->invisibleRootItem()->index(), true);
        }
    }
}

void GameList::AddFavorite(u64 program_id) {
    auto* favorites_row = item_model->item(0);

    for (int i = 1; i < item_model->rowCount() - 1; i++) {
        const auto* folder = item_model->item(i);
        for (int j = 0; j < folder->rowCount(); j++) {
            if (folder->child(j)->data(GameListItemPath::ProgramIdRole).toULongLong() ==
                program_id) {
                QList<QStandardItem*> list;
                for (int k = 0; k < COLUMN_COUNT; k++) {
                    list.append(folder->child(j, k)->clone());
                }
                list[0]->setData(folder->child(j)->data(GameListItem::SortRole),
                                 GameListItem::SortRole);
                list[0]->setText(folder->child(j)->data(Qt::DisplayRole).toString());

                favorites_row->appendRow(list);
                return;
            }
        }
    }
}

void GameList::RemoveFavorite(u64 program_id) {
    auto* favorites_row = item_model->item(0);

    for (int i = 0; i < favorites_row->rowCount(); i++) {
        const auto* game = favorites_row->child(i);
        if (game->data(GameListItemPath::ProgramIdRole).toULongLong() == program_id) {
            favorites_row->removeRow(i);
            return;
        }
    }
}

QString GameList::FindGameByProgramID(u64 program_id, int role) {
    return FindGameByProgramID(item_model->invisibleRootItem(), program_id, role);
}

QString GameList::FindGameByProgramID(QStandardItem* current_item, u64 program_id, int role) {
    if (current_item->type() == static_cast<int>(GameListItemType::Game) &&
        current_item->data(GameListItemPath::ProgramIdRole).toULongLong() == program_id) {
        return current_item->data(role).toString();
    } else if (current_item->hasChildren()) {
        for (int child_id = 0; child_id < current_item->rowCount(); child_id++) {
            QString path = FindGameByProgramID(current_item->child(child_id, 0), program_id, role);
            if (!path.isEmpty())
                return path;
        }
    }
    return QString();
}

GameListPlaceholder::GameListPlaceholder(GMainWindow* parent) : QWidget{parent} {
    connect(parent, &GMainWindow::UpdateThemedIcons, this,
            &GameListPlaceholder::onUpdateThemedIcons);

    layout = new QVBoxLayout;
    image = new QLabel;
    text = new QLabel;
    layout->setAlignment(Qt::AlignCenter);
    image->setPixmap(QIcon::fromTheme(QStringLiteral("plus_folder")).pixmap(200));

    text->setText(tr("Double-click to add a new folder to the application list"));
    QFont font = text->font();
    font.setPointSize(20);
    text->setFont(font);
    text->setAlignment(Qt::AlignHCenter);
    image->setAlignment(Qt::AlignHCenter);

    layout->addWidget(image);
    layout->addWidget(text);
    setLayout(layout);
}

GameListPlaceholder::~GameListPlaceholder() = default;

void GameListPlaceholder::onUpdateThemedIcons() {
    image->setPixmap(QIcon::fromTheme(QStringLiteral("plus_folder")).pixmap(200));
}

void GameListPlaceholder::mouseDoubleClickEvent([[maybe_unused]] QMouseEvent* event) {
    emit GameListPlaceholder::AddDirectory();
}
