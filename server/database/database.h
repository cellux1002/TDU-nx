#pragma once

#include "online/net/ed_net_ebay.h"
#include "online/net/ed_net_news.h"
#include "online/net/ed_net_team.h"

#include <string>
#include <vector>

struct sqlite3;

struct Account {
    uint32_t ID = 0u;
    std::string Nick;
    std::string Email;
    std::string PasswordHash;
    std::string PasswordSalt;
};

// One leaderboard row (Ranking::a_read_stats_*)
struct LeaderboardRow {
    int32_t Rank = 0;
    uint32_t UserID = 0u;
    std::string Nick;
    int32_t Country = 0;
    int32_t Level = 0;
    int32_t CarID = 0;
    int32_t Score = 0;
};

// Per spot solo challenge best score (Ranking::r_update_stats_solo)
struct SoloScore {
    uint64_t SpotHashcode = 0ull;
    uint8_t Theme = 0u;
    uint32_t UserID = 0u;
    std::string Nick;
    int32_t Region = 0;
    int32_t Level = 0;
    int32_t Score = 0;
    int32_t CarID = 0;
};

// Multi race rating (Ranking::r_update_stats_multi)
struct RatingEntry {
    uint32_t UserID = 0u;
    std::string Nick;
    int32_t Country = 0;
    int32_t Level = 0;
};

// Ranking global filters (Ranking::r_read_stats_global_*)
struct RatingFilter {
    bool bCountry = false;
    bool bLevel = false;
    int32_t Country = 0;
    int32_t Level = 0;
};

// One friend or pending friend request (OpenTDU::Friends)
struct FriendEntry {
    uint32_t UserID = 0u;
    std::string Nick;
};

// Drive-in custom challenge (Database::*custom_challenge*), one per creator
struct CustomChallengeRow {
    uint32_t ID = 0u;
    uint32_t CreatorID = 0u;
    std::string Name;
    uint32_t Fee = 0u;
    uint32_t Reward = 0u;
    uint32_t GameType = 0u;
    uint32_t Field4 = 0u;
    uint32_t Field7 = 0u;
    int64_t CreatedAt = 0;
    int64_t ExpiresAt = 0;
    uint32_t Popularity = 0u;
    uint32_t BestScore = 0u;
    uint32_t BestUserID = 0u;
    uint32_t BestCarID = 0u;
};

// a_custom_challenge_check record waiting for its user (creator / winner of an
// expired challenge)
struct CustomChallengePayout {
    uint8_t Kind = 0u;
    uint32_t ChallengeID = 0u;
    uint32_t BestScore = 0u;
    uint32_t Amount = 0u;
    uint32_t Plays = 0u;
    std::string Name;
};

// SQLite storage of the server's persistent state (accounts for now).
// Car data stored with a listing (edNetCarTable), for the eBay filters
struct NewsRow {
    edNetNews::Entry Entry;
    uint32_t TargetUser = 0u;
    uint32_t TargetTeam = 0u;
    // GetMailLanguageCode (lang[0] << 8 | lang[1]), 0 = every language
    uint16_t Language = 0u;
    // Unix time, 0 = never
    int64_t ExpiresAt = 0;
};

struct EbayCarMeta {
    uint64_t BrandHash = 0ull;
    bool bBike = false;
    std::string Group;
    std::string Name;
    int32_t Level = 1;
};

struct EbayListing {
    uint32_t BidID = 0u;
    uint32_t Seller = 0u;
    std::string SellerNick;
    uint32_t Buyer = 0u;
    std::string BuyerNick;
    uint32_t ConfigID = 0u;
    edNetEbay::CarInfo Car;
    uint32_t Price = 0u;
    int64_t CreatedAt = 0;
    int64_t SoldAt = 0;
    // edNetEbay::eCheckStatus
    uint8_t State = edNetEbay::CS_Listed;
};

struct EbayFilter {
    enum eList : uint8_t {
        L_Offers,    // every listed car
        L_Purchases, // cars UserID bought
        L_Sales,     // cars UserID listed (for sale or sold)
    };

    eList List = L_Offers;
    uint32_t UserID = 0u;
    edNetEbay::Query Query;
};

class Database {
public:
    Database();
    ~Database();

    bool open( const char *pPath );
    void close();

    bool findAccountByNick( const std::string &nick, Account &outAccount );
    bool findAccountByID( const uint32_t id, Account &outAccount );
    bool createAccount( const std::string &nick,
                        const std::string &email,
                        const std::string &password,
                        const std::string &cdKey,
                        Account &outAccount );
    void touchAccountLogin( const uint32_t id );

    bool areFriends( const uint32_t a, const uint32_t b );
    bool hasFriendRequest( const uint32_t from, const uint32_t to );
    bool addFriendRequest( const uint32_t from, const uint32_t to );
    bool storeUserStatistics( const uint32_t userID,
                              const uint32_t level,
                              const uint32_t carID,
                              const uint8_t *pExtraDatas,
                              const uint32_t extraSize );
    bool removeFriendRequest( const uint32_t from, const uint32_t to );
    // Also drops the pending requests between the two accounts.
    bool addFriendship( const uint32_t a, const uint32_t b );
    std::vector<FriendEntry> getFriends( const uint32_t id,
                                         const uint32_t maxCount );
    std::vector<FriendEntry> getFriendRequestsTo( const uint32_t id );

    // Returns the new listing id, 0 on failure
    uint32_t addEbayListing( const uint32_t seller,
                             const uint32_t configID,
                             const edNetEbay::CarInfo &car,
                             const uint32_t price,
                             const uint32_t lifeSeconds,
                             const EbayCarMeta &meta );
    bool cancelEbayListing( const uint32_t seller, const uint32_t bidID );
    // Sells a listed car once: false when it is gone, expired or the buyer's
    bool buyEbayListing( const uint32_t buyer,
                         const uint32_t bidID,
                         EbayListing &outListing );
    // edNetEbay::eCheckStatus of a seller's listing (cancelled when unknown)
    uint8_t getEbayListingStatus( const uint32_t seller, const uint32_t bidID );
    uint32_t countEbayListings( const EbayFilter &filter );
    std::vector<EbayListing> queryEbayListings( const EbayFilter &filter,
                                                const uint32_t start,
                                                const uint32_t count );

    // Keeps the best score per (spot, user); returns true when it improved.
    // Clubs (TEAM service). A user belongs to at most one team.
    bool findTeam( const uint32_t teamID, edNetTeam::TeamDetails &outTeam );
    bool isTeamNameTaken( const std::string &name );
    // Inserts the team and its president; returns the team id (0 = failed)
    uint32_t createTeam( const edNetTeam::TeamDetails &team,
                         const edNetTeam::TeamMemberDetails &president );
    bool updateTeam( const edNetTeam::TeamDetails &team );
    bool deleteTeam( const uint32_t teamID );
    bool findTeamMember( const uint32_t userID,
                         edNetTeam::TeamMemberDetails &outMember );
    bool addTeamMember( const edNetTeam::TeamMemberDetails &member );
    bool updateTeamMember( const edNetTeam::TeamMemberDetails &member );
    bool removeTeamMember( const uint32_t userID );
    std::vector<edNetTeam::TeamMemberDetails>
    getTeamMembers( const uint32_t teamID, const uint32_t maxCount );
    uint32_t countTeamMembers( const uint32_t teamID );

    // Stats club rankings. Clubs / members without a score row rank with
    // edNetTeam::kDefaultClubScore; rows go with the club / membership.
    std::vector<edNetTeam::StatsTeamRow>
    getClubTeamRanking( const edNetTeam::StatsTeamFilter &filter );
    std::vector<edNetTeam::StatsMemberRow>
    getClubMemberScores( const uint32_t teamID, const uint32_t maxCount );
    // Store a client-computed rating, moved at most kMaxClubScoreStep from the
    // stored one; returns the stored value (< 0 = failed). A team score going
    // up counts as an inter-club win (reputation, server-owned).
    static constexpr int64_t kMaxClubScoreStep = edNetTeam::kMaxClubRatingDelta;
    int64_t
    setClubMemberScore( const edNetTeam::StatsMemberScoreUpdate &update );
    int64_t setClubTeamScore( const edNetTeam::StatsTeamScoreUpdate &update );

    // Replaces the creator's challenge (and its results); returns the new id
    uint32_t setCustomChallenge( const CustomChallengeRow &row );
    // Active = not expired at nowSeconds
    bool findActiveCustomChallengeOf( const uint32_t creatorID,
                                      const int64_t nowSeconds,
                                      CustomChallengeRow &outRow );
    bool findActiveCustomChallenge( const uint32_t challengeID,
                                    const int64_t nowSeconds,
                                    CustomChallengeRow &outRow );
    bool settleExpiredCustomChallenges( const int64_t nowSeconds );
    std::vector<CustomChallengePayout>
    takeCustomChallengePayouts( const uint32_t userID );
    bool deleteCustomChallengeOf( const uint32_t creatorID );
    uint32_t countActiveCustomChallenges( const int64_t nowSeconds );
    // By popularity, then oldest first
    std::vector<CustomChallengeRow>
    listActiveCustomChallenges( const int64_t nowSeconds,
                                const uint32_t startAt,
                                const uint32_t maxCount );
    bool addCustomChallengeParticipation( const uint32_t challengeID );
    // Keeps the user's best and the challenge's best (bLowerIsBetter: times)
    bool submitCustomChallengeScore( const uint32_t challengeID,
                                     const uint32_t userID,
                                     const uint32_t score,
                                     const uint32_t carID,
                                     const bool bLowerIsBetter,
                                     bool *pOutImproved = nullptr,
                                     bool *pOutNewBest = nullptr );
    // Stored with the user's result row (created if missing)
    bool setCustomChallengeCheckpoints( const uint32_t challengeID,
                                        const uint32_t userID,
                                        const std::vector<uint32_t> &times );
    std::vector<uint32_t>
    getCustomChallengeCheckpoints( const uint32_t challengeID,
                                   const uint32_t userID );

    // Returns the news id (0 on failure)
    uint32_t addNews( const NewsRow &row );
    std::vector<edNetNews::Entry> getNewsAfter( const uint32_t lastNewsID,
                                                const uint32_t userID,
                                                const uint32_t teamID,
                                                const uint16_t language,
                                                const uint32_t maxCount );

    bool submitSoloScore( const SoloScore &score, const bool bLowerIsBetter );
    bool findSoloTheme( const uint64_t spotHashcode, uint8_t &outTheme );
    std::vector<LeaderboardRow> readSoloByRank( const uint64_t spotHashcode,
                                                const bool bLowerIsBetter,
                                                const int32_t startRank,
                                                const int32_t numRows );
    // Retail club rating start (FUN_00883200: DAT_01312d00 used as a value)
    static constexpr int64_t kDefaultRating = 20000000;

    int64_t getRating( const uint8_t type, const uint32_t userID );
    bool setRating( const uint8_t type,
                    const RatingEntry &entry,
                    const int64_t rating );
    std::vector<LeaderboardRow> readRatingsByRank( const uint8_t type,
                                                   const RatingFilter &filter,
                                                   const int32_t startRank,
                                                   const int32_t numRows );
    int32_t findRatingRank( const uint8_t type,
                            const RatingFilter &filter,
                            const uint32_t userID );
    std::vector<LeaderboardRow>
    readRatingsByUsers( const uint8_t type,
                        const std::vector<uint32_t> &userIDs );
    std::vector<LeaderboardRow>
    readSoloTotalsByRank( const uint8_t theme,
                          const bool bLowerIsBetter,
                          const RatingFilter &filter,
                          const int32_t startRank,
                          const int32_t numRows );
    int32_t findSoloTotalsRank( const uint8_t theme,
                                const bool bLowerIsBetter,
                                const RatingFilter &filter,
                                const uint32_t userID );
    std::vector<LeaderboardRow>
    readSoloTotalsByUsers( const uint8_t theme,
                           const bool bLowerIsBetter,
                           const std::vector<uint32_t> &userIDs );
    int32_t findSoloRank( const uint64_t spotHashcode,
                          const bool bLowerIsBetter,
                          const uint32_t userID );

    static bool CheckPassword( const Account &account,
                               const std::string &password );

private:
    sqlite3 *pDatabase;

private:
    bool execute( const char *pSQL );
    bool migrate();
    void expireEbayListings();
};
