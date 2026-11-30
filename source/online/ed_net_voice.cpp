#include "shared.h"
#include "ed_net_voice.h"

#include "audio/gs_audio.h"
#include "audio/implementation/ed_audio.h"
#include "audio/implementation/ed_audio_object.h"
#include "core/arg_parser.h"
#include "core/maths_helper.h"
#include "core/time.h"

#include <cstdlib>
#include <opus.h>

#if defined( OTDU_USE_SDL )
#include <SDL3/SDL_audio.h>
#endif

static constexpr int32_t kSampleRate = 16000;
static constexpr int32_t kFrameSamples = kSampleRate / 50; // 20 ms
static constexpr int32_t kBitrate = 16000;
static constexpr int32_t kMaxPacketSize = 0x400;
static constexpr uint16_t kHoldFrames = 0x14;    // DAT_63cc97
static constexpr uint32_t kThinkIntervalMs = 10; // DAT_635790
static constexpr uint32_t kTalkingTimeoutMs = 300;
static constexpr uint16_t kMaxConcealedFrames = 3;
static constexpr int32_t kPrimeFrames = 2 * kFrameSamples;
static constexpr int32_t kMaxBufferedFrames = kSampleRate / 4;

static constexpr float kAgcTargetPeak = 0.5f;
static constexpr float kAgcMaxGain = 16.0f;
static constexpr float kAgcReleasePerFrame = 1.06f; // ~0.5 dB per 20 ms

static uint32_t GetTickCountMs() {
    return uint32_t( MonotonicToMs( GetTimeMonotonic() ) );
}

static float GetFramePeak( const int16_t *pSamples, const int32_t count ) {
    // FUN_0064bb40
    int32_t peak = 0;
    for ( int32_t i = 0; i < count; i++ ) {
        peak = Max( peak, std::abs( int32_t( pSamples[i] ) ) );
    }
    return float( peak ) * ( 1.0f / 32768.0f );
}

edNetVoice::edNetVoice()
    : sources(),
      pipeline(),
      pEncoder( nullptr ),
      pCaptureStream( nullptr ),
      pCaptureCallback( nullptr ),
      lastThinkMs( 0u ),
      localSource( -1 ),
      captureThreshold( 0.0f ),
      captureVolume( 1.0f ),
      playbackVolume( 1.0f ),
      agcGain( 1.0f ),
      frameStamp( 0u ),
      lastLoudStamp( 0u ),
      bLoopback( false ),
      bInitialized( false ),
      bStarted( false ),
      bCaptureWarned( false ) {
    // FUN_00635620
}

edNetVoice::~edNetVoice() { terminate(); }

bool edNetVoice::initialize() {
    // FUN_006359a0
    if ( bInitialized ) {
        return true;
    }

    int32_t error = OPUS_OK;
    pEncoder =
        opus_encoder_create( kSampleRate, 1, OPUS_APPLICATION_VOIP, &error );
    if ( error != OPUS_OK || pEncoder == nullptr ) {
        OTDU_LOG_WARN( "Voice: opus encoder creation failed (%s)\n",
                       opus_strerror( error ) );
        pEncoder = nullptr;
        return false;
    }
    opus_encoder_ctl( pEncoder, OPUS_SET_BITRATE( kBitrate ) );
    opus_encoder_ctl( pEncoder, OPUS_SET_SIGNAL( OPUS_SIGNAL_VOICE ) );

    if ( gpAudio != nullptr && gEdAudio.getOutputModule() != nullptr ) {
        pipeline.create( gEdAudio.getOutputModule() );
    } else {
        OTDU_LOG_WARN( "Voice: no audio output, player voices stay silent\n" );
    }

    captureThreshold = 0.0f;
    bInitialized = true;
    return true;
}

void edNetVoice::terminate() {
    // FUN_00635a10
    stop();
    releaseSources();
    pipeline.destroy();
    if ( pEncoder != nullptr ) {
        opus_encoder_destroy( pEncoder );
        pEncoder = nullptr;
    }
    bInitialized = false;
}

void edNetVoice::start() {
    // FUN_00635890
    if ( !bInitialized || bStarted ) {
        return;
    }
    bStarted = true;
    frameStamp = 0u;
    lastLoudStamp = uint16_t( frameStamp - kHoldFrames );
    agcGain = 1.0f;
}

void edNetVoice::stop() {
    // FUN_006358e0
    if ( !bStarted ) {
        return;
    }
    closeCapture();
    bStarted = false;
}

void edNetVoice::setCaptureEnabled( const bool bEnabled ) {
    if ( !bStarted ) {
        return;
    }
    if ( bEnabled ) {
        openCapture();
    } else {
        closeCapture();
    }
}

void edNetVoice::setCaptureThreshold( const float threshold ) {
    // FUN_00635770
    captureThreshold = threshold;
}

void edNetVoice::setCaptureVolume( const float volume ) {
    // FUN_00635930
    captureVolume = Clamp( volume, 0.0f, 1.0f );
}

void edNetVoice::setPlaybackVolume( const float volume ) {
    // FUN_00635950
    playbackVolume = Clamp( volume, 0.0f, 1.0f );
    for ( std::unique_ptr<Source> &pSource : sources ) {
        if ( pSource != nullptr && pSource->pEntry != nullptr ) {
            pSource->pEntry->Volume = playbackVolume;
        }
    }
}

void edNetVoice::think() {
    // FUN_00635790
    if ( !bInitialized ) {
        return;
    }
    const uint32_t now = GetTickCountMs();
    if ( now - lastThinkMs < kThinkIntervalMs ) {
        return;
    }
    lastThinkMs = now;

    if ( bStarted && pCaptureStream != nullptr ) {
        captureFrames();
    }
}

bool edNetVoice::openCapture() {
#if defined( OTDU_USE_SDL )
    if ( pCaptureStream != nullptr ) {
        return true;
    }
    SDL_AudioSpec spec;
    spec.format = SDL_AUDIO_S16;
    spec.channels = 1;
    spec.freq = kSampleRate;
    pCaptureStream = SDL_OpenAudioDeviceStream(
        SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &spec, nullptr, nullptr );
    if ( pCaptureStream == nullptr ) {
        if ( !bCaptureWarned ) {
            OTDU_LOG_WARN( "Voice: cannot open the recording device (%s)\n",
                           SDL_GetError() );
            bCaptureWarned = true;
        }
        return false;
    }
    SDL_ResumeAudioStreamDevice( pCaptureStream );
    OTDU_LOG_INFO( "Voice: recording device opened\n" );
    return true;
#else
    return false;
#endif
}

void edNetVoice::closeCapture() {
#if defined( OTDU_USE_SDL )
    if ( pCaptureStream != nullptr ) {
        SDL_DestroyAudioStream( pCaptureStream );
        pCaptureStream = nullptr;
    }
#endif
}

void edNetVoice::captureFrames() {
    // FUN_0063caf0
#if defined( OTDU_USE_SDL )
    constexpr int32_t kFrameBytes =
        kFrameSamples * int32_t( sizeof( int16_t ) );
    int16_t samples[kFrameSamples];
    uint8_t packet[kMaxPacketSize];
    while ( SDL_GetAudioStreamAvailable( pCaptureStream ) >= kFrameBytes ) {
        if ( SDL_GetAudioStreamData( pCaptureStream, samples, kFrameBytes ) !=
             kFrameBytes ) {
            return;
        }

        const uint16_t stamp = frameStamp++;
        const float rawPeak = GetFramePeak( samples, kFrameSamples );
        const float peak = applyAutomaticGain( samples, rawPeak );
        if ( peak >= captureThreshold ) {
            lastLoudStamp = stamp;
        } else if ( uint16_t( stamp - lastLoudStamp ) >= kHoldFrames ) {
            continue;
        }

        if ( captureVolume < 1.0f ) {
            for ( int16_t &sample : samples ) {
                sample = int16_t( float( sample ) * captureVolume );
            }
        }

        const int32_t packetSize = opus_encode(
            pEncoder, samples, kFrameSamples, packet, kMaxPacketSize );
        if ( packetSize <= 0 ) {
            continue;
        }

        if ( bLoopback && localSource >= 0 ) {
            playPacket( localSource, packet, packetSize, stamp );
        }
        if ( pCaptureCallback != nullptr ) {
            pCaptureCallback( localSource, packet, packetSize, stamp );
        }
    }
#endif
}

float edNetVoice::applyAutomaticGain( int16_t *pSamples, const float rawPeak ) {
    const float previousGain = agcGain;
    float targetGain = Min( previousGain * kAgcReleasePerFrame, kAgcMaxGain );
    if ( rawPeak * targetGain > kAgcTargetPeak ) {
        targetGain = Max( kAgcTargetPeak / rawPeak, 1.0f );
    }
    agcGain = targetGain;

    const float startGain = Min( previousGain, targetGain );
    const float step = ( targetGain - startGain ) / float( kFrameSamples );
    float gain = startGain;
    for ( int32_t i = 0; i < kFrameSamples; i++ ) {
        gain += step;
        pSamples[i] = int16_t(
            Clamp( float( pSamples[i] ) * gain, -32768.0f, 32767.0f ) );
    }
    return rawPeak * targetGain;
}

edNetVoice::Source *edNetVoice::acquireSource( const int32_t sourceIndex ) {
    if ( sourceIndex < 0 || sourceIndex >= kMaxSources ||
         pipeline.getBuffer() == nullptr ) {
        return nullptr;
    }
    std::unique_ptr<Source> &pSource = sources[sourceIndex];
    if ( pSource != nullptr ) {
        return pSource.get();
    }

    std::unique_ptr<Source> pNewSource = std::make_unique<Source>();
    int32_t error = OPUS_OK;
    pNewSource->pDecoder = opus_decoder_create( kSampleRate, 1, &error );
    if ( error != OPUS_OK || pNewSource->pDecoder == nullptr ||
         !pNewSource->Ring.initialize( 1, kSampleRate, kSampleRate ) ) {
        if ( pNewSource->pDecoder != nullptr ) {
            opus_decoder_destroy( pNewSource->pDecoder );
        }
        return nullptr;
    }

    pNewSource->pEntry = std::make_unique<edAudioStreamEntry>();
    char description[32];
    snprintf( description, sizeof( description ), "Player voice %d",
              sourceIndex );
    pNewSource->pEntry->debugSetDescription( description );
    if ( !pNewSource->pEntry->setReader(
             std::make_unique<BinkAudioStreamReader>( &pNewSource->Ring ) ) ) {
        opus_decoder_destroy( pNewSource->pDecoder );
        return nullptr;
    }
    pNewSource->pEntry->setLoopCount( 0 );
    pNewSource->pEntry->Volume = playbackVolume;
    pNewSource->pEntry->Pitch = 1.0f;
    pipeline.getBuffer()->addNewEntry( pNewSource->pEntry.get() );
    pNewSource->pEntry->play();

    pSource = std::move( pNewSource );
    return pSource.get();
}

void edNetVoice::releaseSources() {
    for ( std::unique_ptr<Source> &pSource : sources ) {
        if ( pSource == nullptr ) {
            continue;
        }
        if ( pSource->pEntry != nullptr ) {
            pSource->pEntry->stop();
            if ( pipeline.getBuffer() != nullptr ) {
                pipeline.getBuffer()->unlinkEntry( pSource->pEntry.get() );
            }
            pSource->pEntry.reset();
        }
        if ( pSource->pDecoder != nullptr ) {
            opus_decoder_destroy( pSource->pDecoder );
        }
        pSource->Ring.destroy();
        pSource.reset();
    }
}

void edNetVoice::playPacket( const int32_t sourceIndex,
                             const uint8_t *pPacket,
                             const int32_t packetSize,
                             const uint16_t stamp ) {
    // FUN_00635860
    Source *pSource = acquireSource( sourceIndex );
    if ( pSource == nullptr || pPacket == nullptr || packetSize <= 0 ) {
        return;
    }

    const uint32_t now = GetTickCountMs();
    const bool bTalking =
        pSource->bHasStamp && now - pSource->LastPacketMs < kTalkingTimeoutMs;
    int16_t samples[kFrameSamples * 6];
    if ( bTalking ) {
        const uint16_t gap = uint16_t( stamp - pSource->LastStamp );
        if ( gap == 0u || gap >= 0x8000u ) {
            return;
        }

        for ( uint16_t i = 1; i < gap && i <= kMaxConcealedFrames; i++ ) {
            const int32_t concealed = opus_decode(
                pSource->pDecoder, nullptr, 0, samples, kFrameSamples, 0 );
            if ( concealed > 0 ) {
                pSource->Ring.pushInterleaved( samples, concealed );
            }
        }
    } else {
        opus_decoder_ctl( pSource->pDecoder, OPUS_RESET_STATE );
        if ( pSource->Ring.getAvailableFrames() < kPrimeFrames ) {
            int16_t silence[kPrimeFrames] = {};
            pSource->Ring.pushInterleaved(
                silence, kPrimeFrames - pSource->Ring.getAvailableFrames() );
        }
    }
    pSource->LastStamp = stamp;
    pSource->LastPacketMs = now;
    pSource->bHasStamp = true;

    const int32_t decoded =
        opus_decode( pSource->pDecoder, pPacket, packetSize, samples,
                     int32_t( sizeof( samples ) / sizeof( samples[0] ) ), 0 );
    if ( decoded <= 0 ||
         pSource->Ring.getAvailableFrames() + decoded > kMaxBufferedFrames ) {
        return;
    }
    pSource->Ring.pushInterleaved( samples, decoded );
}

bool edNetVoice::isSourceTalking( const int32_t sourceIndex ) const {
    if ( sourceIndex < 0 || sourceIndex >= kMaxSources ||
         sources[sourceIndex] == nullptr || !sources[sourceIndex]->bHasStamp ) {
        return false;
    }
    return GetTickCountMs() - sources[sourceIndex]->LastPacketMs <
           kTalkingTimeoutMs;
}
