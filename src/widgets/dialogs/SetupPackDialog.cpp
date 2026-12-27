// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/SetupPackDialog.hpp"

#include "Application.hpp"
#include "singletons/Paths.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"
#include "util/SetupPack.hpp"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace chatterino {
namespace {

using namespace Qt::StringLiterals;

QString profileDirectory()
{
    return getApp()->getPaths().miscDirectory;
}

QLabel *plainLabel(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

QString visibleIssues(const QStringList &issues)
{
    constexpr qsizetype MAX_VISIBLE = 4;
    auto visible = issues.mid(0, MAX_VISIBLE);
    if (issues.size() > MAX_VISIBLE)
    {
        visible.append(
            u"%1 more unavailable items."_s.arg(issues.size() - MAX_VISIBLE));
    }
    return visible.join(u'\n');
}

class SetupPackDialog : public QDialog
{
public:
    explicit SetupPackDialog(QWidget *parent, bool openImport)
        : QDialog(parent)
    {
        this->setAttribute(Qt::WA_DeleteOnClose);
        this->setWindowTitle(u"Share a setup"_s);
        this->resize(760, 570);
        const auto *theme = getTheme();
        auto palette = theme->palette;
        palette.setColor(QPalette::Window, theme->window.background);
        palette.setColor(QPalette::WindowText, theme->window.text);
        palette.setColor(QPalette::Base, theme->messages.backgrounds.regular);
        palette.setColor(QPalette::Text, theme->messages.textColors.regular);
        this->setPalette(palette);

        auto *outer = new QVBoxLayout(this);
        auto *tabs = new QTabWidget(this);
        outer->addWidget(tabs, 1);

        auto *exportPage = new QWidget(tabs);
        tabs->addTab(exportPage, u"Export"_s);
        auto *exportLayout = new QVBoxLayout(exportPage);
        exportLayout->addWidget(plainLabel(
            u"Choose scenes, custom themes, and user commands for one portable file. Command templates and public channel names are included. Accounts, chat history, wallpaper files, and hotkeys stay in this profile."_s,
            exportPage));
        this->exportTree_ = this->makeItemTree(exportPage, false);
        exportLayout->addWidget(this->exportTree_, 2);
        this->exportDetails_ = makeDetails(exportPage);
        exportLayout->addWidget(this->exportDetails_, 1);
        this->exportStatus_ = plainLabel({}, exportPage);
        exportLayout->addWidget(this->exportStatus_);
        auto *exportActions = new QHBoxLayout;
        auto *refresh = new QPushButton(u"Refresh list"_s, exportPage);
        auto *selectAll = new QPushButton(u"Select all"_s, exportPage);
        this->save_ = new QPushButton(u"Save setup pack…"_s, exportPage);
        exportActions->addWidget(refresh);
        exportActions->addWidget(selectAll);
        exportActions->addStretch(1);
        exportActions->addWidget(this->save_);
        exportLayout->addLayout(exportActions);

        auto *importPage = new QWidget(tabs);
        tabs->addTab(importPage, u"Import"_s);
        auto *importLayout = new QVBoxLayout(importPage);
        auto *chooseFile = new QPushButton(u"Choose setup pack…"_s, importPage);
        importLayout->addWidget(chooseFile, 0, Qt::AlignLeft);
        importLayout->addWidget(plainLabel(
            u"Review the items and their destination names before applying. Name conflicts get a new name. Imported items are added to your profile for later use."_s,
            importPage));
        this->importTree_ = makeItemTree(importPage, true);
        importLayout->addWidget(this->importTree_, 2);
        this->importDetails_ = makeDetails(importPage);
        importLayout->addWidget(this->importDetails_, 1);
        this->importStatus_ =
            plainLabel(u"Pick a setup pack to preview it."_s, importPage);
        importLayout->addWidget(this->importStatus_);
        this->apply_ = new QPushButton(u"Apply selected items"_s, importPage);
        this->apply_->setEnabled(false);
        importLayout->addWidget(this->apply_, 0, Qt::AlignRight);
        if (openImport)
        {
            tabs->setCurrentWidget(importPage);
            chooseFile->setFocus();
        }

        auto *close = new QDialogButtonBox(QDialogButtonBox::Close, this);
        outer->addWidget(close);

        QObject::connect(close, &QDialogButtonBox::rejected, this,
                         &QDialog::reject);
        QObject::connect(refresh, &QPushButton::clicked, this, [this] {
            this->refreshExport();
        });
        QObject::connect(selectAll, &QPushButton::clicked, this, [this] {
            const QSignalBlocker blocked(this->exportTree_);
            for (int row = 0; row < this->exportTree_->topLevelItemCount();
                 ++row)
            {
                this->exportTree_->topLevelItem(row)->setCheckState(
                    0, Qt::Checked);
            }
            this->updateExport();
        });
        QObject::connect(this->exportTree_, &QTreeWidget::itemChanged, this,
                         [this] {
                             this->updateExport();
                         });
        QObject::connect(this->exportTree_, &QTreeWidget::currentItemChanged,
                         this, [this] {
                             this->updateExport();
                         });
        QObject::connect(this->save_, &QPushButton::clicked, this, [this] {
            this->exportSelected();
        });
        QObject::connect(chooseFile, &QPushButton::clicked, this, [this] {
            this->openPack();
        });
        QObject::connect(this->importTree_, &QTreeWidget::itemChanged, this,
                         [this] {
                             this->refreshPreview();
                         });
        QObject::connect(this->importTree_, &QTreeWidget::currentItemChanged,
                         this, [this] {
                             this->showImportDetails();
                         });
        QObject::connect(this->apply_, &QPushButton::clicked, this, [this] {
            this->applySelected();
        });
        this->refreshExport();
    }

private:
    static QPlainTextEdit *makeDetails(QWidget *parent)
    {
        auto *details = new QPlainTextEdit(parent);
        details->setReadOnly(true);
        details->setUndoRedoEnabled(false);
        details->setAccessibleName(u"Setup item details"_s);
        details->setPlaceholderText(
            u"Select an item to review its contents."_s);
        return details;
    }

    QTreeWidget *makeItemTree(QWidget *parent, bool import)
    {
        auto *tree = new QTreeWidget(parent);
        tree->setRootIsDecorated(false);
        tree->setUniformRowHeights(true);
        tree->setSelectionMode(QAbstractItemView::SingleSelection);
        tree->setAccessibleName(import ? u"Setup pack import preview"_s
                                       : u"Items to export"_s);
        tree->setHeaderLabels(
            import ? QStringList{u"Type"_s, u"In pack"_s, u"Destination name"_s}
                   : QStringList{u"Type"_s, u"Item"_s});
        tree->header()->setSectionResizeMode(QHeaderView::Interactive);
        tree->header()->resizeSection(0, 150);
        if (import)
            tree->header()->resizeSection(1, 250);
        tree->header()->setStretchLastSection(true);
        return tree;
    }

    static void fillTree(QTreeWidget &tree,
                         const std::vector<SetupPackItem> &items, bool checked)
    {
        const QSignalBlocker blocked(&tree);
        tree.clear();
        for (const auto &item : items)
        {
            auto *row = new QTreeWidgetItem(
                &tree, {setupPackKindLabel(item.kind), item.name});
            row->setCheckState(0, checked ? Qt::Checked : Qt::Unchecked);
            row->setToolTip(1, item.name.toHtmlEscaped());
        }
        if (tree.topLevelItemCount() > 0)
            tree.setCurrentItem(tree.topLevelItem(0));
    }

    static QString itemDetails(QTreeWidget &tree,
                               const std::vector<SetupPackItem> &items)
    {
        const auto index = tree.indexOfTopLevelItem(tree.currentItem());
        if (index < 0 || static_cast<size_t>(index) >= items.size())
            return {};
        const auto &item = items.at(index);
        return item.name + u"\n\n"_s + setupPackItemSummary(item);
    }

    std::vector<int> selectedImports() const
    {
        std::vector<int> indices;
        for (int row = 0; row < this->importTree_->topLevelItemCount(); ++row)
        {
            if (!this->imported_.at(row) &&
                this->importTree_->topLevelItem(row)->checkState(0) ==
                    Qt::Checked)
            {
                indices.push_back(row);
            }
        }
        return indices;
    }

    std::vector<SetupPackItem> selectedImportItems() const
    {
        std::vector<SetupPackItem> items;
        for (const auto index : this->selectedImports())
            items.push_back(this->incoming_.items.at(index));
        return items;
    }

    void refreshExport()
    {
        this->catalog_ = loadSetupPackCatalog(profileDirectory(), *getTheme());
        fillTree(*this->exportTree_, this->catalog_.items, false);
        auto status = visibleIssues(this->catalog_.issues);
        if (this->catalog_.items.empty() && status.isEmpty())
        {
            status =
                u"Save a scene or user command, or create a custom theme to start a pack."_s;
        }
        this->exportStatus_->setText(status);
        this->updateExport();
    }

    void updateExport()
    {
        this->exportDetails_->setPlainText(
            itemDetails(*this->exportTree_, this->catalog_.items));
        bool selected = false;
        for (int row = 0; row < this->exportTree_->topLevelItemCount(); ++row)
        {
            selected |= this->exportTree_->topLevelItem(row)->checkState(0) ==
                        Qt::Checked;
        }
        this->save_->setEnabled(selected);
    }

    void exportSelected()
    {
        std::vector<SetupPackItem> items;
        for (int row = 0; row < this->exportTree_->topLevelItemCount(); ++row)
        {
            if (this->exportTree_->topLevelItem(row)->checkState(0) ==
                Qt::Checked)
            {
                items.push_back(this->catalog_.items.at(row));
            }
        }
        auto path = QFileDialog::getSaveFileName(
            this, u"Save setup pack"_s, u"MuggyRino.muggysetup"_s,
            u"MuggyRino setup packs (*.muggysetup)"_s, nullptr,
            QFileDialog::DontConfirmOverwrite);
        if (path.isEmpty())
            return;
        if (!path.endsWith(u".muggysetup", Qt::CaseInsensitive))
            path += u".muggysetup"_s;
        const auto saved = writeSetupPack(path, items);
        this->exportStatus_->setText(
            saved ? u"Saved %1 items to %2."_s.arg(items.size())
                        .arg(QFileInfo(path).fileName())
                  : saved.error());
    }

    void openPack()
    {
        const auto path = QFileDialog::getOpenFileName(
            this, u"Preview setup pack"_s, {},
            u"MuggyRino setup packs (*.muggysetup)"_s);
        if (path.isEmpty())
            return;
        auto contents = readSetupPack(path);
        if (!contents)
        {
            this->incoming_ = {};
            this->imported_.clear();
            fillTree(*this->importTree_, {}, false);
            this->refreshPreview();
            this->importStatus_->setText(contents.error());
            return;
        }
        this->incoming_ = std::move(*contents);
        this->imported_.assign(this->incoming_.items.size(), false);
        this->importCatalog_ =
            loadSetupPackCatalog(profileDirectory(), *getTheme());
        fillTree(*this->importTree_, this->incoming_.items, true);
        this->refreshPreview();
        auto status = u"Previewing %1 usable items from %2."_s
                          .arg(this->incoming_.items.size())
                          .arg(QFileInfo(path).fileName());
        if (!this->incoming_.issues.isEmpty())
            status += u"\n"_s + visibleIssues(this->incoming_.issues);
        this->importStatus_->setText(status);
    }

    void showImportDetails()
    {
        auto details = itemDetails(*this->importTree_, this->incoming_.items);
        if (auto *row = this->importTree_->currentItem();
            row && !row->data(2, Qt::UserRole).toString().isEmpty())
        {
            details += u"\n\n"_s + row->data(2, Qt::UserRole).toString();
        }
        this->importDetails_->setPlainText(details);
    }

    void refreshPreview()
    {
        const QSignalBlocker blocked(this->importTree_);
        const auto indices = this->selectedImports();
        this->destinations_ = planSetupPackImport(this->importCatalog_,
                                                  this->selectedImportItems());
        for (int row = 0; row < this->importTree_->topLevelItemCount(); ++row)
        {
            auto *item = this->importTree_->topLevelItem(row);
            item->setText(
                2, this->imported_.at(row) ? u"Added"_s : u"Not selected"_s);
            item->setToolTip(2, {});
            item->setData(2, Qt::UserRole, {});
        }
        bool ready = false;
        for (size_t index = 0; index < indices.size(); ++index)
        {
            auto *item = this->importTree_->topLevelItem(indices[index]);
            const auto &destination = this->destinations_[index];
            item->setText(2, destination.name.isEmpty() ? u"Unavailable"_s
                                                        : destination.name);
            const auto detail =
                destination.name.isEmpty()
                    ? destination.unavailableReason
                    : u"Will be added as %1."_s.arg(destination.name);
            item->setData(2, Qt::UserRole, detail);
            item->setToolTip(2, detail.toHtmlEscaped());
            ready |= !destination.name.isEmpty();
        }
        this->apply_->setEnabled(ready && getSettings()->isSaveEnabled());
        this->showImportDetails();
    }

    void applySelected()
    {
        if (!getSettings()->isSaveEnabled())
            return;
        const auto indices = this->selectedImports();
        const auto items = this->selectedImportItems();
        getTheme()->reloadAvailableThemes();
        const auto current =
            loadSetupPackCatalog(profileDirectory(), *getTheme());
        const auto plan = planSetupPackImport(current, items);
        this->importCatalog_ = current;
        if (plan != this->destinations_)
        {
            this->refreshPreview();
            this->importStatus_->setText(
                u"The destination changed. Review the updated preview before applying."_s);
            return;
        }
        int added = 0;
        QStringList issues;
        for (size_t index = 0; index < items.size(); ++index)
        {
            const auto &item = items[index];
            const auto &destination = plan[index];
            if (destination.name.isEmpty())
            {
                issues.append(
                    u"%1: %2"_s.arg(item.name, destination.unavailableReason));
                continue;
            }
            auto imported = importSetupPackItem(profileDirectory(), *getTheme(),
                                                item, destination.name);
            if (imported)
            {
                this->imported_[indices[index]] = true;
                auto *row = this->importTree_->topLevelItem(indices[index]);
                const QSignalBlocker block(this->importTree_);
                row->setCheckState(0, Qt::Unchecked);
                row->setFlags(row->flags() & ~Qt::ItemIsUserCheckable);
                ++added;
            }
            else
            {
                issues.append(u"%1: %2"_s.arg(item.name, imported.error()));
            }
        }
        auto status =
            u"Added %1 of %2 selected items."_s.arg(added).arg(items.size());
        if (!issues.isEmpty())
            status += u"\n"_s + visibleIssues(issues);
        this->importStatus_->setText(status);
        this->importCatalog_ =
            loadSetupPackCatalog(profileDirectory(), *getTheme());
        this->refreshPreview();
        this->refreshExport();
    }

    SetupPackCatalog catalog_;
    SetupPackCatalog importCatalog_;
    SetupPackContents incoming_;
    std::vector<bool> imported_;
    std::vector<SetupPackDestination> destinations_;
    QTreeWidget *exportTree_ = nullptr;
    QTreeWidget *importTree_ = nullptr;
    QPlainTextEdit *exportDetails_ = nullptr;
    QPlainTextEdit *importDetails_ = nullptr;
    QLabel *exportStatus_ = nullptr;
    QLabel *importStatus_ = nullptr;
    QPushButton *save_ = nullptr;
    QPushButton *apply_ = nullptr;
};

}  // namespace

void showSetupPack(QWidget *parent, bool openImport)
{
    auto *dialog = new SetupPackDialog(parent, openImport);
    dialog->show();
}

}  // namespace chatterino
