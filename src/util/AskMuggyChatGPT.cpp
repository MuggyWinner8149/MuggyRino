// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "util/AskMuggyChatGPT.hpp"

#include "common/SecureCredentials.hpp"

#include <openssl/bn.h>
#include <openssl/evp.h>
#include <openssl/rsa.h>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonDocument>
#include <QLockFile>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTcpSocket>
#include <QUrlQuery>
#include <QUuid>
#if OPENSSL_VERSION_NUMBER >= 0x30000000L
#    include <openssl/core_names.h>
#    include <openssl/param_build.h>
#endif

#include <cmath>
#include <utility>

namespace chatterino::askmuggy {
namespace {

using namespace Qt::StringLiterals;

const QString ISSUER = u"https://auth.openai.com"_s;
const QString RESOURCE = u"https://api.openai.com/v1"_s;
const QString SCOPES =
    u"openid profile email offline_access resource.invoke chatgpt.tokens.use.direct"_s;
constexpr qsizetype MAX_TOKENS = 32 * 1024;

QString randomPart()
{
    QByteArray bytes;
    auto *rng = QRandomGenerator::system();
    for (int i = 0; i < 8; ++i)
    {
        const auto word = rng->generate();
        bytes.append(reinterpret_cast<const char *>(&word), sizeof(word));
    }
    return QString::fromLatin1(bytes.toBase64(QByteArray::Base64UrlEncoding |
                                              QByteArray::OmitTrailingEquals));
}

bool nonemptyToken(const QString &value, qsizetype maximum = MAX_TOKENS)
{
    static const QRegularExpression syntax(u"\\A[!-~]+\\z"_s);
    return !value.isEmpty() && value.size() <= maximum &&
           syntax.match(value).hasMatch();
}

bool clientIdValid(const QString &value)
{
    static const QRegularExpression syntax(
        u"\\Aoaiapp_[A-Za-z0-9_-]{1,150}\\z"_s);
    return syntax.match(value).hasMatch();
}

bool accessGranted(const QString &scopes)
{
    const auto values = scopes.simplified().split(u' ', Qt::SkipEmptyParts);
    return values.contains(u"resource.invoke"_s) &&
           values.contains(u"chatgpt.tokens.use.direct"_s);
}

QJsonObject recordOf(const ExpectedStr<QString> &stored)
{
    if (!stored || stored->size() > 96 * 1024)
    {
        return {};
    }
    const auto object = QJsonDocument::fromJson(stored->toUtf8()).object();
    if (!clientIdValid(object.value("client_id"_L1).toString()) ||
        object.value("subject"_L1).toString().isEmpty() ||
        !accessGranted(object.value("scope"_L1).toString()))
    {
        return {};
    }
    return object;
}

ExpectedStr<QString> hostId(const QString &profile)
{
    const auto path = QDir(profile).filePath(u"ask-muggy-host-id"_s);
    const QFileInfo info(path);
    if (info.isSymLink() || (info.exists() && !info.isFile()))
    {
        return makeUnexpected(
            u"Could not read the ChatGPT host identity safely."_s);
    }
    if (info.exists())
    {
        QFile file(path);
        if (file.open(QIODevice::ReadOnly))
        {
            const auto text = QString::fromLatin1(file.read(90)).trimmed();
            if (text.startsWith(u"urn:uuid:") && text.size() == 45 &&
                !QUuid::fromString(text.sliced(9)).isNull())
            {
                return text;
            }
        }
        return makeUnexpected(
            u"The ChatGPT host identity file could not be opened."_s);
    }

    const auto id =
        u"urn:uuid:"_s + QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto bytes = id.toLatin1();
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) ||
        !file.setPermissions(QFileDevice::ReadOwner |
                             QFileDevice::WriteOwner) ||
        file.write(bytes) != bytes.size() || !file.commit())
    {
        return makeUnexpected(u"Could not save the ChatGPT host identity."_s);
    }
    return id;
}

Request tokenRequest(const QUrlQuery &fields)
{
    QByteArray encoded;
    for (const auto &[name, value] : fields.queryItems(QUrl::FullyDecoded))
    {
        if (!encoded.isEmpty())
        {
            encoded.append('&');
        }
        encoded += QUrl::toPercentEncoding(name) + '=' +
                   QUrl::toPercentEncoding(value);
    }
    return {QUrl(ISSUER + u"/api/accounts/oauth/token"_s),
            encoded,
            {std::pair<QByteArray, QByteArray>{
                "Content-Type", "application/x-www-form-urlencoded"}}};
}

using Key = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;

Key importSigningKey(const QJsonObject &jwk)
{
    Key key(nullptr, EVP_PKEY_free);
    if (jwk.value("kty"_L1).toString() != u"RSA" ||
        (jwk.contains("alg"_L1) &&
         jwk.value("alg"_L1).toString() != u"RS256") ||
        (jwk.contains("use"_L1) && jwk.value("use"_L1).toString() != u"sig") ||
        (jwk.contains("key_ops"_L1) &&
         !jwk.value("key_ops"_L1).toArray().contains("verify"_L1)))
    {
        return key;
    }
    constexpr auto BASE64URL =
        QByteArray::Base64UrlEncoding | QByteArray::AbortOnBase64DecodingErrors;
    const auto n = QByteArray::fromBase64Encoding(
        jwk.value("n"_L1).toString().toLatin1(), BASE64URL);
    const auto e = QByteArray::fromBase64Encoding(
        jwk.value("e"_L1).toString().toLatin1(), BASE64URL);
    if (!n || !e || n.decoded.size() < 256 || n.decoded.size() > 768 ||
        e.decoded.isEmpty() || e.decoded.size() > 8)
    {
        return key;
    }
    std::unique_ptr<BIGNUM, decltype(&BN_free)> modulus(
        BN_bin2bn(
            reinterpret_cast<const unsigned char *>(n.decoded.constData()),
            int(n.decoded.size()), nullptr),
        BN_free);
    std::unique_ptr<BIGNUM, decltype(&BN_free)> exponent(
        BN_bin2bn(
            reinterpret_cast<const unsigned char *>(e.decoded.constData()),
            int(e.decoded.size()), nullptr),
        BN_free);
    if (!modulus || !exponent || BN_num_bits(modulus.get()) < 2048 ||
        !BN_is_odd(exponent.get()) || BN_num_bits(exponent.get()) < 2)
    {
        return key;
    }

#if OPENSSL_VERSION_NUMBER >= 0x30000000L
    std::unique_ptr<OSSL_PARAM_BLD, decltype(&OSSL_PARAM_BLD_free)> builder(
        OSSL_PARAM_BLD_new(), OSSL_PARAM_BLD_free);
    if (!builder ||
        OSSL_PARAM_BLD_push_BN(builder.get(), OSSL_PKEY_PARAM_RSA_N,
                               modulus.get()) != 1 ||
        OSSL_PARAM_BLD_push_BN(builder.get(), OSSL_PKEY_PARAM_RSA_E,
                               exponent.get()) != 1)
    {
        return key;
    }
    std::unique_ptr<OSSL_PARAM, decltype(&OSSL_PARAM_free)> params(
        OSSL_PARAM_BLD_to_param(builder.get()), OSSL_PARAM_free);
    std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)> ctx(
        EVP_PKEY_CTX_new_from_name(nullptr, "RSA", nullptr), EVP_PKEY_CTX_free);
    EVP_PKEY *imported = nullptr;
    if (params && ctx && EVP_PKEY_fromdata_init(ctx.get()) == 1 &&
        EVP_PKEY_fromdata(ctx.get(), &imported, EVP_PKEY_PUBLIC_KEY,
                          params.get()) == 1)
    {
        key.reset(imported);
    }
    else
    {
        EVP_PKEY_free(imported);
    }
#else
    std::unique_ptr<RSA, decltype(&RSA_free)> rsa(RSA_new(), RSA_free);
    if (!rsa ||
        RSA_set0_key(rsa.get(), modulus.get(), exponent.get(), nullptr) != 1)
    {
        return key;
    }
    (void)modulus.release();
    (void)exponent.release();
    key.reset(EVP_PKEY_new());
    if (!key || EVP_PKEY_assign_RSA(key.get(), rsa.get()) != 1)
    {
        key.reset();
        return key;
    }
    (void)rsa.release();
#endif
    return key;
}

QString verifiedSubject(const QString &token, const QByteArray &keys,
                        const QString &clientId, const QString &nonce)
{
    if (!nonemptyToken(token))
    {
        return {};
    }
    const auto parts = token.toLatin1().split('.');
    if (parts.size() != 3)
    {
        return {};
    }
    constexpr auto BASE64URL =
        QByteArray::Base64UrlEncoding | QByteArray::AbortOnBase64DecodingErrors;
    const auto headerBytes =
        QByteArray::fromBase64Encoding(parts[0], BASE64URL);
    const auto claimBytes = QByteArray::fromBase64Encoding(parts[1], BASE64URL);
    const auto signature = QByteArray::fromBase64Encoding(parts[2], BASE64URL);
    if (!headerBytes || !claimBytes || !signature)
    {
        return {};
    }
    const auto header = QJsonDocument::fromJson(headerBytes.decoded).object();
    const auto kid = header.value("kid"_L1).toString();
    if (header.value("alg"_L1).toString() != u"RS256" ||
        !nonemptyToken(kid, 128))
    {
        return {};
    }
    QJsonObject signingKey;
    int matches = 0;
    for (const auto &entry :
         QJsonDocument::fromJson(keys).object().value("keys"_L1).toArray())
    {
        const auto key = entry.toObject();
        if (key.value("kid"_L1).toString() == kid)
        {
            signingKey = key;
            ++matches;
        }
    }
    if (matches != 1)
    {
        return {};
    }
    const auto key = importSigningKey(signingKey);
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> ctx(
        EVP_MD_CTX_new(), EVP_MD_CTX_free);
    EVP_PKEY_CTX *keyContext = nullptr;
    const auto signedBytes = parts[0] + '.' + parts[1];
    if (!key || !ctx ||
        EVP_DigestVerifyInit(ctx.get(), &keyContext, EVP_sha256(), nullptr,
                             key.get()) != 1 ||
        EVP_PKEY_CTX_set_rsa_padding(keyContext, RSA_PKCS1_PADDING) != 1 ||
        EVP_DigestVerify(
            ctx.get(),
            reinterpret_cast<const unsigned char *>(
                signature.decoded.constData()),
            signature.decoded.size(),
            reinterpret_cast<const unsigned char *>(signedBytes.constData()),
            signedBytes.size()) != 1)
    {
        return {};
    }

    const auto claims = QJsonDocument::fromJson(claimBytes.decoded).object();
    const auto audience = claims.value("aud"_L1);
    const auto aud = audience.toArray();
    const bool forClient =
        audience.toString() == clientId ||
        (aud.contains(clientId) &&
         (aud.size() == 1 || claims.value("azp"_L1).toString() == clientId));
    const auto now = QDateTime::currentSecsSinceEpoch();
    const auto expires = claims.value("exp"_L1).toDouble(-1);
    const auto issued = claims.value("iat"_L1).toDouble(-1);
    const auto subject = claims.value("sub"_L1).toString();
    if (claims.value("iss"_L1).toString() != ISSUER || !forClient ||
        claims.value("nonce"_L1).toString() != nonce ||
        !std::isfinite(expires) || expires <= now - 45 ||
        !std::isfinite(issued) || issued <= 0 || issued > now + 45 ||
        !nonemptyToken(subject, 512))
    {
        return {};
    }
    return subject;
}

bool copyAccess(QJsonObject &record, const QJsonObject &tokens)
{
    const auto access = tokens.value("access_token"_L1).toString();
    const auto refresh = tokens.value("refresh_token"_L1).toString();
    const auto type = tokens.value("token_type"_L1).toString();
    const auto expires = tokens.value("expires_in"_L1).toInt();
    const auto scopes = tokens.contains("scope"_L1)
                            ? tokens.value("scope"_L1).toString()
                            : record.value("scope"_L1).toString();
    if (!nonemptyToken(access) ||
        type.compare(u"Bearer"_s, Qt::CaseInsensitive) != 0 || expires < 30 ||
        expires > 7 * 24 * 60 * 60 || !accessGranted(scopes) ||
        (!refresh.isEmpty() && !nonemptyToken(refresh)))
    {
        return false;
    }
    record.insert("access_token"_L1, access);
    if (!refresh.isEmpty())
    {
        record.insert("refresh_token"_L1, refresh);
    }
    record.insert("scope"_L1, scopes);
    record.insert("expires_at"_L1,
                  QDateTime::currentSecsSinceEpoch() + expires);
    return true;
}

void answerSocket(QTcpSocket *socket, QByteArray status, QByteArray text)
{
    socket->write(
        "HTTP/1.1 " + status +
        "\r\nContent-Type: text/plain; charset=utf-8\r\n"
        "Cache-Control: no-store\r\nConnection: close\r\nContent-Length: " +
        QByteArray::number(text.size()) + "\r\n\r\n" + text);
    socket->disconnectFromHost();
}

}  // namespace

ChatGPTAccount::ChatGPTAccount(QString profile, QObject *parent)
    : QObject(parent)
    , profile_(std::move(profile))
    , slot_(u"ask-muggy/chatgpt/v1/"_s +
            QString::fromLatin1(
                QCryptographicHash::hash(this->profile_.toUtf8(),
                                         QCryptographicHash::Sha256)
                    .toHex()))
{
    this->loginDeadline_.setSingleShot(true);
    connect(&this->loginDeadline_, &QTimer::timeout, this, [this] {
        this->finish(
            makeUnexpected(u"ChatGPT sign-in expired. Start it again."_s));
    });
    this->listener_.setMaxPendingConnections(4);
    connect(&this->listener_, &QTcpServer::newConnection, this, [this] {
        while (auto *socket = this->listener_.nextPendingConnection())
        {
            socket->setReadBufferSize(8193);
            connect(socket, &QTcpSocket::disconnected, socket,
                    &QObject::deleteLater);
            QTimer::singleShot(4500, socket, &QTcpSocket::abort);
            const auto process = [this, socket] {
                if (socket->bytesAvailable() > 8192)
                {
                    socket->abort();
                    return;
                }
                if (!socket->peek(8192).contains("\r\n\r\n"))
                {
                    return;
                }
                const auto line = socket->readLine(4096).trimmed().split(' ');
                if (line.size() != 3 || line[0] != "GET" ||
                    !line[1].startsWith("/auth/callback?"))
                {
                    answerSocket(
                        socket, "404 Not Found",
                        "Return to the original MuggyRino sign-in tab.");
                    return;
                }
                const auto url = QUrl::fromEncoded("http://127.0.0.1" + line[1],
                                                   QUrl::StrictMode);
                const QUrlQuery query(url);
                const auto state = query.allQueryItemValues(u"state"_s);
                if (!url.isValid() || url.path() != u"/auth/callback" ||
                    !this->callback_ || this->state_.isEmpty() ||
                    state.size() != 1 || state.first() != this->state_)
                {
                    answerSocket(socket, "400 Bad Request",
                                 "This sign-in did not match the current "
                                 "MuggyRino request.");
                    return;
                }
                const auto codes = query.allQueryItemValues(u"code"_s);
                const auto clients = query.allQueryItemValues(u"client_id"_s);
                const auto provided = clients.size() == 1
                                          ? clients.first()
                                          : this->expectedClient_;
                const bool accepted =
                    !query.hasQueryItem(u"error"_s) && codes.size() == 1 &&
                    nonemptyToken(codes.first(), 4096) && clients.size() <= 1 &&
                    clientIdValid(provided) &&
                    (this->expectedClient_.isEmpty() ||
                     provided == this->expectedClient_);
                this->state_.clear();
                this->listener_.close();
                if (!accepted)
                {
                    answerSocket(
                        socket, "400 Bad Request",
                        "Sign-in did not finish. Return to MuggyRino.");
                    this->finish(makeUnexpected(
                        u"ChatGPT sign-in was canceled or incomplete."_s));
                    return;
                }
                answerSocket(socket, "200 OK",
                             "MuggyRino received the sign-in. Return to the "
                             "app to finish.");
                this->exchangeCode(codes.first(), provided);
            };
            connect(socket, &QTcpSocket::readyRead, socket, process);
            process();
        }
    });
}

ChatGPTAccount::~ChatGPTAccount()
{
    this->callback_ = {};
    this->cancel();
}

bool ChatGPTAccount::busy() const
{
    return bool(this->callback_);
}

bool ChatGPTAccount::begin(Callback callback)
{
    if (this->busy() || this->profile_.isEmpty())
    {
        callback(makeUnexpected(
            u"ChatGPT sign-in needs an available writable profile."_s));
        return false;
    }
    this->lock_ = std::make_shared<QLockFile>(
        QDir(this->profile_).filePath(u"ask-muggy-chatgpt.lock"_s));
    if (!this->lock_->tryLock(0))
    {
        this->lock_.reset();
        callback(makeUnexpected(
            u"Another MuggyRino window is using this ChatGPT sign-in. Try again in a moment."_s));
        return false;
    }
    ++this->generation_;
    this->callback_ = std::move(callback);
    return true;
}

void ChatGPTAccount::signIn(Callback callback)
{
    if (!this->begin(std::move(callback)))
    {
        return;
    }
    SecureCredentials::read(
        this->slot_,
        [self = QPointer(this), generation = this->generation_](auto stored) {
            if (self && generation == self->generation_)
            {
                self->startBrowser(recordOf(stored));
            }
        },
        this->profile_);
}

void ChatGPTAccount::startBrowser(const QJsonObject &saved)
{
    const auto host = hostId(this->profile_);
    if (!host || !this->listener_.listen(QHostAddress::LocalHost, 0))
    {
        this->finish(makeUnexpected(
            host ? u"Could not open the local ChatGPT sign-in listener."_s
                 : host.error()));
        return;
    }
    this->state_ = randomPart();
    this->nonce_ = randomPart();
    this->verifier_ = randomPart();
    this->redirect_ = u"http://127.0.0.1:%1/auth/callback"_s.arg(
        this->listener_.serverPort());
    this->expectedClient_ = saved.value("client_id"_L1).toString();
    this->expectedSubject_ = saved.value("subject"_L1).toString();

    QUrl request(ISSUER + u"/api/accounts/authorize"_s);
    QUrlQuery fields;
    fields.addQueryItem(u"client_id"_s, this->expectedClient_.isEmpty()
                                            ? u"dynamic_agent_client"_s
                                            : this->expectedClient_);
    if (this->expectedClient_.isEmpty())
    {
        fields.addQueryItem(u"agent_name_hint"_s, u"MuggyRino"_s);
    }
    fields.addQueryItem(u"ext_agent_host_id"_s, *host);
    fields.addQueryItem(u"response_type"_s, u"code"_s);
    fields.addQueryItem(u"redirect_uri"_s, this->redirect_);
    fields.addQueryItem(u"scope"_s, SCOPES);
    fields.addQueryItem(u"resource"_s, RESOURCE);
    fields.addQueryItem(u"state"_s, this->state_);
    fields.addQueryItem(u"nonce"_s, this->nonce_);
    fields.addQueryItem(u"code_challenge_method"_s, u"S256"_s);
    fields.addQueryItem(
        u"code_challenge"_s,
        QString::fromLatin1(QCryptographicHash::hash(this->verifier_.toLatin1(),
                                                     QCryptographicHash::Sha256)
                                .toBase64(QByteArray::Base64UrlEncoding |
                                          QByteArray::OmitTrailingEquals)));
    request.setQuery(fields);
    if (!QDesktopServices::openUrl(request))
    {
        this->finish(
            makeUnexpected(u"Could not open the ChatGPT sign-in page."_s));
        return;
    }
    this->loginDeadline_.start(3 * 60 * 1000);
}

void ChatGPTAccount::exchangeCode(const QString &code, const QString &clientId)
{
    this->loginDeadline_.stop();
    QUrlQuery fields;
    fields.addQueryItem(u"grant_type"_s, u"authorization_code"_s);
    fields.addQueryItem(u"client_id"_s, clientId);
    fields.addQueryItem(u"code"_s, code);
    fields.addQueryItem(u"code_verifier"_s, this->verifier_);
    fields.addQueryItem(u"redirect_uri"_s, this->redirect_);
    fields.addQueryItem(u"resource"_s, RESOURCE);
    this->client_.start(tokenRequest(fields), [this, clientId](auto bytes) {
        if (!bytes)
        {
            this->finish(makeUnexpected(
                u"ChatGPT sign-in could not exchange the approval. Start it again."_s));
            return;
        }
        const auto tokens = QJsonDocument::fromJson(*bytes).object();
        const auto id = tokens.value("id_token"_L1).toString();
        if (!nonemptyToken(id) ||
            !accessGranted(tokens.value("scope"_L1).toString()))
        {
            this->finish(makeUnexpected(
                u"This account did not grant ChatGPT plan access for MuggyRino."_s));
            return;
        }
        this->client_.start(
            {QUrl(ISSUER + u"/.well-known/jwks.json"_s), {}, {}},
            [this, clientId, id, tokens](auto keys) {
                const auto subject =
                    keys ? verifiedSubject(id, *keys, clientId, this->nonce_)
                         : QString{};
                if (subject.isEmpty() || (!this->expectedSubject_.isEmpty() &&
                                          subject != this->expectedSubject_))
                {
                    this->finish(makeUnexpected(
                        u"Could not verify the selected ChatGPT account. Your saved connection was kept."_s));
                    return;
                }
                QJsonObject record{{"client_id"_L1, clientId},
                                   {"subject"_L1, subject},
                                   {"id_token"_L1, id}};
                if (!copyAccess(record, tokens))
                {
                    this->finish(makeUnexpected(
                        u"ChatGPT did not return a usable access token."_s));
                    return;
                }
                this->save(std::move(record));
            });
    });
}

void ChatGPTAccount::accessToken(Callback callback)
{
    if (!this->begin(std::move(callback)))
    {
        return;
    }
    SecureCredentials::read(
        this->slot_,
        [self = QPointer(this), generation = this->generation_](auto stored) {
            if (!self || generation != self->generation_)
            {
                return;
            }
            auto record = recordOf(stored);
            const auto token = record.value("access_token"_L1).toString();
            if (record.value("expires_at"_L1).toInteger() >
                    QDateTime::currentSecsSinceEpoch() + 45 &&
                nonemptyToken(token))
            {
                self->finish(token);
            }
            else
            {
                self->refresh(std::move(record));
            }
        },
        this->profile_);
}

void ChatGPTAccount::refresh(QJsonObject saved)
{
    const auto refresh = saved.value("refresh_token"_L1).toString();
    if (!nonemptyToken(refresh))
    {
        this->finish(makeUnexpected(
            u"Choose Continue with ChatGPT in Models to connect this profile."_s));
        return;
    }
    QUrlQuery fields;
    fields.addQueryItem(u"grant_type"_s, u"refresh_token"_s);
    fields.addQueryItem(u"client_id"_s, saved.value("client_id"_L1).toString());
    fields.addQueryItem(u"refresh_token"_s, refresh);
    fields.addQueryItem(u"resource"_s, RESOURCE);
    this->client_.start(tokenRequest(fields), [this, saved = std::move(saved)](
                                                  auto bytes) mutable {
        if (!bytes ||
            !copyAccess(saved, QJsonDocument::fromJson(*bytes).object()))
        {
            this->finish(makeUnexpected(
                u"Could not renew ChatGPT access. Try Continue with ChatGPT in Models."_s));
            return;
        }
        this->save(std::move(saved));
    });
}

void ChatGPTAccount::save(QJsonObject record)
{
    const auto text =
        QString::fromUtf8(QJsonDocument(record).toJson(QJsonDocument::Compact));
    const auto token = record.value("access_token"_L1).toString();
    SecureCredentials::write(
        this->slot_, text,
        [self = QPointer(this), token, generation = this->generation_,
         lock = this->lock_](ExpectedStr<void> stored) {
            Q_UNUSED(lock);
            if (!self || generation != self->generation_)
            {
                return;
            }
            if (stored)
            {
                self->finish(token);
            }
            else
            {
                self->finish(makeUnexpected(
                    u"Could not store the ChatGPT sign-in in the system credential store."_s));
            }
        },
        this->profile_);
}

void ChatGPTAccount::forget(Callback callback)
{
    if (!this->begin(std::move(callback)))
    {
        return;
    }
    SecureCredentials::remove(
        this->slot_,
        [self = QPointer(this), generation = this->generation_,
         lock = this->lock_](auto removed) {
            Q_UNUSED(lock);
            if (self && generation == self->generation_)
            {
                self->finish(
                    removed
                        ? ExpectedStr<QString>(QString{})
                        : ExpectedStr<QString>(makeUnexpected(
                              u"Could not remove the saved ChatGPT account."_s)));
            }
        },
        this->profile_);
}

void ChatGPTAccount::finish(ExpectedStr<QString> outcome)
{
    ++this->generation_;
    this->loginDeadline_.stop();
    this->listener_.close();
    this->state_.clear();
    this->nonce_.clear();
    this->verifier_.clear();
    this->redirect_.clear();
    this->expectedClient_.clear();
    this->expectedSubject_.clear();
    auto callback = std::exchange(this->callback_, {});
    this->lock_.reset();
    if (callback)
    {
        callback(std::move(outcome));
    }
}

void ChatGPTAccount::cancel()
{
    if (this->client_.busy())
    {
        auto callback = std::exchange(this->callback_, {});
        this->client_.cancel();
        this->callback_ = std::move(callback);
    }
    this->finish(makeUnexpected(u"Canceled ChatGPT sign-in."_s));
}

}  // namespace chatterino::askmuggy
