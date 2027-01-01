// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/AskMuggyDialog.hpp"

#include "Application.hpp"
#include "common/Channel.hpp"
#include "common/SecureCredentials.hpp"
#include "singletons/Paths.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"
#include "util/AskMuggyChatGPT.hpp"
#include "util/AskMuggyClient.hpp"
#include "util/AskMuggyMcp.hpp"
#include "util/Clipboard.hpp"
#include "widgets/dialogs/AskMuggyActions.hpp"
#include "widgets/dialogs/AskMuggyTheme.hpp"
#include "widgets/dialogs/WorkspaceScenesDialog.hpp"
#include "widgets/Notebook.hpp"
#include "widgets/splits/Split.hpp"
#include "widgets/splits/SplitContainer.hpp"
#include "widgets/Window.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHash>
#include <QInputDialog>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTextCursor>
#include <QVBoxLayout>

#include <array>
#include <functional>

namespace chatterino {
namespace {

using namespace Qt::StringLiterals;
using namespace askmuggy;

constexpr int MAX_HISTORY = 12;
constexpr qint64 MODEL_REFRESH_INTERVAL_MS = 15 * 60 * 1000;

struct ModelCatalog {
    QUrl endpoint;
    QStringList ids;
    QElapsedTimer lastAttempt;
};

QLabel *description(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

QString privateProfile()
{
    return QFileInfo(getApp()->getPaths().miscDirectory).canonicalFilePath();
}

class AskMuggyDialog : public QDialog
{
public:
    AskMuggyDialog(Window *window, Split *split)
        : QDialog(window)
        , window_(window)
        , split_(split)
        , profile_(privateProfile())
        , client_(this)
        , chatGpt_(this->profile_, this)
        , mcp_(this)
    {
        this->setAttribute(Qt::WA_DeleteOnClose);
        this->setWindowTitle(u"Ask Muggy"_s);
        this->setObjectName(u"askMuggyDialog"_s);
        auto palette = getTheme()->palette;
        palette.setColor(QPalette::Window, getTheme()->window.background);
        palette.setColor(QPalette::WindowText, getTheme()->window.text);
        this->setPalette(palette);

        auto *layout = new QVBoxLayout(this);
        this->tabs_ = new QTabWidget(this);
        this->tabs_->addTab(this->askPage(), u"Ask"_s);
        auto *models = this->modelsPage();
        this->tabs_->addTab(models, u"Models"_s);
        this->tabs_->addTab(this->recipesPage(), u"Recipes"_s);
        this->tabs_->addTab(this->connectPage(), u"Connect"_s);
        layout->addWidget(this->tabs_, 1);
        this->status_ = description(
            u"Try an offline preview or set up a model to start."_s, this);
        this->status_->setObjectName(u"askMuggyStatus"_s);
        layout->addWidget(this->status_);

        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        layout->addWidget(buttons);
        this->loadConnection();
        this->loadRecipes();
        this->refreshControls();
        connect(this->tabs_, &QTabWidget::currentChanged, this,
                [this, models](int index) {
                    if (this->tabs_->widget(index) == models)
                    {
                        this->listModels(false);
                    }
                });
        this->resize(620, 650);
    }

    ~AskMuggyDialog() override
    {
        ++this->generation_;
    }

    void openRecipe(const Recipe &recipe)
    {
        this->rows_.clear();
        this->showPlan(recipe.plan, u"Recipe · %1"_s.arg(recipe.name));
    }

private:
    static QScrollArea *scrollPage(QWidget *content)
    {
        auto *scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidget(content);
        return scroll;
    }

    QWidget *askPage()
    {
        auto *page = new QWidget;
        auto *layout = new QVBoxLayout(page);
        const auto room = roomId(this->split_);
        layout->addWidget(description(
            room.isEmpty()
                ? u"Ask for a workspace, dashboard, or coding brief."_s
                : u"Selected chat · %1"_s.arg(room),
            page));

        this->prompt_ = new QPlainTextEdit(page);
        this->prompt_->setAccessibleName(u"Request for Ask Muggy"_s);
        this->prompt_->setPlaceholderText(
            u"Make this chat easier to read, or build a workspace for my channels…"_s);
        this->prompt_->setMinimumHeight(78);
        this->prompt_->setMaximumHeight(120);
        layout->addWidget(this->prompt_);

        this->scope_ = new QComboBox(page);
        this->scope_->setSizeAdjustPolicy(
            QComboBox::AdjustToMinimumContentsLengthWithIcon);
        this->scope_->setMinimumContentsLength(14);
        this->scope_->setAccessibleName(u"Chat shared with the model"_s);
        this->scope_->addItems({u"Prompt only"_s,
                                u"Current split · recent public chat"_s,
                                u"Open splits · recent public chat"_s,
                                u"Current split · since reading bookmark"_s});
        layout->addWidget(this->scope_);
        layout->addWidget(description(
            u"Live chat is optional. Review what will be shared after MuggyRino hides recognizable credentials."_s,
            page));

        auto *askButtons = new QDialogButtonBox(page);
        this->ask_ =
            askButtons->addButton(u"Ask"_s, QDialogButtonBox::ActionRole);
        auto *sample = askButtons->addButton(u"Try offline"_s,
                                             QDialogButtonBox::ActionRole);
        this->cancel_ = askButtons->addButton(u"Cancel request"_s,
                                              QDialogButtonBox::ActionRole);
        layout->addWidget(askButtons);
        connect(this->ask_, &QPushButton::clicked, this, &AskMuggyDialog::ask);
        connect(sample, &QPushButton::clicked, this,
                &AskMuggyDialog::showSample);
        connect(this->cancel_, &QPushButton::clicked, this,
                &AskMuggyDialog::cancel);

        this->preview_ = new QPlainTextEdit(page);
        this->preview_->setReadOnly(true);
        this->preview_->setMinimumHeight(150);
        this->preview_->setAccessibleName(u"Plan and reply preview"_s);
        this->preview_->setObjectName(u"askMuggyPreview"_s);
        this->preview_->setPlaceholderText(
            u"Review the reply and suggested changes here."_s);
        layout->addWidget(this->preview_, 1);

        this->references_ = new QComboBox(page);
        this->references_->setSizeAdjustPolicy(
            QComboBox::AdjustToMinimumContentsLengthWithIcon);
        this->references_->setMinimumContentsLength(14);
        this->references_->setAccessibleName(
            u"Jump to a message from the recap"_s);
        this->references_->hide();
        layout->addWidget(this->references_);
        connect(
            this->references_, QOverload<int>::of(&QComboBox::activated), this,
            [this](int index) {
                if (index > 0 && index <= this->rows_.size())
                {
                    const bool jumped = jumpToRow(this->rows_.at(index - 1));
                    this->setStatus(
                        jumped
                            ? u"Opened the original chat row."_s
                            : u"That row has left the current scrollback. Try Local chat history."_s);
                }
            });

        auto *planButtons = new QDialogButtonBox(page);
        this->apply_ =
            planButtons->addButton(u"Apply"_s, QDialogButtonBox::AcceptRole);
        this->apply_->setObjectName(u"askMuggyApply"_s);
        this->undo_ = planButtons->addButton(u"Undo last"_s,
                                             QDialogButtonBox::ActionRole);
        this->undo_->setObjectName(u"askMuggyUndo"_s);
        this->clear_ = planButtons->addButton(u"Clear preview"_s,
                                              QDialogButtonBox::ActionRole);
        for (auto *button : {this->apply_, this->undo_, this->clear_})
        {
            button->setAutoDefault(false);
        }
        layout->addWidget(planButtons);
        connect(this->apply_, &QPushButton::clicked, this,
                &AskMuggyDialog::applyPlan);
        connect(this->undo_, &QPushButton::clicked, this,
                &AskMuggyDialog::undoPlan);
        connect(this->clear_, &QPushButton::clicked, this, [this] {
            this->pending_.reset();
            this->rows_.clear();
            this->preview_->clear();
            this->references_->hide();
            this->setStatus(u"Preview cleared."_s);
            this->refreshControls();
        });
        return scrollPage(page);
    }

    QWidget *modelsPage()
    {
        auto *page = new QWidget;
        auto *layout = new QVBoxLayout(page);
        layout->addWidget(description(
            u"Choose a provider, model ID, and optional key. The app stores keys in the system credential store. Loopback-compatible models can work without a key."_s,
            page));

        auto *form = new QFormLayout;
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        this->provider_ = new QComboBox(page);
        for (const auto provider : PROVIDERS)
        {
            this->provider_->addItem(providerName(provider),
                                     static_cast<int>(provider));
        }
        this->endpoint_ = new QLineEdit(page);
        this->endpoint_->setObjectName(u"askMuggyEndpoint"_s);
        this->endpoint_->setMaxLength(512);
        this->endpoint_->setPlaceholderText(u"http://127.0.0.1:11434/v1"_s);
        this->model_ = new QComboBox(page);
        this->model_->setObjectName(u"askMuggyModel"_s);
        this->model_->setEditable(true);
        this->model_->setInsertPolicy(QComboBox::NoInsert);
        this->model_->setSizeAdjustPolicy(
            QComboBox::AdjustToMinimumContentsLengthWithIcon);
        this->model_->setMinimumContentsLength(18);
        this->model_->completer()->setCompletionMode(
            QCompleter::PopupCompletion);
        this->model_->completer()->setCaseSensitivity(Qt::CaseInsensitive);
        this->model_->completer()->setFilterMode(Qt::MatchContains);
        this->model_->lineEdit()->setMaxLength(144);
        this->model_->lineEdit()->setPlaceholderText(
            u"Enter a model ID or list models"_s);
        this->key_ = new QLineEdit(page);
        this->key_->setObjectName(u"askMuggyKey"_s);
        this->key_->setMaxLength(2048);
        this->key_->setEchoMode(QLineEdit::Password);
        this->key_->setPlaceholderText(u"Enter a key to use or save"_s);
        form->addRow(u"Provider"_s, this->provider_);
        form->addRow(u"Endpoint"_s, this->endpoint_);
        form->addRow(u"Model"_s, this->model_);
        form->addRow(u"API key"_s, this->key_);
        layout->addLayout(form);

        this->freeModelsOnly_ = new QCheckBox(u"Free models only"_s, page);
        layout->addWidget(this->freeModelsOnly_);
        this->openRouterInfo_ = description(
            u"Use your own OpenRouter key. openrouter/free chooses an available free model for each request. Free quotas come from OpenRouter."_s,
            page);
        layout->addWidget(this->openRouterInfo_);
        this->autoRefreshModels_ =
            new QCheckBox(u"Refresh the list when opening Models"_s, page);
        this->autoRefreshModels_->setObjectName(u"askMuggyAutoRefresh"_s);
        layout->addWidget(this->autoRefreshModels_);

        auto *connection = new QDialogButtonBox(page);
        this->listModels_ = connection->addButton(u"List models"_s,
                                                  QDialogButtonBox::ActionRole);
        auto *save = connection->addButton(u"Save connection"_s,
                                           QDialogButtonBox::ActionRole);
        layout->addWidget(connection);
        auto *keys = new QDialogButtonBox(page);
        this->saveKey_ =
            keys->addButton(u"Save key"_s, QDialogButtonBox::ActionRole);
        this->forgetKey_ = keys->addButton(u"Forget saved key"_s,
                                           QDialogButtonBox::ActionRole);
        this->chatGptSignIn_ = keys->addButton(u"Continue with ChatGPT"_s,
                                               QDialogButtonBox::ActionRole);
        this->chatGptForget_ = keys->addButton(u"Forget ChatGPT account"_s,
                                               QDialogButtonBox::ActionRole);
        layout->addWidget(keys);
        layout->addWidget(description(
            u"Model requests run only when you ask. Cloud providers may charge for requests, even if you cancel after sending."_s,
            page));
        layout->addStretch();

        connect(this->provider_,
                QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this] {
                    this->loadModelFields(readConnection(
                        this->profile_, this->selectedProvider()));
                    this->refreshControls();
                    this->listModels(false);
                });
        connect(this->endpoint_, &QLineEdit::textEdited, this, [this] {
            this->key_->clear();
            this->displayModelCatalog();
        });
        connect(this->listModels_, &QPushButton::clicked, this,
                [this] { this->listModels(true); });
        connect(this->freeModelsOnly_, &QCheckBox::clicked, this, [this] {
            const auto count = this->displayModelCatalog();
            const auto current = this->connection();
            if (current.freeOnly && !current.model.isEmpty() &&
                !isOpenRouterFreeModel(current.model.trimmed()))
            {
                this->setStatus(
                    u"Choose openrouter/free or a model ending in :free before asking."_s);
            }
            else if (count > 0)
            {
                this->showModelCount(count, current.freeOnly);
            }
        });
        connect(this->autoRefreshModels_, &QCheckBox::clicked, this,
                [this] { this->listModels(false); });
        connect(save, &QPushButton::clicked, this, [this] {
            if (!getSettings()->isSaveEnabled())
            {
                this->setStatus(u"This profile is read-only."_s);
                return;
            }
            const auto saved =
                saveConnection(this->profile_, this->connection());
            this->setStatus(saved
                                ? u"Saved model connection for this profile."_s
                                : saved.error());
        });
        connect(this->saveKey_, &QPushButton::clicked, this, [this] {
            this->storeKey(false);
        });
        connect(this->forgetKey_, &QPushButton::clicked, this, [this] {
            this->storeKey(true);
        });
        connect(this->chatGptSignIn_, &QPushButton::clicked, this,
                &AskMuggyDialog::signInChatGpt);
        connect(this->chatGptForget_, &QPushButton::clicked, this, [this] {
            if (getSettings()->isSaveEnabled() &&
                QMessageBox::question(
                    this, u"Forget ChatGPT account"_s,
                    u"Remove the saved ChatGPT connection from this profile?"_s) ==
                    QMessageBox::Yes)
            {
                this->chatGpt_.forget([self = QPointer(this)](auto removed) {
                    if (self)
                    {
                        self->setStatus(
                            removed
                                ? u"Forgot the ChatGPT account for this profile."_s
                                : removed.error());
                        self->refreshControls();
                    }
                });
                this->refreshControls();
            }
        });
        return scrollPage(page);
    }

    QWidget *recipesPage()
    {
        auto *page = new QWidget;
        auto *layout = new QVBoxLayout(page);
        layout->addWidget(description(
            u"Keep a preview as a reusable recipe. Opening a recipe goes straight to local preview without asking a model."_s,
            page));
        this->recipes_ = new QListWidget(page);
        this->recipes_->setAccessibleName(u"Saved Ask Muggy recipes"_s);
        this->recipes_->setMinimumHeight(155);
        layout->addWidget(this->recipes_, 1);
        auto *row = new QDialogButtonBox(page);
        this->saveRecipe_ = row->addButton(u"Save preview as recipe…"_s,
                                           QDialogButtonBox::ActionRole);
        auto *load =
            row->addButton(u"Preview recipe"_s, QDialogButtonBox::ActionRole);
        auto *remove =
            row->addButton(u"Remove…"_s, QDialogButtonBox::ActionRole);
        row->setOrientation(Qt::Vertical);
        layout->addWidget(row);
        auto *extra = new QDialogButtonBox(page);
        auto *capture = extra->addButton(u"Capture current setup"_s,
                                         QDialogButtonBox::ActionRole);
        this->saveScene_ = extra->addButton(u"Save workspace scene…"_s,
                                            QDialogButtonBox::ActionRole);
        layout->addWidget(extra);
        auto *exchange = new QDialogButtonBox(page);
        this->exportRecipe_ = exchange->addButton(u"Export preview…"_s,
                                                  QDialogButtonBox::ActionRole);
        auto *import = exchange->addButton(u"Import recipe…"_s,
                                           QDialogButtonBox::ActionRole);
        layout->addWidget(exchange);
        connect(this->exportRecipe_, &QPushButton::clicked, this,
                &AskMuggyDialog::exportPreview);
        connect(import, &QPushButton::clicked, this,
                &AskMuggyDialog::importPreview);
        auto *image = new QPushButton(u"Create theme from image…"_s, page);
        layout->addWidget(image, 0, Qt::AlignLeft);
        connect(image, &QPushButton::clicked, this, [this] {
            showAskMuggyTheme(this);
        });

        connect(this->saveRecipe_, &QPushButton::clicked, this,
                &AskMuggyDialog::saveCurrentRecipe);
        const auto open = [this] {
            const auto index = this->recipes_->currentRow();
            if (index >= 0 && index < this->storedRecipes_.size() &&
                !this->working_)
            {
                this->rows_.clear();
                this->showPlan(this->storedRecipes_.at(index).plan,
                               u"Saved recipe preview"_s);
            }
        };
        connect(load, &QPushButton::clicked, this, open);
        connect(this->recipes_, &QListWidget::itemDoubleClicked, this, open);
        connect(remove, &QPushButton::clicked, this, [this] {
            const auto index = this->recipes_->currentRow();
            if (index >= 0 && index < this->storedRecipes_.size() &&
                getSettings()->isSaveEnabled())
            {
                const auto name = this->storedRecipes_.at(index).name;
                if (QMessageBox::question(this, u"Remove recipe"_s,
                                          u"Remove %1?"_s.arg(name)) ==
                    QMessageBox::Yes)
                {
                    const auto removed = removeRecipe(this->profile_, name);
                    this->loadRecipes();
                    this->setStatus(removed ? u"Removed recipe."_s
                                            : removed.error());
                }
            }
        });
        connect(capture, &QPushButton::clicked, this,
                &AskMuggyDialog::captureAppearance);
        connect(this->saveScene_, &QPushButton::clicked, this,
                &AskMuggyDialog::saveCurrentScene);
        return scrollPage(page);
    }

    QWidget *connectPage()
    {
        auto *page = new QWidget;
        auto *layout = new QVBoxLayout(page);
        layout->addWidget(description(
            u"Connect a local tool such as Cline or OpenCode. It can read the action guide and send a plan to preview here. Apply controls remain in MuggyRino."_s,
            page));
        this->connectionStatus_ =
            description(u"Local connection is off."_s, page);
        layout->addWidget(this->connectionStatus_);
        auto *buttons = new QDialogButtonBox(page);
        this->toggleMcp_ = buttons->addButton(u"Enable local connection"_s,
                                              QDialogButtonBox::ActionRole);
        this->copyCline_ = buttons->addButton(u"Copy Cline config"_s,
                                              QDialogButtonBox::ActionRole);
        this->copyOpenCode_ = buttons->addButton(u"Copy OpenCode config"_s,
                                                 QDialogButtonBox::ActionRole);
        buttons->setOrientation(Qt::Vertical);
        layout->addWidget(buttons);
        layout->addWidget(description(
            u"The connection closes with this dialog. Copy a fresh configuration after enabling a new session."_s,
            page));
        layout->addStretch();

        connect(this->toggleMcp_, &QPushButton::clicked, this,
                &AskMuggyDialog::toggleMcp);
        connect(this->copyCline_, &QPushButton::clicked, this, [this] {
            this->copyMcp(false);
        });
        connect(this->copyOpenCode_, &QPushButton::clicked, this, [this] {
            this->copyMcp(true);
        });
        return scrollPage(page);
    }

    Provider selectedProvider() const
    {
        return static_cast<Provider>(this->provider_->currentData().toInt());
    }

    Connection connection() const
    {
        const auto provider = this->selectedProvider();
        return {provider, this->model_->currentText(),
                QUrl(this->endpoint_->text().trimmed(), QUrl::StrictMode),
                this->autoRefreshModels_->isChecked(),
                provider == Provider::OpenRouter &&
                    this->freeModelsOnly_->isChecked()};
    }

    ExpectedStr<Connection> modelCatalogConnection() const
    {
        auto connection = this->connection();
        connection.model.clear();
        return validateConnection(std::move(connection), false);
    }

    void loadConnection()
    {
        const auto saved = readConnection(this->profile_);
        const QSignalBlocker blocked(this->provider_);
        this->provider_->setCurrentIndex(
            this->provider_->findData(static_cast<int>(saved.provider)));
        this->loadModelFields(saved);
    }

    void loadModelFields(const Connection &saved)
    {
        this->endpoint_->setText(saved.endpoint.toString());
        this->endpoint_->setReadOnly(saved.provider != Provider::Compatible);
        this->freeModelsOnly_->setChecked(saved.freeOnly);
        this->autoRefreshModels_->setChecked(saved.autoRefresh);
        this->key_->clear();
        this->model_->setEditText(saved.model);
        this->displayModelCatalog();
    }

    qsizetype displayModelCatalog()
    {
        const auto connection = this->modelCatalogConnection();
        QStringList models;
        if (connection)
        {
            const auto found =
                this->modelCatalogs_.constFind(connection->provider);
            if (found != this->modelCatalogs_.cend() &&
                found->endpoint == connection->endpoint)
            {
                models = found->ids;
                if (connection->freeOnly)
                {
                    models.removeIf([](const QString &model) {
                        return !isOpenRouterFreeModel(model);
                    });
                }
            }
        }

        const auto selected = this->model_->currentText();
        const QSignalBlocker blocked(this->model_);
        this->model_->clear();
        this->model_->addItems(models);
        this->model_->setCurrentIndex(-1);
        this->model_->setEditText(selected);
        return models.size();
    }

    void showModelCount(qsizetype count, bool freeOnly)
    {
        if (freeOnly && count == 0)
        {
            this->setStatus(
                u"No free models were listed. You can enter openrouter/free to let OpenRouter choose one."_s);
            return;
        }
        this->setStatus(
            (freeOnly ? u"Found %1 free model IDs. Type to search."_s
                      : u"Found %1 model IDs. Type to search."_s)
                .arg(count));
    }

    void loadRecipes()
    {
        this->recipes_->clear();
        this->storedRecipes_.clear();
        auto recipes = readRecipes(this->profile_);
        if (!recipes)
        {
            this->setStatus(recipes.error());
            return;
        }
        this->storedRecipes_ = std::move(*recipes);
        for (const auto &recipe : this->storedRecipes_)
        {
            this->recipes_->addItem(recipe.name);
        }
    }

    void setStatus(const QString &message)
    {
        this->status_->setText(message);
    }

    void refreshControls()
    {
        const bool hasPlan =
            this->pending_ && !this->pending_->actions.isEmpty();
        const bool canSave =
            getSettings()->isSaveEnabled() && !this->profile_.isEmpty();
        const bool hasScene =
            hasPlan && std::ranges::any_of(
                           this->pending_->actions, [](const Action &action) {
                               return action.kind == ActionKind::Workspace;
                           });
        this->ask_->setEnabled(!this->working_);
        this->cancel_->setVisible(this->working_);
        this->apply_->setEnabled(hasPlan && !this->working_ &&
                                 !this->appliedPreview_);
        this->undo_->setEnabled(!this->applied_.isEmpty() && !this->working_);
        this->clear_->setEnabled(this->pending_.has_value() && !this->working_);
        this->listModels_->setEnabled(!this->working_);
        const auto provider = this->selectedProvider();
        const bool chatGpt = provider == Provider::ChatGPT;
        this->freeModelsOnly_->setVisible(provider == Provider::OpenRouter);
        this->freeModelsOnly_->setEnabled(!this->working_);
        this->openRouterInfo_->setVisible(provider == Provider::OpenRouter);
        this->key_->setEnabled(!chatGpt);
        this->saveKey_->setVisible(!chatGpt);
        this->forgetKey_->setVisible(!chatGpt);
        this->saveKey_->setEnabled(canSave && !this->working_);
        this->forgetKey_->setEnabled(canSave && !this->working_);
        this->chatGptSignIn_->setVisible(chatGpt);
        this->chatGptForget_->setVisible(chatGpt);
        this->chatGptSignIn_->setEnabled(canSave && !this->working_);
        this->chatGptSignIn_->setText(this->chatGpt_.busy() && !this->working_
                                          ? u"Cancel sign-in"_s
                                          : u"Continue with ChatGPT"_s);
        this->chatGptForget_->setEnabled(canSave && !this->working_ &&
                                         !this->chatGpt_.busy());
        this->saveRecipe_->setEnabled(hasPlan && canSave && !this->working_);
        this->exportRecipe_->setEnabled(hasPlan && !this->working_);
        this->saveScene_->setEnabled(hasScene && canSave && !this->working_);
        this->copyCline_->setEnabled(this->mcp_.enabled());
        this->copyOpenCode_->setEnabled(this->mcp_.enabled());
    }

    void cancel()
    {
        ++this->generation_;
        this->client_.cancel();
        this->chatGpt_.cancel();
        this->working_ = false;
        this->setStatus(u"Canceled model request."_s);
        this->refreshControls();
    }

    void signInChatGpt()
    {
        if (this->chatGpt_.busy())
        {
            this->chatGpt_.cancel();
            this->refreshControls();
            return;
        }
        if (this->working_ || !getSettings()->isSaveEnabled())
        {
            return;
        }
        this->setStatus(u"Complete ChatGPT sign-in in your browser."_s);
        this->chatGpt_.signIn([self = QPointer(this)](auto loggedIn) {
            if (self)
            {
                self->setStatus(
                    loggedIn
                        ? u"Connected to ChatGPT plan usage. List models to choose one."_s
                        : loggedIn.error());
                self->refreshControls();
            }
        });
        this->refreshControls();
    }

    void storeKey(bool forget)
    {
        if (!getSettings()->isSaveEnabled() || this->profile_.isEmpty())
        {
            this->setStatus(u"This profile cannot save credentials."_s);
            return;
        }
        const auto config = validateConnection(this->connection(), false);
        if (!config)
        {
            this->setStatus(config.error());
            return;
        }
        const auto key = this->key_->text().trimmed();
        if (!forget && key.isEmpty())
        {
            this->setStatus(u"Enter an API key first."_s);
            return;
        }
        if (forget &&
            QMessageBox::question(
                this, u"Forget saved key"_s,
                u"Forget the key saved for this provider and endpoint?"_s) !=
                QMessageBox::Yes)
        {
            return;
        }

        const auto slot = keySlot(*config, this->profile_);
        auto completed = [self = QPointer(this), forget,
                          key](ExpectedStr<void> result) {
            if (!self)
            {
                return;
            }
            if (result)
            {
                if (self->key_->text().trimmed() == key)
                {
                    self->key_->clear();
                }
                self->setStatus(
                    forget ? u"Forgot saved key."_s
                           : u"Saved key in the system credential store."_s);
            }
            else
            {
                self->setStatus(
                    u"Credential storage is unavailable. Check your system credential store or enter a key for this session."_s);
            }
        };
        if (forget)
        {
            SecureCredentials::remove(slot, std::move(completed),
                                      this->profile_);
        }
        else
        {
            SecureCredentials::write(slot, key, std::move(completed),
                                     this->profile_);
        }
    }

    void request(const Connection &connection, bool list, QString prompt,
                 QJsonArray context, QList<ChatRow> rows = {})
    {
        if (this->working_ || this->chatGpt_.busy())
        {
            this->setStatus(u"Finish the current request or sign-in first."_s);
            return;
        }
        this->working_ = true;
        const auto generation = ++this->generation_;
        const auto typedKey = this->key_->text().trimmed();
        const auto originRoom = roomId(this->split_);
        const auto originSplit = this->split_;
        const auto finish = [self = QPointer(this), generation, list,
                             connection, originRoom, originSplit,
                             rows = std::move(rows)](
                                ExpectedStr<QByteArray> received) {
            if (!self || generation != self->generation_)
            {
                return;
            }
            self->working_ = false;
            if (!received)
            {
                self->setStatus(received.error());
            }
            else if (list)
            {
                auto models = readModels(connection.provider, *received);
                if (!models)
                {
                    self->setStatus(models.error());
                }
                else
                {
                    auto &catalog = self->modelCatalogs_[connection.provider];
                    catalog.ids = std::move(*models);
                    const auto current = self->modelCatalogConnection();
                    if (!current || current->provider != connection.provider ||
                        current->endpoint != connection.endpoint)
                    {
                        self->setStatus(
                            u"The connection changed while models were loading. List models again."_s);
                    }
                    else
                    {
                        self->showModelCount(self->displayModelCatalog(),
                                             current->freeOnly);
                    }
                }
            }
            else if (originSplit != self->split_ ||
                     originRoom != roomId(self->split_))
            {
                self->setStatus(
                    u"The selected chat changed during the request. Ask again in the current split."_s);
            }
            else
            {
                const auto reply = readReply(connection.provider, *received);
                auto plan =
                    reply ? parsePlan(*reply)
                          : ExpectedStr<Plan>(makeUnexpected(reply.error()));
                if (plan)
                {
                    self->rows_ = rows;
                    self->showPlan(std::move(*plan),
                                   u"Model reply · review before applying"_s);
                }
                else
                {
                    self->setStatus(plan.error());
                }
            }
            self->refreshControls();
        };

        const auto start = [self = QPointer(this), generation, list, connection,
                            prompt = std::move(prompt),
                            context = std::move(context),
                            finish](ExpectedStr<QString> stored) {
            if (!self || generation != self->generation_)
            {
                return;
            }
            // A compatible endpoint may intentionally have no key. A missing or
            // locked key for a named cloud provider is handled as an actionable error.
            if (!stored && connection.provider == Provider::ChatGPT)
            {
                finish(makeUnexpected(stored.error()));
                return;
            }
            const auto key = stored ? *stored : QString{};
            auto http = list ? modelsRequest(connection, key)
                             : buildRequest(connection, key, prompt, context);
            if (!http)
            {
                finish(makeUnexpected(http.error()));
                return;
            }
            self->setStatus(list ? u"Listing models…"_s
                                 : u"Waiting for the model…"_s);
            self->client_.start(std::move(*http), finish);
        };

        this->setStatus(u"Preparing the connection…"_s);
        this->refreshControls();
        if (list && connection.provider == Provider::OpenRouter)
        {
            start(QString{});
        }
        else if (connection.provider == Provider::ChatGPT)
        {
            this->chatGpt_.accessToken(start);
        }
        else if (!typedKey.isEmpty() || this->profile_.isEmpty())
        {
            start(typedKey);
        }
        else
        {
            SecureCredentials::read(keySlot(connection, this->profile_), start,
                                    this->profile_);
        }
    }

    void listModels(bool manual)
    {
        if (this->working_ || this->chatGpt_.busy() ||
            (!manual && !this->autoRefreshModels_->isChecked()))
        {
            return;
        }
        const auto config = this->modelCatalogConnection();
        if (!config)
        {
            if (manual)
            {
                this->setStatus(config.error());
            }
            return;
        }
        auto &catalog = this->modelCatalogs_[config->provider];
        if (catalog.endpoint != config->endpoint)
        {
            catalog = ModelCatalog{config->endpoint, {}, {}};
        }
        if (!manual && catalog.lastAttempt.isValid() &&
            !catalog.lastAttempt.hasExpired(MODEL_REFRESH_INTERVAL_MS))
        {
            return;
        }
        catalog.lastAttempt.start();
        this->request(*config, true, {}, {});
    }

    void ask()
    {
        const auto config = validateConnection(this->connection());
        if (!config)
        {
            this->setStatus(config.error());
            this->tabs_->setCurrentIndex(1);
            return;
        }
        const auto prompt = this->prompt_->toPlainText().trimmed();
        const auto checkedPrompt = validatePrompt(prompt);
        if (!checkedPrompt)
        {
            this->setStatus(checkedPrompt.error());
            this->prompt_->setFocus();
            return;
        }

        QList<ChatRow> rows;
        QJsonArray context;
        const auto scope = this->scope_->currentIndex();
        const auto reviewedRoom = roomId(this->split_);
        if (scope > 0)
        {
            const auto kind = scope == 2   ? ChatScope::OpenSplits
                              : scope == 3 ? ChatScope::SinceBookmark
                                           : ChatScope::CurrentSplit;
            rows = chatRows(this->window_, this->split_, kind);
            if (rows.isEmpty())
            {
                this->setStatus(
                    u"No public chat was available for this selection. Choose another scope or Prompt only."_s);
                return;
            }

            // Show the same bounded, de-identified rows that go into the request.
            context = publicContext(rows);
            QDialog review(this);
            review.setWindowTitle(u"Review chat context"_s);
            auto *layout = new QVBoxLayout(&review);
            layout->addWidget(description(
                u"Send %1 public rows to %2 (%3) with your request?"_s.arg(
                    QString::number(rows.size()),
                    providerName(config->provider), config->endpoint.host()),
                &review));
            auto *text = new QPlainTextEdit(&review);
            text->setReadOnly(true);
            text->setAccessibleName(u"Exact chat context to share"_s);
            for (const auto &value : context)
            {
                const auto row = value.toObject();
                text->appendPlainText(u"[%1] %2 · %3 · %4"_s.arg(
                    QString::number(row.value("row"_L1).toInt()),
                    row.value("room"_L1).toString(),
                    row.value("time"_L1).toString(),
                    row.value("text"_L1).toString()));
            }
            layout->addWidget(text, 1);
            auto *buttons =
                new QDialogButtonBox(QDialogButtonBox::Cancel, &review);
            auto *send = buttons->addButton(u"Send context"_s,
                                            QDialogButtonBox::AcceptRole);
            send->setAutoDefault(false);
            connect(buttons, &QDialogButtonBox::accepted, &review,
                    &QDialog::accept);
            connect(buttons, &QDialogButtonBox::rejected, &review,
                    &QDialog::reject);
            layout->addWidget(buttons);
            review.resize(480, 410);
            if (review.exec() != QDialog::Accepted)
            {
                return;
            }
        }

        // Keep the current preview until a complete replacement is validated.
        if (reviewedRoom != roomId(this->split_))
        {
            this->setStatus(
                u"The selected chat changed. Review the new context before sending."_s);
            return;
        }
        this->request(*config, false, prompt, std::move(context),
                      std::move(rows));
    }

    void showSample()
    {
        if (this->working_)
        {
            return;
        }
        this->rows_.clear();
        Plan sample{
            u"Offline preview. Review the example changes and use Apply if you want them in the selected split."_s,
            {}};
        if (!roomId(this->split_).isEmpty())
        {
            sample.actions.append(
                {ActionKind::Appearance,
                 {{"textSize"_L1, 115}, {"lineSpacing"_L1, 4}}});
            sample.actions.append(
                {ActionKind::Dashboard,
                 {{"title"_L1, "Recent questions"_L1},
                  {"columns"_L1, QJsonArray{"questions"_L1, "links"_L1}}}});
        }
        this->showPlan(std::move(sample), u"Offline sample preview"_s);
    }

    void showPlan(Plan plan, const QString &source)
    {
        this->pending_ = std::move(plan);
        this->appliedPreview_ = false;
        this->previewRoom_ = roomId(this->split_);
        this->previewAppearance_ =
            this->split_
                ? this->split_->appearanceAtScope(ChatAppearanceScope::Split)
                : ChatAppearance{};
        this->previewFilters_ =
            this->split_ ? this->split_->getFilters() : QList<QUuid>{};
        this->preview_->setPlainText(this->pending_->summary);
        for (const auto &action : this->pending_->actions)
        {
            auto text = describe(action);
            if (action.kind == ActionKind::Filter)
            {
                const auto sample = chatRows(this->window_, this->split_,
                                             ChatScope::CurrentSplit);
                const auto matches = filterMatches(action, sample);
                text += sample.isEmpty()
                            ? u" · no public messages to sample yet"_s
                            : u" · %1 of %2 recent public messages match"_s
                                  .arg(matches)
                                  .arg(sample.size());
            }
            this->preview_->appendPlainText(u"\n• "_s + text);
            if (action.kind == ActionKind::PluginDraft)
            {
                this->preview_->appendPlainText(
                    action.fields.value("lua"_L1).toString());
            }
            if (action.kind == ActionKind::Workshop)
            {
                this->preview_->appendPlainText(
                    action.fields.value("brief"_L1).toString());
            }
        }
        this->preview_->moveCursor(QTextCursor::Start);
        this->references_->clear();
        this->references_->addItem(u"Jump to a shared message…"_s);
        for (qsizetype i = 0; i < this->rows_.size(); ++i)
        {
            const auto &message = this->rows_.at(i).message;
            this->references_->addItem(
                u"[%1] %2 · %3"_s.arg(QString::number(i + 1), message.channel,
                                      message.text.left(46)));
        }
        this->references_->setVisible(!this->rows_.isEmpty());
        this->tabs_->setCurrentIndex(0);
        this->setStatus(source);
        this->refreshControls();
    }

    void applyPlan()
    {
        if (!this->pending_ || this->working_ || this->appliedPreview_)
        {
            return;
        }
        if (std::ranges::any_of(this->pending_->actions,
                                [](const Action &action) {
                                    return needsSplit(action.kind);
                                }) &&
            (!this->split_ || this->previewRoom_ != roomId(this->split_) ||
             this->previewAppearance_ !=
                 this->split_->appearanceAtScope(ChatAppearanceScope::Split) ||
             this->previewFilters_ != this->split_->getFilters()))
        {
            this->setStatus(
                u"The selected split changed. Reopen or regenerate the preview to keep the newer settings."_s);
            return;
        }
        auto applied =
            askmuggy::apply(this->window_, this->split_, this, *this->pending_);
        if (!applied)
        {
            this->setStatus(applied.error());
            return;
        }
        this->applied_.append(std::move(*applied));
        if (this->applied_.size() > MAX_HISTORY)
        {
            this->applied_.removeFirst();
        }
        this->previewAppearance_ =
            this->split_
                ? this->split_->appearanceAtScope(ChatAppearanceScope::Split)
                : ChatAppearance{};
        this->previewFilters_ =
            this->split_ ? this->split_->getFilters() : QList<QUuid>{};
        this->setStatus(
            u"Applied the plan. Undo last is available for this session."_s);
        // Recipes can still use the reviewed plan, but Apply should not run it twice.
        this->appliedPreview_ = true;
        this->refreshControls();
    }

    void undoPlan()
    {
        if (this->applied_.isEmpty() || this->working_)
        {
            return;
        }
        const auto undone = askmuggy::undo(this->applied_.last());
        if (undone)
        {
            this->applied_.removeLast();
            this->appliedPreview_ = false;
            if (this->pending_)
            {
                this->showPlan(*this->pending_,
                               u"Undid the last applied plan."_s);
            }
        }
        else
        {
            this->setStatus(undone.error());
        }
        this->refreshControls();
    }

    void captureAppearance()
    {
        if (this->working_ || !this->window_)
        {
            return;
        }
        this->rows_.clear();
        Plan captured{
            u"Captured the current split appearance and supported open chats. Save this preview as a reusable recipe."_s,
            {}};
        if (!roomId(this->split_).isEmpty())
        {
            const auto look = this->split_->effectiveChatAppearance();
            captured.actions.append(
                {ActionKind::Appearance,
                 {{"textSize"_L1, look.textSize},
                  {"timestampSize"_L1, look.timestampSize},
                  {"badgeSize"_L1, look.badgeSize},
                  {"lineSpacing"_L1, look.lineSpacing},
                  {"iconSize"_L1, look.iconSize},
                  {"backgroundDimming"_L1, look.backgroundDimming},
                  {"stillEmotes"_L1, look.stillEmotes}}});
        }
        QJsonArray rooms;
        this->window_->getNotebook().forEachSplit([&](Split *split) {
            const auto channel = split->getChannel();
            QString prefix;
            switch (channel->getType())
            {
                case Channel::Type::Twitch:
                    prefix = u"twitch:"_s;
                    break;
                case Channel::Type::Kick:
                    prefix = u"kick:"_s;
                    break;
                case Channel::Type::YouTube:
                    prefix = u"youtube:"_s;
                    break;
                case Channel::Type::TikTok:
                    prefix = u"tiktok:"_s;
                    break;
                default:
                    break;
            }
            const auto room = prefix + channel->getName();
            if (!prefix.isEmpty() && rooms.size() < 12 && !rooms.contains(room))
            {
                // Ignore special or unavailable chat descriptors without corrupting the recipe.
                const Plan probe{u"Workspace"_s,
                                 {{ActionKind::Workspace,
                                   {{"title"_L1, "Current workspace"_L1},
                                    {"channels"_L1, QJsonArray{room}}}}}};
                if (decodePlan(encodePlan(probe)))
                {
                    rooms.append(room);
                }
            }
        });
        if (!rooms.isEmpty())
        {
            captured.actions.append({ActionKind::Workspace,
                                     {{"title"_L1, "Current workspace"_L1},
                                      {"channels"_L1, rooms}}});
        }
        if (captured.actions.isEmpty())
        {
            this->setStatus(u"Open a chat split to capture a setup."_s);
            return;
        }
        if (auto checked = decodePlan(encodePlan(captured)))
        {
            this->showPlan(std::move(*checked), u"Captured current setup"_s);
        }
        else
        {
            this->setStatus(
                u"The current layout contains settings that cannot be captured as a recipe."_s);
        }
    }

    void saveCurrentRecipe()
    {
        if (!this->pending_ || !getSettings()->isSaveEnabled())
        {
            return;
        }
        bool accepted = false;
        const auto name = QInputDialog::getText(
            this, u"Save Ask Muggy recipe"_s, u"Recipe name"_s,
            QLineEdit::Normal, {}, &accepted);
        if (!accepted)
        {
            return;
        }
        const auto saved = saveRecipe(this->profile_, {name, *this->pending_});
        this->loadRecipes();
        this->setStatus(saved ? u"Saved recipe."_s : saved.error());
    }

    void exportPreview()
    {
        if (!this->pending_ || this->pending_->actions.isEmpty() ||
            this->working_)
        {
            return;
        }
        // Sharing is an explicit action. Leave out the model response summary
        // and keep coding drafts and composer text private to this profile.
        Plan portable{
            u"Imported Ask Muggy recipe. Review its local actions before applying."_s,
            {}};
        for (const auto &action : this->pending_->actions)
        {
            if (action.kind != ActionKind::PluginDraft &&
                action.kind != ActionKind::Workshop &&
                action.kind != ActionKind::DraftReply)
            {
                portable.actions.append(action);
            }
        }
        if (portable.actions.isEmpty())
        {
            this->setStatus(
                u"This preview contains only private drafts. Save each draft from its own dialog."_s);
            return;
        }
        const auto path = QFileDialog::getSaveFileName(
            this, u"Export a portable Ask Muggy recipe"_s,
            u"my-muggy-recipe.json"_s, u"Ask Muggy recipe (*.json)"_s, nullptr,
            QFileDialog::DontConfirmOverwrite);
        if (path.isEmpty())
        {
            return;
        }
        QFile file(path);
        if (QFileInfo(path).isSymLink() ||
            !file.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        {
            this->setStatus(
                u"Choose a new file name. Existing files were kept."_s);
            return;
        }
        const auto data =
            QJsonDocument(QJsonObject{{"version"_L1, 1},
                                      {"type"_L1, "ask-muggy-recipe"_L1},
                                      {"plan"_L1, encodePlan(portable)}})
                .toJson();
        if (file.write(data) != data.size() || !file.flush())
        {
            file.close();
            QFile::remove(path);
            this->setStatus(
                u"Could not save the recipe. Check available space."_s);
            return;
        }
        this->setStatus(
            u"Exported portable actions. Private drafts and the model’s reply stayed in MuggyRino."_s);
    }

    void importPreview()
    {
        if (this->working_)
        {
            return;
        }
        const auto path =
            QFileDialog::getOpenFileName(this, u"Open an Ask Muggy recipe"_s,
                                         {}, u"Ask Muggy recipe (*.json)"_s);
        if (path.isEmpty())
        {
            return;
        }
        QFile file(path);
        const QFileInfo info(path);
        constexpr qsizetype MAX_RECIPE_BYTES = 64 * 1024;
        if (info.isSymLink() || !info.isFile() ||
            info.size() > MAX_RECIPE_BYTES || !file.open(QIODevice::ReadOnly))
        {
            this->setStatus(
                u"Choose a readable Ask Muggy recipe under 64 KB."_s);
            return;
        }
        const auto bytes = file.read(MAX_RECIPE_BYTES + 1);
        const auto root = QJsonDocument::fromJson(bytes).object();
        if (bytes.size() > MAX_RECIPE_BYTES || !file.atEnd() ||
            root.value("version"_L1).toInt() != 1 ||
            root.value("type"_L1).toString() != u"ask-muggy-recipe")
        {
            this->setStatus(
                u"This file is not a supported Ask Muggy recipe."_s);
            return;
        }
        auto plan = decodePlan(root.value("plan"_L1).toObject());
        if (!plan)
        {
            this->setStatus(plan.error());
            return;
        }
        this->rows_.clear();
        this->showPlan(std::move(*plan),
                       u"Imported recipe · review before applying"_s);
    }

    void saveCurrentScene()
    {
        if (!this->pending_ || !getSettings()->isSaveEnabled())
        {
            return;
        }
        const auto action = std::ranges::find_if(
            this->pending_->actions, [](const Action &entry) {
                return entry.kind == ActionKind::Workspace;
            });
        if (action == this->pending_->actions.end())
        {
            return;
        }
        bool accepted = false;
        const auto name = QInputDialog::getText(
            this, u"Save workspace scene"_s, u"Scene name"_s, QLineEdit::Normal,
            action->fields.value("title"_L1).toString(), &accepted);
        if (accepted)
        {
            const auto saved = addWorkspaceScene(this->profile_, name.trimmed(),
                                                 workspaceLayout(*action));
            this->setStatus(saved ? u"Saved in Workspace Scenes."_s
                                  : saved.error());
        }
    }

    void toggleMcp()
    {
        if (this->mcp_.enabled())
        {
            this->mcp_.stop();
            this->session_.clear();
            this->toggleMcp_->setText(u"Enable local connection"_s);
            this->connectionStatus_->setText(u"Local connection is off."_s);
        }
        else
        {
            const auto room = roomId(this->split_);
            const auto session = this->mcp_.start([this, room](Plan plan)
                                                            -> ExpectedStr<void> {
                if (roomId(this->split_) != room)
                {
                    return makeUnexpected(
                        u"The selected chat changed. Restart the local connection in your current split."_s);
                }
                if (this->working_ || this->pending_)
                {
                    return makeUnexpected(
                        u"Ask Muggy already has a preview or pending request. Clear the preview first."_s);
                }
                this->rows_.clear();
                this->showPlan(
                    std::move(plan),
                    u"Plan from your local tool · review before applying"_s);
                this->raise();
                return {};
            });
            if (!session)
            {
                this->setStatus(session.error());
                return;
            }
            this->session_ = *session;
            this->toggleMcp_->setText(u"Stop local connection"_s);
            this->connectionStatus_->setText(
                u"Local preview connection is on. Copy the config for your tool."_s);
        }
        this->refreshControls();
    }

    void copyMcp(bool openCode)
    {
        if (!this->mcp_.enabled())
        {
            return;
        }
        QString executable = QCoreApplication::applicationFilePath();
#ifdef Q_OS_LINUX
        const auto image = qEnvironmentVariable("APPIMAGE");
        if (QFileInfo(image).isExecutable())
        {
            executable = image;
        }
#endif
        const auto args = QJsonArray{"--ask-muggy-mcp"_L1, this->session_};
        const QJsonObject config =
            openCode
                ? QJsonObject{{"mcp"_L1,
                               QJsonObject{
                                   {"servers"_L1,
                                    QJsonObject{
                                        {"ask-muggy"_L1,
                                         QJsonObject{
                                             {"type"_L1, "local"_L1},
                                             {"command"_L1,
                                              QJsonArray{executable,
                                                         "--ask-muggy-mcp"_L1,
                                                         this->session_}}}}}}}}}
                : QJsonObject{
                      {"mcpServers"_L1,
                       QJsonObject{{"ask-muggy"_L1,
                                    QJsonObject{{"command"_L1, executable},
                                                {"args"_L1, args}}}}}};
        crossPlatformCopy(QString::fromUtf8(
            QJsonDocument(config).toJson(QJsonDocument::Indented)));
        this->setStatus(u"Copied the configuration for this local session."_s);
    }

    QPointer<Window> window_;
    QPointer<Split> split_;
    QString profile_;
    Client client_;
    ChatGPTAccount chatGpt_;
    McpConnection mcp_;
    QString session_;
    bool working_ = false;
    quint64 generation_ = 0;
    std::optional<Plan> pending_;
    QString previewRoom_;
    ChatAppearance previewAppearance_;
    QList<QUuid> previewFilters_;
    bool appliedPreview_ = false;
    QList<ChatRow> rows_;
    QList<Recipe> storedRecipes_;
    QList<Applied> applied_;
    QHash<Provider, ModelCatalog> modelCatalogs_;

    QTabWidget *tabs_{};
    QLabel *status_{};
    QPlainTextEdit *prompt_{};
    QPlainTextEdit *preview_{};
    QComboBox *scope_{};
    QComboBox *references_{};
    QPushButton *ask_{};
    QPushButton *cancel_{};
    QPushButton *apply_{};
    QPushButton *undo_{};
    QPushButton *clear_{};
    QComboBox *provider_{};
    QComboBox *model_{};
    QLineEdit *endpoint_{};
    QLineEdit *key_{};
    QCheckBox *freeModelsOnly_{};
    QCheckBox *autoRefreshModels_{};
    QLabel *openRouterInfo_{};
    QPushButton *listModels_{};
    QPushButton *saveKey_{};
    QPushButton *forgetKey_{};
    QPushButton *chatGptSignIn_{};
    QPushButton *chatGptForget_{};
    QListWidget *recipes_{};
    QPushButton *saveRecipe_{};
    QPushButton *saveScene_{};
    QPushButton *exportRecipe_{};
    QLabel *connectionStatus_{};
    QPushButton *toggleMcp_{};
    QPushButton *copyCline_{};
    QPushButton *copyOpenCode_{};
};

}  // namespace

void showAskMuggy(Window *window, Split *split)
{
    if (!window)
    {
        return;
    }
    auto *dialog = new AskMuggyDialog(window, split);
    dialog->show();
}

void showAskMuggyRecipe(Window *window, Split *split,
                        const askmuggy::Recipe &recipe)
{
    if (window)
    {
        auto *dialog = new AskMuggyDialog(window, split);
        dialog->openRecipe(recipe);
        dialog->show();
    }
}

QString previewAskMuggyRecipe(Window *window, const QString &name)
{
    if (!window)
    {
        return u"Open a chat window first."_s;
    }
    const auto recipes = askmuggy::readRecipes(privateProfile());
    if (!recipes)
    {
        return recipes.error();
    }
    const auto found =
        std::ranges::find_if(*recipes, [&name](const auto &recipe) {
            return recipe.name.compare(name, Qt::CaseInsensitive) == 0;
        });
    if (found == recipes->end())
    {
        return u"That Ask Muggy recipe is no longer available."_s;
    }
    auto *page = window->getNotebook().getSelectedPage();
    showAskMuggyRecipe(window, page ? page->getSelectedSplit() : nullptr,
                       *found);
    return {};
}

}  // namespace chatterino
