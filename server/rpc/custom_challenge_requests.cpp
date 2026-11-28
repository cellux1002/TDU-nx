#include "shared.h"
#include "custom_challenge_requests.h"

#include "database/database.h"
#include "resource_orb_requests.h"
#include "service/action_service.h"
#include "service/proxy_service.h"
#include "tdu_server.h"

#include "core/ed_store.h"
#include "online/net/ed_net_config.h"
#include "online/net/ed_net_custom_challenge.h"
#include "online/net/ed_net_rpc.h"

#include <ctime>

namespace {
    using namespace edNetCustomChallenge;

    // a_* status byte the client hands to its listener
    static constexpr uint8_t kStatusOK = 1u;
    static constexpr uint8_t kStatusFailed = 0u;

    int64_t NowSeconds() { return int64_t( time( nullptr ) ); }

    uint32_t TimeLeft( const CustomChallengeRow &row, const int64_t now ) {
        return row.ExpiresAt > now ? uint32_t( row.ExpiresAt - now ) : 0u;
    }

    bool IsSender( const RPCCall &call, const uint32_t userID ) {
        if ( userID == call.Session.AccountID ) {
            return true;
        }
        OTDU_LOG_WARN( "custom challenge: user %u is not the sender (account "
                       "%u)\n",
                       userID, call.Session.AccountID );
        return false;
    }

    bool OnIsValid( Server &server, RPCCall &call ) {
        // Client: FUN_00883ac0 (drive-in reset / tick), answer FUN_008854a0
        const uint32_t userID = call.Request.readUInteger();
        if ( call.Request.getStatus() != 0 ) {
            return false;
        }
        ValidReply reply;
        CustomChallengeRow row;
        const int64_t now = NowSeconds();
        if ( IsSender( call, userID ) &&
             server.getDatabase().findActiveCustomChallengeOf( userID, now,
                                                               row ) ) {
            reply.bValid = true;
            reply.Popularity = row.Popularity;
            reply.Name = row.Name;
            reply.TimeLeft = TimeLeft( row, now );
            reply.Fee = row.Fee;
            reply.Reward = row.Reward;
            reply.GameType = row.GameType;
        }
        call.Reply.updateCRC( edNetRPC::ACustomChallengeIsValid() );
        reply.write( call.Reply );
        return true;
    }

    bool OnSet( Server &server, RPCCall &call ) {
        // Client: GMDriveIn upload FUN_007a08a0 (fee / reward / duration from
        // the movie); its IGE follows as the CUSTCHA upload
        SetRequest request;
        if ( !request.parse( call.Request ) ) {
            return false;
        }
        if ( !IsSender( call, request.UserID ) ) {
            return true;
        }

        const edNetConfig config = LoadServerNetConfig( server );
        const uint32_t maxFee = uint32_t( config.getInt( "DRIVEIN_MAX_FEE" ) );
        const uint32_t maxReward =
            uint32_t( config.getInt( "DRIVEIN_MAX_BASE_REWARD" ) );
        const uint32_t maxDuration =
            uint32_t( config.getInt( "DRIVEIN_MAX_DURATION" ) ) *
            kSecondsPerDay;
        if ( request.Fee > maxFee || request.Reward > maxReward ||
             request.Duration == 0u || request.Duration > maxDuration ||
             request.Name.empty() ) {
            OTDU_LOG_WARN( "e_custom_challenge_set: user %u fee %u reward %u "
                           "duration %u s out of limits (%u / %u / %u)\n",
                           request.UserID, request.Fee, request.Reward,
                           request.Duration, maxFee, maxReward, maxDuration );
            return true;
        }

        CustomChallengeRow row;
        row.CreatorID = request.UserID;
        row.Name = request.Name;
        row.Fee = request.Fee;
        row.Reward = request.Reward;
        row.GameType = request.GameType;
        row.Field4 = request.Field4;
        row.Field7 = request.Field7;
        row.CreatedAt = NowSeconds();
        row.ExpiresAt = row.CreatedAt + int64_t( request.Duration );
        const uint32_t challengeID =
            server.getDatabase().setCustomChallenge( row );
        OTDU_LOG_INFO( "e_custom_challenge_set: user %u '%s' -> challenge %u "
                       "(fee %u, reward %u, type %u, %u s)\n",
                       request.UserID, request.Name.c_str(), challengeID,
                       request.Fee, request.Reward, request.GameType,
                       request.Duration );
        return true;
    }

    bool OnClear( Server &server, RPCCall &call ) {
        // Client: GMDriveIn upload FUN_007a08a0 (replacing the own challenge)
        const uint32_t userID = call.Request.readUInteger();
        if ( call.Request.getStatus() != 0 ) {
            return false;
        }
        if ( IsSender( call, userID ) ) {
            server.getDatabase().settleExpiredCustomChallenges( NowSeconds() );
            server.getDatabase().deleteCustomChallengeOf( userID );
            DeleteStoredFile( server, CustomChallengeRequests::kFileFacility,
                              userID, kFileName );
        }
        return true;
    }

    bool OnCount( Server &server, RPCCall &call ) {
        // Client: GMDriveIn list FUN_0079cd70; the answer has no status byte
        call.Request.readUInteger();
        if ( call.Request.getStatus() != 0 ) {
            return false;
        }
        call.Reply.updateCRC( edNetRPC::ACustomChallengeCount() );
        call.Reply.writeInteger( int32_t(
            server.getDatabase().countActiveCustomChallenges( NowSeconds() ) ) );
        return true;
    }

    bool OnGetDriverInfos( Server &server, RPCCall &call ) {
        // Client: GSOnline FUN_00884b10 (GMDriveIn driver cards), answer
        // FUN_008854a0 @0x885790
        const uint32_t driverID = call.Request.readUInteger();
        if ( call.Request.getStatus() != 0 ) {
            return false;
        }
        DriverInfosReply reply;
        Account account;
        if ( server.getDatabase().findAccountByID( driverID, account ) ) {
            reply.Status = kStatusOK;
            reply.Infos.DriverID = driverID;
            strncpy( reply.Infos.pName, account.Nick.c_str(),
                     DriverInfos::kNameSize - 1u );
        }
        call.Reply.updateCRC( edNetRPC::AGetDriverInfos() );
        reply.write( call.Reply );
        return true;
    }

    bool OnList( Server &server, RPCCall &call ) {
        // Client: GMDriveIn list FUN_0079d1b0 (user, start, 10), parsed by
        // FUN_0079cea0
        call.Request.readUInteger();
        const uint32_t startAt = call.Request.readUInteger();
        const uint32_t pageSize = call.Request.readUInteger();
        if ( call.Request.getStatus() != 0 ) {
            return false;
        }

        Database &database = server.getDatabase();
        const int64_t now = NowSeconds();
        ListReply reply;
        reply.Status = kStatusOK;
        reply.Total = database.countActiveCustomChallenges( now );
        const uint32_t numRows = Min( Max( pageSize, 1u ), kListPageSize );
        for ( const CustomChallengeRow &row :
              database.listActiveCustomChallenges( now, startAt, numRows ) ) {
            ListRecord record;
            record.CreatorID = row.CreatorID;
            record.TimeLeft = TimeLeft( row, now );
            record.Fee = row.Fee;
            record.Reward = row.Reward;
            record.BestScore = row.BestScore;
            record.BestDriverID = row.BestUserID;
            record.Name = row.Name;
            record.BestCarID = row.BestCarID;
            record.GameType = row.GameType;
            record.ChallengeID = row.ID;
            record.Popularity = row.Popularity;
            // OpenTDU: xuid = user id (as the friends service)
            record.CreatorXUID = row.CreatorID;
            record.BestDriverXUID = row.BestUserID;
            reply.Records.push_back( record );
        }
        call.Reply.updateCRC( edNetRPC::ACustomChallengeList() );
        reply.write( call.Reply );
        return true;
    }

    bool OnParticipate( Server &server, RPCCall &call ) {
        // Client: GMMission start FUN_00740c86 (after the fee is paid)
        const uint32_t userID = call.Request.readUInteger();
        const uint32_t challengeID = call.Request.readUInteger();
        if ( call.Request.getStatus() != 0 ) {
            return false;
        }
        CustomChallengeRow row;
        if ( IsSender( call, userID ) &&
             server.getDatabase().findActiveCustomChallenge(
                 challengeID, NowSeconds(), row ) ) {
            server.getDatabase().addCustomChallengeParticipation( challengeID );
        }
        return true;
    }

    // a_custom_challenge_settime / _setcp status as GMMission FUN_0073d690
    // reads it: 1 = new champion, 2 = challenge over (no retry), else the run
    // did not beat the best score
    static constexpr uint8_t kStatusNewBest = 1u;
    static constexpr uint8_t kStatusExpired = 2u;
    static constexpr uint8_t kStatusNotBest = 0u;

    void WriteTimeReply( Server &server,
                         RPCCall &call,
                         const uint16_t replyID,
                         const uint32_t challengeID,
                         const uint8_t status ) {
        TimeReply reply;
        reply.Status = status;
        CustomChallengeRow row;
        if ( server.getDatabase().findActiveCustomChallenge(
                 challengeID, NowSeconds(), row ) ) {
            reply.BestScore = row.BestScore;
            reply.BestDriverID = row.BestUserID;
        }
        call.Reply.updateCRC( replyID );
        reply.write( call.Reply );
    }

    uint8_t SubmitScore( Server &server,
                         const RPCCall &call,
                         const uint32_t userID,
                         const uint32_t challengeID,
                         const uint32_t score,
                         const uint32_t carID,
                         bool *pOutImproved = nullptr ) {
        if ( pOutImproved != nullptr ) {
            *pOutImproved = false;
        }
        CustomChallengeRow row;
        if ( !server.getDatabase().findActiveCustomChallenge(
                 challengeID, NowSeconds(), row ) ) {
            return kStatusExpired;
        }
        bool bNewBest = false;
        if ( score == 0u || !IsSender( call, userID ) ||
             !server.getDatabase().submitCustomChallengeScore(
                 challengeID, userID, score, carID,
                 IsLowerScoreBetter( row.GameType ), pOutImproved,
                 &bNewBest ) ) {
            return kStatusNotBest;
        }
        return bNewBest ? kStatusNewBest : kStatusNotBest;
    }

    bool OnSetTime( Server &server, RPCCall &call ) {
        // Client: GMMission results FUN_00732533
        TimeRequest request;
        if ( !request.parse( call.Request ) ) {
            return false;
        }
        const uint8_t status =
            SubmitScore( server, call, request.UserID, request.ChallengeID,
                         request.Score, request.CarID );
        WriteTimeReply( server, call, edNetRPC::ACustomChallengeSetTime(),
                        request.ChallengeID, status );
        return true;
    }

    bool OnSetCheckpoints( Server &server, RPCCall &call ) {
        // Client: GMMission results FUN_00732454 / FUN_007324a5 (time attack /
        // race with a race HUD: the only score these events send)
        CheckpointsRequest request;
        if ( !request.parse( call.Request ) ) {
            return false;
        }
        bool bImproved = false;
        const uint8_t status =
            SubmitScore( server, call, request.UserID, request.ChallengeID,
                         request.Score, request.CarID, &bImproved );
        if ( bImproved ) {
            server.getDatabase().setCustomChallengeCheckpoints(
                request.ChallengeID, request.UserID,
                std::vector<uint32_t>( std::begin( request.Checkpoints ),
                                       std::end( request.Checkpoints ) ) );
        }
        WriteTimeReply( server, call, edNetRPC::ACustomChallengeSetCP(),
                        request.ChallengeID, status );
        return true;
    }

    bool OnRequestCheckpoints( Server &server, RPCCall &call ) {
        // Client: GMMission FUN_00740fb3 / FUN_00741556: the best driver's
        // checkpoint times, read into DriveInData +0x7c
        call.Request.readUInteger();
        const uint32_t challengeID = call.Request.readUInteger();
        if ( call.Request.getStatus() != 0 ) {
            return false;
        }
        call.Reply.updateCRC( edNetRPC::ACustomChallengeRequestCP() );
        CustomChallengeRow row;
        if ( !server.getDatabase().findActiveCustomChallenge(
                 challengeID, NowSeconds(), row ) ||
             row.BestUserID == 0u ) {
            return true;
        }
        const std::vector<uint32_t> times =
            server.getDatabase().getCustomChallengeCheckpoints( challengeID,
                                                                row.BestUserID );
        for ( size_t i = 0; i < times.size() && i < kMaxCheckpoints; i++ ) {
            call.Reply.writeInteger( int32_t( times[i] ) );
        }
        return true;
    }

    bool OnCheck( Server &server, RPCCall &call ) {
        // Client: GSOnline tick FUN_0087be70 every GR_DELAY_CUSTOMCHA, records
        // turned into mails + money by FUN_00887240
        const uint32_t userID = call.Request.readUInteger();
        if ( call.Request.getStatus() != 0 ) {
            return false;
        }
        call.Reply.updateCRC( edNetRPC::ACustomChallengeCheck() );
        if ( !IsSender( call, userID ) ) {
            return true;
        }
        Database &database = server.getDatabase();
        database.settleExpiredCustomChallenges( NowSeconds() );
        for ( const CustomChallengePayout &payout :
              database.takeCustomChallengePayouts( userID ) ) {
            CheckRecord record;
            record.Kind = payout.Kind;
            record.Field1 = payout.ChallengeID;
            record.Field2 = payout.BestScore;
            record.Field4 = payout.Amount;
            record.Field5 = payout.Plays + 1u;
            record.Text = payout.Name;
            record.write( call.Reply );
        }
        return true;
    }
} // namespace

void RegisterCustomChallengeRequests( Server &server, ActionService &actions ) {
    struct Entry {
        uint16_t ID;
        const char *pName;
        bool ( *pHandler )( Server &, RPCCall & );
    };
    const Entry entries[] = {
        {edNetRPC::RCustomChallengeIsValid(),
         "Database::r_custom_challenge_is_valid",                            OnIsValid           },
        { edNetRPC::ECustomChallengeSet(),         "Database::e_custom_challenge_set",
         OnSet                                                                                   },
        { edNetRPC::ECustomChallengeClear(),       "Database::e_custom_challenge_clear",
         OnClear                                                                                 },
        { edNetRPC::RCustomChallengeCount(),       "Database::r_custom_challenge_count",
         OnCount                                                                                 },
        { edNetRPC::RCustomChallengeList(),        "Database::r_custom_challenge_list",
         OnList                                                                                  },
        { edNetRPC::ECustomChallengeParticipate(),
         "Database::e_custom_challenge_participate",                         OnParticipate       },
        { edNetRPC::RCustomChallengeSetTime(),
         "Database::r_custom_challenge_settime",                             OnSetTime           },
        { edNetRPC::RCustomChallengeSetCP(),       "Database::r_custom_challenge_setcp",
         OnSetCheckpoints                                                                        },
        { edNetRPC::RCustomChallengeRequestCP(),
         "Database::r_custom_challenge_requestcp",                           OnRequestCheckpoints},
        { edNetRPC::RGetDriverInfos(), "Database::r_getdriverinfos", OnGetDriverInfos },
    };
    for ( const Entry &entry : entries ) {
        auto pHandler = entry.pHandler;
        actions.registerRPC( entry.ID, entry.pName,
                             [&server, pHandler]( RPCCall &call ) {
                                 return pHandler( server, call );
                             } );
    }
    actions.registerRPC( edNetRPC::RCustomChallengeCheck(),
                         "Database::r_custom_challenge_check",
                         [&server]( RPCCall &call ) {
                             return OnCheck( server, call );
                         } );
}
