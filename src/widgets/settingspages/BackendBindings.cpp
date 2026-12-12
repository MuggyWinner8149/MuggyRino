// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
//
// SPDX-License-Identifier: MIT

#include "widgets/settingspages/BackendBindings.hpp"

#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <functional>
#include <memory>

namespace chatterino {
namespace {

constexpr qsizetype MAX_RESPONSE_BYTES = 64 * 1024;
constexpr qsizetype MAX_CONFIG_BYTES = 4096;
constexpr int MAX_REQUEST_TIME_MS = 8000;

struct Binding
{
    QUrl endpoint;
    QString field;
    QString channel;
    QString error;
};

Binding validateBinding(QString endpoint, QString field, QString channel)
{
    static const QRegularExpression FIELD(
        R"(\A[A-Za-z0-9_-]+(?:\.[A-Za-z0-9_-]+)*\z)");
    static const QRegularExpression CHANNEL(R"(\A[A-Za-z0-9_]{1,25}\z)");
    static const QRegularExpression SENSITIVE(
        "token|secret|password|credential|stream[-_]?key|api[-_]?key|"
        "authorization|cookie",
        QRegularExpression::CaseInsensitiveOption);

    Binding binding{};
    endpoint = endpoint.trimmed();
    binding.endpoint = QUrl(endpoint, QUrl::StrictMode);
    const auto &url = binding.endpoint;
    const bool allowedScheme = url.scheme() == "https" ||
        (url.scheme() == "http" && QHostAddress(url.host()).isLoopback());
    if (endpoint.size() > 1024 || !url.isValid() || !allowedScheme ||
        url.host().isEmpty() || url.authority(QUrl::FullyEncoded).contains('@') ||
        url.hasQuery() || url.hasFragment())
    {
        binding.error = "Enter an HTTPS URL or an HTTP URL on a numeric "
                        "loopback address. Leave out credentials, query "
                        "parameters and fragments.";
        return binding;
    }

    binding.field = field.trimmed();
    if (binding.field.size() > 128 || !FIELD.match(binding.field).hasMatch())
    {
        binding.error = "Enter a JSON field path such as stream.state.";
        return binding;
    }
    if (SENSITIVE.match(binding.field).hasMatch())
    {
        binding.error = "Choose a status field that does not contain credentials.";
        return binding;
    }

    binding.channel = channel.trimmed().toLower();
    if (binding.channel.startsWith('#'))
    {
        binding.channel.remove(0, 1);
    }
    if ((!channel.trimmed().isEmpty() && binding.channel.isEmpty()) ||
        (!binding.channel.isEmpty() && !CHANNEL.match(binding.channel).hasMatch()))
    {
        binding.error = "Enter a Twitch channel name or leave the scope empty.";
    }
    return binding;
}

QString bindingPath(const QString &profileDirectory)
{
    return QDir(profileDirectory).filePath("backend-binding.json");
}

Binding readSavedBinding(const QString &path)
{
    QFile file(path);
    if (!file.exists())
    {
        return {.error = "No binding saved."};
    }
    if (!file.open(QIODevice::ReadOnly) || file.size() > MAX_CONFIG_BYTES)
    {
        return {.error = "Could not read the saved binding."};
    }

    const auto data = QJsonDocument::fromJson(file.read(MAX_CONFIG_BYTES + 1));
    const auto obj = data.object();
    auto binding = validateBinding(obj.value("endpoint").toString(),
                                   obj.value("field").toString(),
                                   obj.value("channel").toString());
    if (obj.value("version").toInt() != 1 || !binding.error.isEmpty())
    {
        binding.error = "The saved binding is invalid.";
    }
    return binding;
}

bool matchesChannel(const Binding &binding, const QString &channel)
{
    return binding.error.isEmpty() && !binding.channel.isEmpty() &&
        binding.channel.compare(channel, Qt::CaseInsensitive) == 0;
}

QString previewValue(const QJsonValue &value)
{
    if (value.isBool())
    {
        return value.toBool() ? "true" : "false";
    }
    if (value.isDouble())
    {
        return QString::number(value.toDouble(), 'g', 16);
    }
    if (value.isNull())
    {
        return "null";
    }

    const auto text = value.toString();
    if (text.isEmpty())
    {
        return "(empty text)";
    }

    auto preview = text.left(240);
    for (auto &character : preview)
    {
        if (!character.isPrint())
        {
            character = ' ';
        }
    }
    if (preview.size() < text.size())
    {
        preview += QStringLiteral("…");
    }
    return preview;
}

struct Probe
{
    QByteArray body;
    bool oversized = false;
    bool timedOut = false;

    void consume(QNetworkReply *reply)
    {
        if (!this->oversized && reply->isOpen())
        {
            this->body.append(
                reply->read(MAX_RESPONSE_BYTES + 1 - this->body.size()));
            this->oversized = this->body.size() > MAX_RESPONSE_BYTES;
        }
    }
};

struct PreviewResult
{
    QString error;
    QString value;
};

PreviewResult resolvePreview(QNetworkReply *reply, Probe &state,
                             const QString &field)
{
    const auto status =
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    state.consume(reply);
    if (state.oversized)
    {
        return {.error = "The response exceeds the 64 KiB preview limit."};
    }
    if (state.timedOut)
    {
        return {.error = "The backend did not respond in time."};
    }
    if (status >= 300 && status < 400)
    {
        return {.error = "Redirect refused. Enter the JSON endpoint directly."};
    }
    if (status == 401 || status == 403)
    {
        return {.error = "The backend denied access. This preview sends no credentials."};
    }
    if (status >= 400)
    {
        return {.error = QString("The backend returned HTTP %1.").arg(status)};
    }
    if (reply->error() != QNetworkReply::NoError || status < 200)
    {
        return {.error = "Could not reach the backend securely."};
    }

    const auto doc = QJsonDocument::fromJson(state.body);
    if (!doc.isObject())
    {
        return {.error = "The response must be a JSON object."};
    }
    QJsonValue value(doc.object());
    for (const auto &part : field.split('.'))
    {
        value = value.toObject().value(part);
    }
    if (value.isUndefined() || value.isObject() || value.isArray())
    {
        return {.error = "That field is missing or is not a single value."};
    }
    return {.value = previewValue(value)};
}

QNetworkReply *requestPreview(
    QNetworkAccessManager *network, const Binding &binding, QObject *context,
    std::function<void(QNetworkReply *, PreviewResult)> callback)
{
    QNetworkRequest request(binding.endpoint);
    request.setRawHeader("Accept", "application/json");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    for (const auto attribute : {QNetworkRequest::AuthenticationReuseAttribute,
                                 QNetworkRequest::CookieLoadControlAttribute,
                                 QNetworkRequest::CookieSaveControlAttribute})
    {
        request.setAttribute(attribute, QNetworkRequest::Manual);
    }

    auto *reply = network->get(request);
    reply->setReadBufferSize(MAX_RESPONSE_BYTES + 1);
    auto state = std::make_shared<Probe>();
    QTimer::singleShot(MAX_REQUEST_TIME_MS, reply, [reply, state] {
        if (!reply->isFinished())
        {
            state->timedOut = true;
            reply->abort();
        }
    });
    QObject::connect(reply, &QIODevice::readyRead, context, [reply, state] {
        state->consume(reply);
        if (state->oversized)
        {
            reply->abort();
        }
    });
    QObject::connect(
        reply, &QNetworkReply::finished, context,
        [reply, state, field = binding.field, callback = std::move(callback)] {
            reply->deleteLater();
            callback(reply, resolvePreview(reply, *state, field));
        });
    return reply;
}

}  // namespace

BackendBindings::BackendBindings(const QString &profileDirectory, QWidget *parent)
    : QGroupBox("Backend bindings", parent)
    , configPath_(bindingPath(profileDirectory))
    , endpoint_(new QLineEdit(this))
    , field_(new QLineEdit(this))
    , channel_(new QLineEdit(this))
    , status_(new QLabel(this))
    , preview_(new QLabel(this))
    , test_(new QPushButton("Test binding", this))
    , remove_(new QPushButton("Remove saved binding", this))
    , network_(new QNetworkAccessManager(this))
{
    auto *layout = new QVBoxLayout(this);
    auto *description = new QLabel(
        "Preview a read-only JSON status field from your own backend. Save a "
        "channel scope to also open it from that room’s split menu. Choose a "
        "status endpoint that returns data you are comfortable displaying.",
        this);
    description->setWordWrap(true);
    layout->addWidget(description);

    this->endpoint_->setPlaceholderText("http://127.0.0.1:8080/status");
    this->endpoint_->setMaxLength(1024);
    this->field_->setPlaceholderText("stream.state");
    this->field_->setMaxLength(128);
    this->channel_->setPlaceholderText("Optional, e.g. #mychannel");
    this->channel_->setMaxLength(26);
    auto *fields = new QFormLayout;
    fields->setRowWrapPolicy(QFormLayout::WrapLongRows);
    fields->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    fields->addRow("&Endpoint", this->endpoint_);
    fields->addRow("JSON &field", this->field_);
    fields->addRow("&Channel scope", this->channel_);
    layout->addLayout(fields);

    auto *save = new QPushButton("Save binding", this);
    auto *actions = new QHBoxLayout;
    actions->addWidget(this->test_);
    actions->addWidget(save);
    actions->addWidget(this->remove_);
    actions->addStretch();
    layout->addLayout(actions);
    this->status_->setTextFormat(Qt::PlainText);
    this->status_->setWordWrap(true);
    this->status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    layout->addWidget(this->status_);
    this->preview_->setTextFormat(Qt::PlainText);
    this->preview_->setTextInteractionFlags(Qt::TextSelectableByMouse |
                                           Qt::TextSelectableByKeyboard);
    this->preview_->setWordWrap(true);
    this->preview_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    this->preview_->hide();
    layout->addWidget(this->preview_);
    this->network_->setProxy(QNetworkProxy::NoProxy);
    this->load();

    for (auto *entry : {this->endpoint_, this->field_, this->channel_})
    {
        QObject::connect(entry, &QLineEdit::textChanged, this,
                         &BackendBindings::clearPreview);
    }
    QObject::connect(this->test_, &QPushButton::clicked, this,
                     &BackendBindings::probe);
    QObject::connect(save, &QPushButton::clicked, this, &BackendBindings::save);
    QObject::connect(this->remove_, &QPushButton::clicked, this,
                     &BackendBindings::forget);
}

void BackendBindings::load()
{
    this->remove_->setEnabled(QFile::exists(this->configPath_));
    const auto binding = readSavedBinding(this->configPath_);
    if (!binding.error.isEmpty())
    {
        this->status_->setText(binding.error);
        return;
    }
    this->endpoint_->setText(binding.endpoint.toString(QUrl::FullyEncoded));
    this->field_->setText(binding.field);
    this->channel_->setText(binding.channel);
    this->status_->setText("Saved binding loaded. Test to see a current value.");
}

void BackendBindings::save()
{
    const auto binding = validateBinding(this->endpoint_->text(),
                                         this->field_->text(),
                                         this->channel_->text());
    if (!binding.error.isEmpty())
    {
        this->status_->setText(binding.error);
        return;
    }
    const QJsonObject obj{
        {"version", 1},
        {"endpoint", binding.endpoint.toString(QUrl::FullyEncoded)},
        {"field", binding.field},
        {"channel", binding.channel},
    };
    const auto data = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    QSaveFile file(this->configPath_);
    if (!file.open(QIODevice::WriteOnly) ||
        !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) ||
        file.write(data) != data.size() || !file.commit())
    {
        this->status_->setText("Could not save the binding in this profile.");
        return;
    }

    this->status_->setText("Binding saved in this profile.");
    this->remove_->setEnabled(true);
}

void BackendBindings::forget()
{
    if (QFileInfo::exists(this->configPath_) && !QFile::remove(this->configPath_))
    {
        this->status_->setText("Could not remove the saved binding.");
        return;
    }
    this->endpoint_->clear();
    this->field_->clear();
    this->channel_->clear();
    this->clearPreview();
    this->remove_->setEnabled(false);
    this->status_->setText("No binding saved.");
}

void BackendBindings::clearPreview()
{
    auto *reply = this->reply_.data();
    this->reply_.clear();
    if (reply)
    {
        reply->abort();
    }
    this->test_->setEnabled(true);
    this->preview_->hide();
    this->preview_->clear();
    this->status_->clear();
}

void BackendBindings::probe()
{
    this->clearPreview();
    const auto binding = validateBinding(this->endpoint_->text(),
                                         this->field_->text(),
                                         this->channel_->text());
    if (!binding.error.isEmpty())
    {
        this->status_->setText(binding.error);
        return;
    }

    this->test_->setEnabled(false);
    this->status_->setText("Requesting a preview…");
    const auto scope = binding.channel.isEmpty() ? QString("unscoped")
                                                 : '#' + binding.channel;
    this->reply_ = requestPreview(
        this->network_, binding, this,
        [this, scope](QNetworkReply *reply, const PreviewResult &result) {
            if (this->reply_ != reply)
            {
                return;
            }
            this->reply_.clear();
            this->test_->setEnabled(true);
            if (!result.error.isEmpty())
            {
                this->status_->setText(result.error);
                return;
            }

            this->status_->setText(QString("Response received for %1.").arg(scope));
            this->preview_->setText(result.value);
            this->preview_->show();
        });
}

bool BackendBindings::hasSavedBindingForChannel(const QString &profileDirectory,
                                                const QString &channel)
{
    return matchesChannel(readSavedBinding(bindingPath(profileDirectory)),
                          channel);
}

void BackendBindings::showSavedBindingForChannel(const QString &profileDirectory,
                                                 const QString &channel,
                                                 QWidget *parent)
{
    const auto binding = readSavedBinding(bindingPath(profileDirectory));
    if (!matchesChannel(binding, channel))
    {
        return;
    }

    auto *dialog = new QDialog(parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QString("Backend binding for #%1").arg(binding.channel));
    dialog->setWindowFlag(Qt::WindowContextHelpButtonHint, false);
    dialog->setMinimumWidth(300);
    dialog->resize(400, 150);
    auto *layout = new QVBoxLayout(dialog);
    auto *field = new QLabel(QString("JSON field: %1").arg(binding.field), dialog);
    field->setTextFormat(Qt::PlainText);
    field->setWordWrap(true);
    layout->addWidget(field);
    auto *value = new QLabel("Requesting a preview…", dialog);
    value->setTextFormat(Qt::PlainText);
    value->setWordWrap(true);
    value->setTextInteractionFlags(Qt::TextSelectableByMouse |
                                   Qt::TextSelectableByKeyboard);
    layout->addWidget(value);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog,
                     &QDialog::reject);
    layout->addWidget(buttons);

    auto *network = new QNetworkAccessManager(dialog);
    network->setProxy(QNetworkProxy::NoProxy);
    requestPreview(network, binding, dialog,
                   [value](QNetworkReply *, const PreviewResult &result) {
        value->setText(result.error.isEmpty() ? result.value : result.error);
    });
    dialog->open();
}

}  // namespace chatterino
