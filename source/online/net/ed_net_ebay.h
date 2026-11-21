#pragma once

#include <string>

class edStore;

namespace edNetEbay {
    enum eSort : uint8_t {
        S_Name = 0,
        S_Price = 1,
        S_Date = 2,
        S_Group = 3,
        S_Status = 4,
    };

    // r_ebay_check reply status
    enum eCheckStatus : uint8_t {
        CS_Sold = 0,
        CS_Listed = 1,
        CS_Expired = 2,
        CS_Cancelled = 3,
    };

    static constexpr uint32_t kMaxCheckIDs = 100;
    static constexpr uint32_t kMaxListEntries = 128;
    static constexpr uint32_t kMaxNameLength = 32;
    static constexpr uint32_t kDefaultListingLife = 0x5460;

    struct Query {
        uint64_t BrandHash = ~0ull;
        int32_t ModelCarID = -1;
        int32_t MaxPrice = -1;
        int32_t MinLevel = -1;
        uint8_t Sort = S_Name;
        bool bReverse = false;
        bool bWantBikes = false;
        std::string Group;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    struct CarInfo {
        uint8_t PaintIndex = 0;
        uint8_t RimID = 0;
        uint8_t InteriorID = 0;
        uint64_t PackHashcode = 0ull;
        uint8_t PaintType = 0;
        uint8_t Colors[4][3] = {};
        float Odometer = 0.0f;

        void writeIndices( edStore &out ) const;
        void readIndices( edStore &in );
        void writeTail( edStore &out ) const;
        void readTail( edStore &in );
    };

    // r_ebaysell request / a_ebaybuy
    struct SoldCar {
        uint32_t ConfigID = 0u;
        CarInfo Car;

        void write( edStore &out ) const;
        void read( edStore &in );
    };

    // a_ebayquery
    struct Offer {
        uint32_t BidID = 0u;
        uint32_t Price = 0u;
        uint32_t OwnerID = 0u;
        uint16_t CarModel = 0u;
        std::string OwnerName;
        CarInfo Car;

        void write( edStore &out ) const;
        void read( edStore &in );
    };

    // a_ebayhistobuyquery / a_ebayhistosellquery
    struct HistoryEntry {
        uint32_t ID = 0u;
        uint32_t Price = 0u;
        std::string Name;
        uint16_t CarModel = 0u;
        uint16_t Date = 0u;
        uint32_t OpenBidID = ~0u;
        CarInfo Car;

        void write( edStore &out, const bool bSales ) const;
        void read( edStore &in, const bool bSales );
    };

    void WriteListHeader( edStore &out, const uint32_t first );
    bool ReadListHeader( edStore &in, uint32_t &outFirst );
} // namespace edNetEbay
