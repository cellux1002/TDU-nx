#pragma once

#include "movie/bink_audio_stream.h"

#include <array>
#include <memory>

struct OpusEncoder;
struct OpusDecoder;
struct SDL_AudioStream;

// Player voice chat (replaces Gamespy Voice SDK)
class edNetVoice {
public:
    static constexpr int32_t kMaxSources = 32;

    using CaptureCallback = void ( * )( const int32_t sourceIndex,
                                        const uint8_t *pPacket,
                                        const int32_t packetSize,
                                        const uint16_t frameStamp );

public:
    inline bool isInitialized() const { return bInitialized; }
    inline bool isStarted() const { return bStarted; }
    inline void setLocalSource( const int32_t index ) { localSource = index; }
    inline int32_t getLocalSource() const { return localSource; }
    inline void setLoopback( const bool bEnabled ) { bLoopback = bEnabled; }
    inline void setCaptureCallback( CaptureCallback pCallback ) {
        pCaptureCallback = pCallback;
    }

public:
    edNetVoice();
    ~edNetVoice();

    bool initialize();
    void terminate();
    void think();
    void start();
    void stop();
    void setCaptureEnabled( const bool bEnabled );

    void setCaptureThreshold( const float threshold );
    void setCaptureVolume( const float volume );
    void setPlaybackVolume( const float volume );

    void playPacket( const int32_t sourceIndex,
                     const uint8_t *pPacket,
                     const int32_t packetSize,
                     const uint16_t frameStamp );
    bool isSourceTalking( const int32_t sourceIndex ) const;

private:
    struct Source {
        OpusDecoder *pDecoder = nullptr;
        BinkAudioRing Ring;
        std::unique_ptr<edAudioStreamEntry> pEntry;
        uint16_t LastStamp = 0u;
        uint32_t LastPacketMs = 0u;
        bool bHasStamp = false;
    };

private:
    bool openCapture();
    void closeCapture();
    void captureFrames();
    float applyAutomaticGain( int16_t *pSamples, const float rawPeak );
    Source *acquireSource( const int32_t sourceIndex );
    void releaseSources();

private:
    std::array<std::unique_ptr<Source>, kMaxSources> sources;
    MovieAudioPipeline pipeline;
    OpusEncoder *pEncoder;
    SDL_AudioStream *pCaptureStream;
    CaptureCallback pCaptureCallback;
    uint32_t lastThinkMs;
    int32_t localSource; // +0x440
    float captureThreshold;
    float captureVolume;
    float playbackVolume;
    float agcGain;
    uint16_t frameStamp;
    uint16_t lastLoudStamp;
    bool bLoopback; // +0x444
    bool bInitialized;
    bool bStarted;
    bool bCaptureWarned;

    float debugMaxRawPeak;
    float debugMaxPeak;
    uint32_t debugCapturedFrames;
    uint32_t debugSentFrames;
    uint16_t debugStartStamp;
};
