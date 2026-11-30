#pragma once

namespace TestDrive {
    using DbgComCallback_t = void ( * )( const char *pText );

    void SetDbgComCallback( DbgComCallback_t pCallback );
    bool DebugOpenDbgComSocket( const char *pAddress );
    void DbgComLog( const char *pFormat, ... );
} // namespace TestDrive

struct edStoreBankCRC {
    uint16_t CRC = 0u;
    const char *pName = nullptr;
    uint32_t UserData = 0u;
};

// Message CRC -> name table, only used to name messages in DbgCom logs
class edStoreBank {
public:
    static constexpr int32_t kNumCRCs = 0x400;

public:
    bool registerWellknownCRC( const uint16_t crc,
                               const char *pName,
                               const uint32_t userData );
    bool unregisterWellknownCRC( const uint16_t crc );
    const edStoreBankCRC *findWellknownCRC( const uint16_t crc ) const;
    const char *getWellknownCRCName( const uint16_t crc,
                                     const char *pDefault ) const;

private:
    edStoreBankCRC CRCs[kNumCRCs];
};

extern edStoreBank gEdStoreBank; // 0x010283d0
