#pragma once

#include "game/scenaric/scenaric_bank.h"
#include "online/p2p_limits.h"

class EntityAvatar;
struct AvatarConfiguration;

class AvatarManager {
public:
    inline ScenaricBank &getBank() { return avatarBank; }

public:
    AvatarManager();
    ~AvatarManager();

    void initialize();
    void tick( const float deltaTime, const float totalTime );
    void draw();
    void releaseAllAvatars();

    EntityAvatar *allocateAvatar( const uint64_t hashcode, const int32_t type );
    EntityAvatar *createAvatar( const AvatarConfiguration *pConfig,
                                const int32_t clotheSet,
                                const bool bAsync,
                                const uint64_t hashcode,
                                const bool bCritical,
                                const int32_t type );
    void releaseAvatar( EntityAvatar *pAvatar );
    void addReference( EntityAvatar *pAvatar );
    int32_t getReferenceCount( const EntityAvatar *pAvatar ) const;
    bool areAvatarsReady() const;

    EntityAvatar *getDriverAvatar();
    void releaseDriverAvatar();
    void keepDriverAvatarOnly();
    void releaseOtherAvatars();

    inline bool getUnknownBoolean() const { return bUnknownBoolean; }
    inline void setUnknownBoolean( const bool bValue ) {
        bUnknownBoolean = bValue;
    }
    inline void setFullUpdate( const bool bEnabled ) {
        bIsFullUpdate = bEnabled;
    }
    inline int32_t getNumAvatarSlots() const { return numAvatarSlots; }
    inline EntityAvatar *getSlotAvatar( const int32_t index ) const {
        return playerAvatars[index].pAvatar;
    }
    int32_t countAllocatedAvatars() const;

private:
    static constexpr int32_t kRetailMaxAvatars = 9;
    static constexpr int32_t kMaxAvatars = kRetailMaxAvatars + kP2PMaxPlayers;

private:
    struct PlayerAvatar {
        EntityAvatar *pAvatar = nullptr;
        uint64_t Hashcode = 0;
        uint32_t ReferenceCount = 0;
    };

private:
    ScenaricBank avatarBank;
    PlayerAvatar playerAvatars[kMaxAvatars];
    std::array<uint32_t, kMaxAvatars> animFrameIndex;
    std::array<uint32_t, kMaxAvatars> animFrameStart;

    int32_t numAvatarSlots;
    uint32_t currentFrameIndex;
    bool bIsFullUpdate;
    bool bUnknownBoolean;

private:
    EntityAvatar *createAvatarInstance( int32_t type );
    void destroyAvatarInstance( EntityAvatar *pAvatar );
};
