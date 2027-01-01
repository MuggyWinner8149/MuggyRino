// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "util/AskMuggyClient.hpp"

#include <QHostAddress>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>

#include <utility>

namespace chatterino::askmuggy {
namespace {

using namespace Qt::StringLiterals;

constexpr int TIMEOUT_MS = 45000;

QString requestError(int status)
{
    if (status == 401 || status == 403)
    {
        return u"The provider denied this request. Check the saved key and model access."_s;
    }
    if (status == 402)
    {
        return u"This request needs provider credits. Check your account or choose a free model."_s;
    }
    if (status == 404)
    {
        return u"The provider could not find this endpoint or model. Check Models."_s;
    }
    if (status == 429)
    {
        return u"The provider reached a request or usage limit. Try again later or switch models."_s;
    }
    if (status >= 300 && status < 400)
    {
        return u"The provider redirected this request. Enter its final endpoint in Models."_s;
    }
    if (status > 0)
    {
        return u"The provider returned HTTP %1. Check Models or try again when it is available."_s
            .arg(status);
    }
    return u"Could not reach the provider. Check your connection and try again."_s;
}

}  // namespace

Client::Client(QObject *parent)
    : QObject(parent)
{
    this->deadline_.setSingleShot(true);
    connect(&this->deadline_, &QTimer::timeout, this, [this] {
        this->finish(makeUnexpected(
            u"The model request timed out. You can try again."_s));
    });
}

Client::~Client()
{
    this->callback_ = {};
    this->cancel();
}

bool Client::busy() const
{
    return this->reply_ != nullptr;
}

void Client::start(Request request, Callback callback)
{
    if (this->busy())
    {
        callback(
            makeUnexpected(u"Ask Muggy is already waiting for a response."_s));
        return;
    }
    this->received_.clear();
    this->callback_ = std::move(callback);
    this->modelCatalog_ = request.modelCatalog;
    const bool local = QHostAddress(request.url.host()).isLoopback();
    this->network_.setProxy(local ? QNetworkProxy::NoProxy
                                  : QNetworkProxy::DefaultProxy);
    QNetworkRequest networkRequest(request.url);
    networkRequest.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                                QNetworkRequest::ManualRedirectPolicy);
    networkRequest.setAttribute(QNetworkRequest::CookieLoadControlAttribute,
                                QNetworkRequest::Manual);
    networkRequest.setAttribute(QNetworkRequest::CookieSaveControlAttribute,
                                QNetworkRequest::Manual);
    networkRequest.setAttribute(QNetworkRequest::AuthenticationReuseAttribute,
                                QNetworkRequest::Manual);
    networkRequest.setAttribute(QNetworkRequest::CacheLoadControlAttribute,
                                QNetworkRequest::AlwaysNetwork);
    networkRequest.setAttribute(QNetworkRequest::CacheSaveControlAttribute,
                                false);
    for (const auto &[name, value] : request.headers)
    {
        networkRequest.setRawHeader(name, value);
    }
    this->reply_ = request.body.isEmpty()
                       ? this->network_.get(networkRequest)
                       : this->network_.post(networkRequest, request.body);
    const auto reply = this->reply_;
    reply->setReadBufferSize(64 * 1024);
    connect(reply, &QNetworkReply::readyRead, this, &Client::readAvailable);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        if (!reply || this->reply_ != reply)
        {
            return;
        }
        QPointer<Client> guard(this);
        this->readAvailable();
        if (!guard || this->reply_ != reply)
        {
            return;
        }
        const int status =
            reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError || status < 200 ||
            status >= 300)
        {
            this->finish(makeUnexpected(requestError(status)));
        }
        else
        {
            this->finish(std::move(this->received_));
        }
    });
    this->deadline_.start(TIMEOUT_MS);
}

void Client::cancel()
{
    if (this->busy())
    {
        this->finish(makeUnexpected(
            u"Canceled. Your chat and settings are as they were."_s));
    }
}

void Client::readAvailable()
{
    if (!this->reply_)
    {
        return;
    }
    const auto limit = this->modelCatalog_ ? MAX_MODEL_CATALOG_BYTES
                                           : MAX_MODEL_REPLY_BYTES;
    while (this->reply_->bytesAvailable() > 0)
    {
        const auto chunk = this->reply_->read(64 * 1024);
        if (chunk.isEmpty())
        {
            break;
        }
        this->received_ += chunk;
        if (this->received_.size() > limit)
        {
            this->finish(makeUnexpected(this->modelCatalog_
                                            ? u"The model catalog is too large. You can still enter a model ID."_s
                                            : u"The model response was too large. Try a shorter request."_s));
            return;
        }
    }
}

void Client::finish(ExpectedStr<QByteArray> result)
{
    this->deadline_.stop();
    auto callback = std::exchange(this->callback_, {});
    auto reply = std::exchange(this->reply_, {});
    this->received_.clear();
    if (reply)
    {
        reply->disconnect(this);
        if (!reply->isFinished())
        {
            reply->abort();
        }
        reply->deleteLater();
    }
    if (callback)
    {
        callback(std::move(result));
    }
}

}  // namespace chatterino::askmuggy
