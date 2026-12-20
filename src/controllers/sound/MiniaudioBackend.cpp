// SPDX-FileCopyrightText: 2023 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "controllers/sound/MiniaudioBackend.hpp"

#include "common/QLogging.hpp"
#include "debug/Benchmark.hpp"
#include "util/QMagicEnum.hpp"
#include "util/RenameThread.hpp"

#include <boost/asio.hpp>

#define MINIAUDIO_IMPLEMENTATION
#include <miniaudio.h>
#include <QFile>
#include <QScopeGuard>

#include <memory>

namespace {

using namespace chatterino;

constexpr const auto STOP_AFTER_DURATION = std::chrono::seconds(30);
constexpr const auto SCROLL_PING_RESOURCE = "muggyrino-scroll-ping.wav";

void miniaudioLogCallback(void *userData, ma_uint32 level, const char *pMessage)
{
    (void)userData;

    QString message{pMessage};

    switch (level)
    {
        case MA_LOG_LEVEL_DEBUG: {
            qCDebug(chatterinoSound).noquote()
                << "ma debug:  " << message.trimmed();
        }
        break;
        case MA_LOG_LEVEL_INFO: {
            qCDebug(chatterinoSound).noquote()
                << "ma info:   " << message.trimmed();
        }
        break;
        case MA_LOG_LEVEL_WARNING: {
            qCWarning(chatterinoSound).noquote()
                << "ma warning:" << message.trimmed();
        }
        break;
        case MA_LOG_LEVEL_ERROR: {
            qCWarning(chatterinoSound).noquote()
                << "ma error:  " << message.trimmed();
        }
        break;
        default: {
            qCWarning(chatterinoSound).noquote()
                << "ma unknown:" << message.trimmed();
        }
        break;
    }
}

}

namespace chatterino {

constexpr const auto NUM_SOUNDS = 4;

MiniaudioBackend::MiniaudioBackend(bool keepEngineAlive_)
    : context(std::make_unique<ma_context>())
    , engine(std::make_unique<ma_engine>())
    , workGuard(boost::asio::make_work_guard(this->ioContext))
    , sleepTimer(this->ioContext)
    , keepEngineAlive(keepEngineAlive_)
{
    qCInfo(chatterinoSound) << "Initializing miniaudio sound backend";

    boost::asio::post(this->ioContext, [this] {
        ma_result result{};

        auto *logger = new ma_log;

        result = ma_log_init(nullptr, logger);
        if (result != MA_SUCCESS)
        {
            qCWarning(chatterinoSound)
                << "Error initializing logger:" << result;
            this->state = State::Failed;
            return;
        }

        result = ma_log_register_callback(
            logger, ma_log_callback_init(miniaudioLogCallback, nullptr));
        if (result != MA_SUCCESS)
        {
            qCWarning(chatterinoSound)
                << "Error registering logger callback:" << result;
            this->state = State::Failed;
            return;
        }

        auto contextConfig = ma_context_config_init();
        contextConfig.pLog = logger;

        result =
            ma_context_init(nullptr, 0, &contextConfig, this->context.get());
        if (result != MA_SUCCESS)
        {
            qCWarning(chatterinoSound)
                << "Error initializing context:" << result;
            this->state = State::Failed;
            return;
        }

        this->contextInitialized = true;

        QFile defaultPingFile(":/sounds/ping2.wav");
        if (!defaultPingFile.open(QIODevice::ReadOnly))
        {
            qCWarning(chatterinoSound) << "Error loading default ping sound";
            this->state = State::Failed;
            return;
        }
        this->defaultPingData = defaultPingFile.readAll();

        auto engineConfig = ma_engine_config_init();
        engineConfig.pContext = this->context.get();
        engineConfig.noAutoStart = MA_TRUE;

        result = ma_engine_init(&engineConfig, this->engine.get());
        if (result != MA_SUCCESS)
        {
            qCWarning(chatterinoSound)
                << "Error initializing engine:" << result;
            this->state = State::Failed;
            return;
        }

        this->engineInitialized = true;

        if (this->keepEngineAlive)
        {

            result = ma_engine_start(this->engine.get());
            if (result != MA_SUCCESS)
            {
                qCWarning(chatterinoSound)
                    << "Error pre-starting engine " << result;
            }
        }

        {

            BenchmarkGuard b("init sounds");

            ma_uint32 soundFlags = 0;

            soundFlags |= MA_SOUND_FLAG_DECODE;

            soundFlags |= MA_SOUND_FLAG_NO_PITCH;

            soundFlags |= MA_SOUND_FLAG_NO_SPATIALIZATION;

            auto decoderConfig =
                ma_decoder_config_init(ma_format_f32, 0, 48000);

            decoderConfig.encodingFormat = ma_encoding_format_wav;

            for (auto i = 0; i < NUM_SOUNDS; ++i)
            {
                auto dec = std::make_unique<ma_decoder>();
                auto snd = std::make_unique<ma_sound>();

                result = ma_decoder_init_memory(
                    (void *)this->defaultPingData.data(),
                    this->defaultPingData.size() * sizeof(char), &decoderConfig,
                    dec.get());
                if (result != MA_SUCCESS)
                {
                    qCWarning(chatterinoSound) << "Error initializing default "
                                                  "ping decoder from memory:"
                                               << result;
                    this->state = State::Failed;
                    return;
                }

                result = ma_sound_init_from_data_source(this->engine.get(),
                                                        dec.get(), soundFlags,
                                                        nullptr, snd.get());
                if (result != MA_SUCCESS)
                {
                    qCWarning(chatterinoSound)
                        << "Error initializing default sound from data source:"
                        << result;
                    ma_decoder_uninit(dec.get());
                    this->state = State::Failed;
                    return;
                }

                this->defaultPingDecoders.emplace_back(std::move(dec));
                this->defaultPingSounds.emplace_back(std::move(snd));
            }
        }

        qCInfo(chatterinoSound) << "miniaudio sound system initialized";

        auto expected = State::Uninitialized;
        this->state.compare_exchange_strong(expected, State::Initialized);
    });

    this->audioThread = std::make_unique<std::thread>([this] {
        auto guard = qScopeGuard([&] {
            this->stoppedFlag.set();
        });

        this->ioContext.run();
    });
    renameThread(*this->audioThread, "C2Miniaudio");
}

MiniaudioBackend::~MiniaudioBackend()
{
    this->state = State::Stopping;

    boost::asio::post(this->ioContext, [this] {
        this->sleepTimer.cancel();
        this->clearScrollCue();
        for (const auto &snd : this->defaultPingSounds)
        {
            ma_sound_uninit(snd.get());
        }
        for (const auto &dec : this->defaultPingDecoders)
        {
            ma_decoder_uninit(dec.get());
        }

        if (this->engineInitialized)
        {
            ma_engine_uninit(this->engine.get());
        }
        if (this->contextInitialized)
        {
            ma_context_uninit(this->context.get());
        }
    });

    this->workGuard.reset();

    if (this->audioThread->joinable())
    {
        if (!this->stoppedFlag.waitFor(std::chrono::seconds{1}))
        {
            qCWarning(chatterinoSound) << "Waiting for audio cleanup to finish";
        }

        this->audioThread->join();
    }
}

void MiniaudioBackend::play(const QUrl &sound)
{
    this->queueSound(sound, false);
}

void MiniaudioBackend::playScrollCue(const QUrl &sound)
{
    this->queueSound(sound, true);
}

void MiniaudioBackend::queueSound(const QUrl &sound, bool scrollCue)
{
    if (this->state != State::Initialized)
    {
        qCWarning(chatterinoSound) << "Can't play sound, sound controller "
                                      "is not initialized";
        return;
    }

    boost::asio::post(this->ioContext, [this, sound, scrollCue] {
        static size_t i = 0;

        this->tgPlay.guard();

        if (this->state != State::Initialized)
        {
            qCWarning(chatterinoSound) << "Can't play sound, sound controller "
                                          "is not initialized";
            return;
        }

        if (scrollCue && this->scrollCueSound_ &&
            this->scrollCueSource_ == sound &&
            ma_sound_is_playing(this->scrollCueSound_.get()))
        {
            return;
        }

        auto result = ma_engine_start(this->engine.get());
        if (result != MA_SUCCESS)
        {
            qCWarning(chatterinoSound) << "Error starting engine " << result;
            return;
        }

        if (scrollCue)
        {
            this->startScrollCue(sound);
        }
        else if (sound.isLocalFile())
        {
            auto soundPath = sound.toLocalFile();
            result = ma_engine_play_sound(this->engine.get(),
                                          qPrintable(soundPath), nullptr);
            if (result != MA_SUCCESS)
            {
                qCWarning(chatterinoSound) << "Failed to play sound" << sound
                                           << soundPath << ":" << result;
            }

        }
        else
        {
            auto &snd = this->defaultPingSounds[++i % NUM_SOUNDS];
            ma_sound_seek_to_pcm_frame(snd.get(), 0);
            result = ma_sound_start(snd.get());
            if (result != MA_SUCCESS)
            {
                qCWarning(chatterinoSound)
                    << "Failed to play default ping" << result;
            }
        }

        if (!this->keepEngineAlive)
        {
            this->sleepTimer.expires_after(STOP_AFTER_DURATION);
            this->sleepTimer.async_wait([this](const auto &ec) {
                if (ec || this->state != State::Initialized)
                {

                    return;
                }

                auto result = ma_engine_stop(this->engine.get());
                if (result != MA_SUCCESS)
                {
                    qCWarning(chatterinoSound)
                        << "Error stopping miniaudio engine " << result;
                    return;
                }
            });
        }
    });
}

void MiniaudioBackend::startScrollCue(const QUrl &sound)
{
    if (!this->scrollCueSound_ || this->scrollCueSource_ != sound)
    {
        this->clearScrollCue();
        auto cue = std::make_unique<ma_sound>();
        constexpr ma_uint32 flags =
            MA_SOUND_FLAG_NO_PITCH | MA_SOUND_FLAG_NO_SPATIALIZATION;
        ma_result result;
        if (sound.isLocalFile())
        {
            const auto file = sound.toLocalFile().toStdWString();
            result = ma_sound_init_from_file_w(this->engine.get(), file.c_str(),
                                               flags | MA_SOUND_FLAG_STREAM,
                                               nullptr, nullptr, cue.get());
        }
        else
        {
            if (!this->scrollPingRegistered_)
            {
                result = ma_resource_manager_register_encoded_data(
                    ma_engine_get_resource_manager(this->engine.get()),
                    SCROLL_PING_RESOURCE, this->defaultPingData.constData(),
                    static_cast<size_t>(this->defaultPingData.size()));
                if (result != MA_SUCCESS)
                {
                    qCWarning(chatterinoSound)
                        << "Could not load the built-in scroll sound:" << result;
                    return;
                }
                this->scrollPingRegistered_ = true;
            }
            result = ma_sound_init_from_file(
                this->engine.get(), SCROLL_PING_RESOURCE,
                flags | MA_SOUND_FLAG_DECODE, nullptr, nullptr, cue.get());
        }
        if (result != MA_SUCCESS)
        {
            qCWarning(chatterinoSound) << "Could not load the scroll sound:"
                                       << result;
            return;
        }
        if (!sound.isLocalFile())
        {
            ma_sound_set_volume(cue.get(), 0.25F);
        }
        this->scrollCueSource_ = sound;
        this->scrollCueSound_ = std::move(cue);
    }

    ma_sound_seek_to_pcm_frame(this->scrollCueSound_.get(), 0);
    const auto result = ma_sound_start(this->scrollCueSound_.get());
    if (result != MA_SUCCESS)
    {
        qCWarning(chatterinoSound) << "Could not play the scroll sound:"
                                   << result;
    }
}

void MiniaudioBackend::clearScrollCue()
{
    if (this->scrollCueSound_)
    {
        ma_sound_uninit(this->scrollCueSound_.get());
        this->scrollCueSound_.reset();
    }
}

}
