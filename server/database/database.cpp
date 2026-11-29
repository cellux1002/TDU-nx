#include "shared.h"
#include "database.h"

#include "core/hash/sha256.h"
#include "online/net/ed_net_custom_challenge.h"

#include <sqlite3.h>

#include <algorithm>
#include <cstring>

namespace {
    // RAII wrapper around a prepared statement.
    class Statement {
    public:
        Statement( sqlite3 *pDatabase, const char *pSQL )
            : pStatement( nullptr ) {
            if ( sqlite3_prepare_v2( pDatabase, pSQL, -1, &pStatement,
                                     nullptr ) != SQLITE_OK ) {
                OTDU_LOG_ERROR( "SQL prepare failed (%s): %s\n",
                                sqlite3_errmsg( pDatabase ), pSQL );
                pStatement = nullptr;
            }
        }
        ~Statement() { sqlite3_finalize( pStatement ); }

        inline bool isValid() const { return pStatement != nullptr; }
        inline sqlite3_stmt *get() const { return pStatement; }

        void bind( const int32_t index, const std::string &value ) {
            sqlite3_bind_text( pStatement, index, value.c_str(),
                               int32_t( value.size() ), SQLITE_TRANSIENT );
        }
        void bind( const int32_t index, const int64_t value ) {
            sqlite3_bind_int64( pStatement, index, value );
        }
        void
        bindBlob( const int32_t index, const void *pData, const int32_t size ) {
            sqlite3_bind_blob( pStatement, index, pData, size,
                               SQLITE_TRANSIENT );
        }

        std::string columnText( const int32_t index ) const {
            const unsigned char *pText =
                sqlite3_column_text( pStatement, index );
            return pText != nullptr ? reinterpret_cast<const char *>( pText )
                                    : "";
        }

    private:
        sqlite3_stmt *pStatement;
    };

    void ReadAccount( const Statement &statement, Account &outAccount ) {
        outAccount.ID = uint32_t( sqlite3_column_int64( statement.get(), 0 ) );
        outAccount.Nick = statement.columnText( 1 );
        outAccount.Email = statement.columnText( 2 );
        outAccount.PasswordHash = statement.columnText( 3 );
        outAccount.PasswordSalt = statement.columnText( 4 );
    }
} // namespace

Database::Database() : pDatabase( nullptr ) {}

Database::~Database() { close(); }

bool Database::open( const char *pPath ) {
    close();

    if ( sqlite3_open( pPath, &pDatabase ) != SQLITE_OK ) {
        OTDU_LOG_ERROR( "Failed to open database '%s' (%s)\n", pPath,
                        sqlite3_errmsg( pDatabase ) );
        close();
        return false;
    }

    execute( "PRAGMA journal_mode=WAL;" );
    execute( "PRAGMA foreign_keys=ON;" );
    return migrate();
}

void Database::close() {
    if ( pDatabase != nullptr ) {
        sqlite3_close( pDatabase );
        pDatabase = nullptr;
    }
}

bool Database::execute( const char *pSQL ) {
    char *pError = nullptr;
    if ( sqlite3_exec( pDatabase, pSQL, nullptr, nullptr, &pError ) !=
         SQLITE_OK ) {
        OTDU_LOG_ERROR( "SQL error (%s): %s\n",
                        pError != nullptr ? pError : "?", pSQL );
        sqlite3_free( pError );
        return false;
    }
    return true;
}

bool Database::migrate() {
    // Account ids start at 1: 0 means "no profile" on the client.
    return execute( "CREATE TABLE IF NOT EXISTS ratings ("
                    "  type INTEGER NOT NULL,"
                    "  user_id INTEGER NOT NULL,"
                    "  nick TEXT NOT NULL,"
                    "  country INTEGER NOT NULL DEFAULT 0,"
                    "  level INTEGER NOT NULL DEFAULT 0,"
                    "  rating INTEGER NOT NULL,"
                    "  races INTEGER NOT NULL DEFAULT 0,"
                    "  updated_at INTEGER NOT NULL DEFAULT (strftime('%s')),"
                    "  PRIMARY KEY (type, user_id)"
                    ");" ) &&
           execute( "CREATE TABLE IF NOT EXISTS solo_scores ("
                    "  spot INTEGER NOT NULL,"
                    "  user_id INTEGER NOT NULL,"
                    "  theme INTEGER NOT NULL,"
                    "  nick TEXT NOT NULL,"
                    "  region INTEGER NOT NULL DEFAULT 0,"
                    "  level INTEGER NOT NULL DEFAULT 0,"
                    "  score INTEGER NOT NULL,"
                    "  car_id INTEGER NOT NULL DEFAULT 0,"
                    "  updated_at INTEGER NOT NULL DEFAULT (strftime('%s')),"
                    "  PRIMARY KEY (spot, user_id)"
                    ");" ) &&
           execute( "CREATE TABLE IF NOT EXISTS accounts ("
                    "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
                    "  nick TEXT NOT NULL UNIQUE COLLATE NOCASE,"
                    "  email TEXT NOT NULL DEFAULT '',"
                    "  password_hash TEXT NOT NULL,"
                    "  password_salt TEXT NOT NULL,"
                    "  cdkey_hash TEXT NOT NULL DEFAULT '',"
                    "  created_at INTEGER NOT NULL DEFAULT (strftime('%s')),"
                    "  last_login_at INTEGER"
                    ");" ) &&
           // user_a < user_b
           execute( "CREATE TABLE IF NOT EXISTS friendships ("
                    "  user_a INTEGER NOT NULL,"
                    "  user_b INTEGER NOT NULL,"
                    "  created_at INTEGER NOT NULL DEFAULT (strftime('%s')),"
                    "  PRIMARY KEY (user_a, user_b)"
                    ");" ) &&
           execute( "CREATE TABLE IF NOT EXISTS friend_requests ("
                    "  from_user INTEGER NOT NULL,"
                    "  to_user INTEGER NOT NULL,"
                    "  created_at INTEGER NOT NULL DEFAULT (strftime('%s')),"
                    "  PRIMARY KEY (from_user, to_user)"
                    ");" ) &&
           // state = edNetEbay::eCheckStatus; bid ids start at 1 (0 = none
           // and ~0 = pending on the client)
           execute( "CREATE TABLE IF NOT EXISTS ebay_listings ("
                    "  bid_id INTEGER PRIMARY KEY AUTOINCREMENT,"
                    "  seller INTEGER NOT NULL,"
                    "  buyer INTEGER NOT NULL DEFAULT 0,"
                    "  config_id INTEGER NOT NULL,"
                    "  paint INTEGER NOT NULL,"
                    "  rim INTEGER NOT NULL,"
                    "  interior INTEGER NOT NULL,"
                    "  pack INTEGER NOT NULL,"
                    "  paint_type INTEGER NOT NULL,"
                    "  colors BLOB NOT NULL,"
                    "  odometer REAL NOT NULL,"
                    "  price INTEGER NOT NULL,"
                    "  created_at INTEGER NOT NULL DEFAULT (strftime('%s')),"
                    "  expires_at INTEGER NOT NULL,"
                    "  sold_at INTEGER NOT NULL DEFAULT 0,"
                    "  state INTEGER NOT NULL DEFAULT 1,"
                    "  brand INTEGER NOT NULL DEFAULT 0,"
                    "  is_bike INTEGER NOT NULL DEFAULT 0,"
                    "  grp TEXT NOT NULL DEFAULT '',"
                    "  name TEXT NOT NULL DEFAULT '',"
                    "  level INTEGER NOT NULL DEFAULT 1"
                    ");" ) &&
           execute( "CREATE INDEX IF NOT EXISTS ebay_listings_state ON "
                    "ebay_listings (state);" ) &&
           execute( "CREATE INDEX IF NOT EXISTS ebay_listings_seller ON "
                    "ebay_listings (seller);" ) &&
           execute( "CREATE INDEX IF NOT EXISTS ebay_listings_buyer ON "
                    "ebay_listings (buyer);" ) &&
           // Params = "name\tvalue" lines (edNetNews::LocalizedText::Params)
           execute( "CREATE TABLE IF NOT EXISTS news ("
                    "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
                    "  kind INTEGER NOT NULL DEFAULT 0,"
                    "  sub_kind INTEGER NOT NULL DEFAULT 0,"
                    "  target_user INTEGER NOT NULL DEFAULT 0,"
                    "  target_team INTEGER NOT NULL DEFAULT 0,"
                    "  language INTEGER NOT NULL DEFAULT 0,"
                    "  date INTEGER NOT NULL DEFAULT 0,"
                    "  sender_id INTEGER NOT NULL DEFAULT 0,"
                    "  sender_name TEXT NOT NULL DEFAULT '',"
                    "  title_hash INTEGER NOT NULL DEFAULT 0,"
                    "  title TEXT NOT NULL DEFAULT '',"
                    "  title_params TEXT NOT NULL DEFAULT '',"
                    "  text_hash INTEGER NOT NULL DEFAULT 0,"
                    "  text TEXT NOT NULL DEFAULT '',"
                    "  text_params TEXT NOT NULL DEFAULT '',"
                    "  line0 TEXT NOT NULL DEFAULT '',"
                    "  line1 TEXT NOT NULL DEFAULT '',"
                    "  spot INTEGER NOT NULL DEFAULT 0,"
                    "  club_name TEXT NOT NULL DEFAULT '',"
                    "  team_id INTEGER NOT NULL DEFAULT 0,"
                    "  created_at INTEGER NOT NULL DEFAULT (strftime('%s')),"
                    "  expires_at INTEGER NOT NULL DEFAULT 0"
                    ");" ) &&
           // edNetTeam::TeamDetails; team ids start at 1 (0 = no club)
           execute( "CREATE TABLE IF NOT EXISTS teams ("
                    "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
                    "  name TEXT NOT NULL UNIQUE COLLATE NOCASE,"
                    "  description TEXT NOT NULL DEFAULT '',"
                    "  text2 TEXT NOT NULL DEFAULT '',"
                    "  text3 TEXT NOT NULL DEFAULT '',"
                    "  reputation INTEGER NOT NULL DEFAULT 0,"
                    "  level INTEGER NOT NULL DEFAULT 0,"
                    "  field5c INTEGER NOT NULL DEFAULT 0,"
                    "  field60 INTEGER NOT NULL DEFAULT 0,"
                    "  spot INTEGER NOT NULL DEFAULT 0,"
                    "  created_at INTEGER NOT NULL DEFAULT (strftime('%s'))"
                    ");" ) &&
           // edNetTeam::TeamMemberDetails, one team per user
           execute( "CREATE TABLE IF NOT EXISTS team_members ("
                    "  user_id INTEGER PRIMARY KEY,"
                    "  team_id INTEGER NOT NULL,"
                    "  field08 INTEGER NOT NULL DEFAULT 0,"
                    "  nick TEXT NOT NULL DEFAULT '',"
                    "  text2 TEXT NOT NULL DEFAULT '',"
                    "  field30 INTEGER NOT NULL DEFAULT 0,"
                    "  field34 INTEGER NOT NULL DEFAULT 0,"
                    "  rights INTEGER NOT NULL DEFAULT 1,"
                    "  field3c INTEGER NOT NULL DEFAULT 0,"
                    "  field40 INTEGER NOT NULL DEFAULT 0,"
                    "  joined_at INTEGER NOT NULL DEFAULT (strftime('%s'))"
                    ");" ) &&
           execute( "CREATE INDEX IF NOT EXISTS team_members_team ON "
                    "team_members (team_id);" ) &&
           // Stats::r_stats_team_set_score / r_stats_member_set_score
           execute( "CREATE TABLE IF NOT EXISTS club_team_scores ("
                    "  team_id INTEGER PRIMARY KEY,"
                    "  score INTEGER NOT NULL,"
                    "  level INTEGER NOT NULL DEFAULT 0,"
                    "  region INTEGER NOT NULL DEFAULT 0,"
                    "  updated_at INTEGER NOT NULL DEFAULT (strftime('%s'))"
                    ");" ) &&
           execute( "CREATE TABLE IF NOT EXISTS club_member_scores ("
                    "  user_id INTEGER PRIMARY KEY,"
                    "  team_id INTEGER NOT NULL,"
                    "  score INTEGER NOT NULL,"
                    "  level INTEGER NOT NULL DEFAULT 0,"
                    "  updated_at INTEGER NOT NULL DEFAULT (strftime('%s'))"
                    ");" ) &&
           // Drive-in: one challenge per creator, its IGE is the creator's
           // CUSTCHA file in the ResourceORB store
           execute( "CREATE TABLE IF NOT EXISTS custom_challenges ("
                    "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
                    "  creator_id INTEGER NOT NULL UNIQUE,"
                    "  name TEXT NOT NULL DEFAULT '',"
                    "  fee INTEGER NOT NULL DEFAULT 0,"
                    "  reward INTEGER NOT NULL DEFAULT 0,"
                    "  game_type INTEGER NOT NULL DEFAULT 0,"
                    "  field4 INTEGER NOT NULL DEFAULT 0,"
                    "  field7 INTEGER NOT NULL DEFAULT 0,"
                    "  created_at INTEGER NOT NULL,"
                    "  expires_at INTEGER NOT NULL,"
                    "  popularity INTEGER NOT NULL DEFAULT 0,"
                    "  best_score INTEGER NOT NULL DEFAULT 0,"
                    "  best_user INTEGER NOT NULL DEFAULT 0,"
                    "  best_car INTEGER NOT NULL DEFAULT 0"
                    ");" ) &&
           execute( "CREATE TABLE IF NOT EXISTS custom_challenge_results ("
                    "  challenge_id INTEGER NOT NULL,"
                    "  user_id INTEGER NOT NULL,"
                    "  score INTEGER NOT NULL DEFAULT 0,"
                    "  car_id INTEGER NOT NULL DEFAULT 0,"
                    "  checkpoints BLOB,"
                    "  updated_at INTEGER NOT NULL DEFAULT (strftime('%s')),"
                    "  PRIMARY KEY (challenge_id, user_id)"
                    ");" ) &&
           // Last e_user_statistics_update_v2 summary of each account
           execute( "CREATE TABLE IF NOT EXISTS user_statistics ("
                    "  user_id INTEGER PRIMARY KEY,"
                    "  level INTEGER NOT NULL DEFAULT 0,"
                    "  car_id INTEGER NOT NULL DEFAULT 0,"
                    "  extra_datas BLOB,"
                    "  updated_at INTEGER NOT NULL DEFAULT (strftime('%s'))"
                    ");" ) &&
           execute( "CREATE TABLE IF NOT EXISTS custom_challenge_settlements ("
                    "  challenge_id INTEGER PRIMARY KEY"
                    ");" ) &&
           execute( "CREATE TABLE IF NOT EXISTS custom_challenge_payouts ("
                    "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
                    "  user_id INTEGER NOT NULL,"
                    "  kind INTEGER NOT NULL,"
                    "  challenge_id INTEGER NOT NULL,"
                    "  best_score INTEGER NOT NULL DEFAULT 0,"
                    "  amount INTEGER NOT NULL DEFAULT 0,"
                    "  plays INTEGER NOT NULL DEFAULT 0,"
                    "  name TEXT NOT NULL DEFAULT ''"
                    ");" );
}

bool Database::findAccountByNick( const std::string &nick,
                                  Account &outAccount ) {
    Statement statement( pDatabase,
                         "SELECT id, nick, email, password_hash, "
                         "password_salt FROM accounts WHERE nick = ?1;" );
    if ( !statement.isValid() ) {
        return false;
    }
    statement.bind( 1, nick );
    if ( sqlite3_step( statement.get() ) != SQLITE_ROW ) {
        return false;
    }
    ReadAccount( statement, outAccount );
    return true;
}

bool Database::findAccountByID( const uint32_t id, Account &outAccount ) {
    Statement statement( pDatabase,
                         "SELECT id, nick, email, password_hash, "
                         "password_salt FROM accounts WHERE id = ?1;" );
    if ( !statement.isValid() ) {
        return false;
    }
    statement.bind( 1, int64_t( id ) );
    if ( sqlite3_step( statement.get() ) != SQLITE_ROW ) {
        return false;
    }
    ReadAccount( statement, outAccount );
    return true;
}

bool Database::createAccount( const std::string &nick,
                              const std::string &email,
                              const std::string &password,
                              const std::string &cdKey,
                              Account &outAccount ) {
    const std::string salt = GenerateSaltHex();
    const std::string hash = HashPassword( password, salt );
    const SHA256Digest_t cdKeyDigest = SHA256( cdKey.data(), cdKey.size() );

    Statement statement(
        pDatabase, "INSERT INTO accounts (nick, email, password_hash, "
                   "password_salt, cdkey_hash) VALUES (?1, ?2, ?3, ?4, ?5);" );
    if ( !statement.isValid() ) {
        return false;
    }
    statement.bind( 1, nick );
    statement.bind( 2, email );
    statement.bind( 3, hash );
    statement.bind( 4, salt );
    statement.bind( 5, ToHexString( cdKeyDigest.data(), cdKeyDigest.size() ) );
    if ( sqlite3_step( statement.get() ) != SQLITE_DONE ) {
        return false;
    }

    outAccount.ID = uint32_t( sqlite3_last_insert_rowid( pDatabase ) );
    outAccount.Nick = nick;
    outAccount.Email = email;
    outAccount.PasswordHash = hash;
    outAccount.PasswordSalt = salt;
    return true;
}

void Database::touchAccountLogin( const uint32_t id ) {
    Statement statement( pDatabase, "UPDATE accounts SET last_login_at = "
                                    "strftime('%s') WHERE id = ?1;" );
    if ( statement.isValid() ) {
        statement.bind( 1, int64_t( id ) );
        sqlite3_step( statement.get() );
    }
}

static LeaderboardRow ReadRatingRow( Statement &statement ) {
    LeaderboardRow row;
    row.Rank = sqlite3_column_int( statement.get(), 0 );
    row.UserID = uint32_t( sqlite3_column_int64( statement.get(), 1 ) );
    row.Nick = statement.columnText( 2 );
    row.Country = sqlite3_column_int( statement.get(), 3 );
    row.Level = sqlite3_column_int( statement.get(), 4 );
    row.Score = int32_t( sqlite3_column_int64( statement.get(), 5 ) );
    row.CarID = sqlite3_column_int( statement.get(), 6 );
    return row;
}

static const char *GetSoloOrder( const bool bLowerIsBetter ) {
    return bLowerIsBetter ? "score ASC, updated_at ASC"
                          : "score DESC, updated_at ASC";
}

bool Database::submitSoloScore( const SoloScore &score,
                                const bool bLowerIsBetter ) {
    const std::string sql =
        std::string( "INSERT INTO solo_scores (spot, user_id, theme, nick, "
                     "region, level, score, car_id) VALUES (?1, ?2, ?3, ?4, "
                     "?5, ?6, ?7, ?8) ON CONFLICT (spot, user_id) DO UPDATE "
                     "SET theme = excluded.theme, nick = excluded.nick, "
                     "region = excluded.region, level = excluded.level, "
                     "score = excluded.score, car_id = excluded.car_id, "
                     "updated_at = strftime('%s') WHERE excluded.score " ) +
        ( bLowerIsBetter ? "<" : ">" ) + " solo_scores.score;";
    Statement statement( pDatabase, sql.c_str() );
    if ( !statement.isValid() ) {
        return false;
    }
    statement.bind( 1, int64_t( score.SpotHashcode ) );
    statement.bind( 2, int64_t( score.UserID ) );
    statement.bind( 3, int64_t( score.Theme ) );
    statement.bind( 4, score.Nick );
    statement.bind( 5, int64_t( score.Region ) );
    statement.bind( 6, int64_t( score.Level ) );
    statement.bind( 7, int64_t( score.Score ) );
    statement.bind( 8, int64_t( score.CarID ) );
    if ( sqlite3_step( statement.get() ) != SQLITE_DONE ) {
        return false;
    }
    return sqlite3_changes( pDatabase ) > 0;
}

bool Database::findSoloTheme( const uint64_t spotHashcode, uint8_t &outTheme ) {
    Statement statement(
        pDatabase, "SELECT theme FROM solo_scores WHERE spot = ?1 LIMIT 1;" );
    if ( !statement.isValid() ) {
        return false;
    }
    statement.bind( 1, int64_t( spotHashcode ) );
    if ( sqlite3_step( statement.get() ) != SQLITE_ROW ) {
        return false;
    }
    outTheme = uint8_t( sqlite3_column_int( statement.get(), 0 ) );
    return true;
}

std::vector<LeaderboardRow>
Database::readSoloByRank( const uint64_t spotHashcode,
                          const bool bLowerIsBetter,
                          const int32_t startRank,
                          const int32_t numRows ) {
    std::vector<LeaderboardRow> rows;
    const std::string sql =
        std::string(
            "SELECT rank, user_id, nick, region, level, car_id, score FROM "
            "(SELECT ROW_NUMBER() OVER (ORDER BY " ) +
        GetSoloOrder( bLowerIsBetter ) +
        ") AS rank, user_id, nick, region, level, car_id, score FROM "
        "solo_scores "
        "WHERE spot = ?1) WHERE rank >= ?2 ORDER BY rank LIMIT ?3;";
    Statement statement( pDatabase, sql.c_str() );
    if ( !statement.isValid() ) {
        return rows;
    }
    statement.bind( 1, int64_t( spotHashcode ) );
    statement.bind( 2, int64_t( startRank < 1 ? 1 : startRank ) );
    statement.bind( 3, int64_t( numRows ) );
    while ( sqlite3_step( statement.get() ) == SQLITE_ROW ) {
        LeaderboardRow row;
        row.Rank = sqlite3_column_int( statement.get(), 0 );
        row.UserID = uint32_t( sqlite3_column_int64( statement.get(), 1 ) );
        row.Nick = statement.columnText( 2 );
        row.Country = sqlite3_column_int( statement.get(), 3 );
        row.Level = sqlite3_column_int( statement.get(), 4 );
        row.CarID = sqlite3_column_int( statement.get(), 5 );
        row.Score = sqlite3_column_int( statement.get(), 6 );
        rows.push_back( row );
    }
    return rows;
}

int32_t Database::findSoloRank( const uint64_t spotHashcode,
                                const bool bLowerIsBetter,
                                const uint32_t userID ) {
    const std::string sql =
        std::string( "SELECT rank FROM (SELECT ROW_NUMBER() OVER (ORDER BY " ) +
        GetSoloOrder( bLowerIsBetter ) +
        ") AS rank, user_id FROM solo_scores WHERE spot = ?1) WHERE user_id = "
        "?2;";
    Statement statement( pDatabase, sql.c_str() );
    if ( !statement.isValid() ) {
        return 0;
    }
    statement.bind( 1, int64_t( spotHashcode ) );
    statement.bind( 2, int64_t( userID ) );
    if ( sqlite3_step( statement.get() ) != SQLITE_ROW ) {
        return 0;
    }
    return sqlite3_column_int( statement.get(), 0 );
}

static std::string GlobalFilterSQL( const RatingFilter &filter ) {
    std::string sql;
    if ( filter.bCountry ) {
        sql += " AND country = " + std::to_string( filter.Country );
    }
    if ( filter.bLevel ) {
        sql += " AND level = " + std::to_string( filter.Level );
    }
    return sql;
}

int64_t Database::getRating( const uint8_t type, const uint32_t userID ) {
    Statement statement(
        pDatabase,
        "SELECT rating FROM ratings WHERE type = ?1 AND user_id = ?2;" );
    if ( !statement.isValid() ) {
        return kDefaultRating;
    }
    statement.bind( 1, int64_t( type ) );
    statement.bind( 2, int64_t( userID ) );
    if ( sqlite3_step( statement.get() ) != SQLITE_ROW ) {
        return kDefaultRating;
    }
    return sqlite3_column_int64( statement.get(), 0 );
}

bool Database::setRating( const uint8_t type,
                          const RatingEntry &entry,
                          const int64_t rating ) {
    Statement statement(
        pDatabase,
        "INSERT INTO ratings (type, user_id, nick, country, level, rating, "
        "races) VALUES (?1, ?2, ?3, ?4, ?5, ?6, 1) ON CONFLICT (type, user_id) "
        "DO UPDATE SET nick = excluded.nick, country = excluded.country, "
        "level = excluded.level, rating = excluded.rating, races = races + 1, "
        "updated_at = strftime('%s');" );
    if ( !statement.isValid() ) {
        return false;
    }
    statement.bind( 1, int64_t( type ) );
    statement.bind( 2, int64_t( entry.UserID ) );
    statement.bind( 3, entry.Nick );
    statement.bind( 4, int64_t( entry.Country ) );
    statement.bind( 5, int64_t( entry.Level ) );
    statement.bind( 6, rating );
    return sqlite3_step( statement.get() ) == SQLITE_DONE;
}

std::vector<LeaderboardRow>
Database::readRatingsByRank( const uint8_t type,
                             const RatingFilter &filter,
                             const int32_t startRank,
                             const int32_t numRows ) {
    std::vector<LeaderboardRow> rows;
    const std::string sql =
        "SELECT rank, user_id, nick, country, level, rating, races FROM "
        "(SELECT ROW_NUMBER() OVER (ORDER BY rating DESC, updated_at ASC) AS "
        "rank, user_id, nick, country, level, rating, races FROM ratings WHERE "
        "type = ?1" +
        GlobalFilterSQL( filter ) +
        ") WHERE rank >= ?2 ORDER BY rank LIMIT ?3;";
    Statement statement( pDatabase, sql.c_str() );
    if ( !statement.isValid() ) {
        return rows;
    }
    statement.bind( 1, int64_t( type ) );
    statement.bind( 2, int64_t( startRank < 1 ? 1 : startRank ) );
    statement.bind( 3, int64_t( numRows ) );
    while ( sqlite3_step( statement.get() ) == SQLITE_ROW ) {
        rows.push_back( ReadRatingRow( statement ) );
    }
    return rows;
}

int32_t Database::findRatingRank( const uint8_t type,
                                  const RatingFilter &filter,
                                  const uint32_t userID ) {
    const std::string sql =
        "SELECT rank FROM (SELECT ROW_NUMBER() OVER (ORDER BY rating DESC, "
        "updated_at ASC) AS rank, user_id FROM ratings WHERE type = ?1" +
        GlobalFilterSQL( filter ) + ") WHERE user_id = ?2;";
    Statement statement( pDatabase, sql.c_str() );
    if ( !statement.isValid() ) {
        return 0;
    }
    statement.bind( 1, int64_t( type ) );
    statement.bind( 2, int64_t( userID ) );
    if ( sqlite3_step( statement.get() ) != SQLITE_ROW ) {
        return 0;
    }
    return sqlite3_column_int( statement.get(), 0 );
}

std::vector<LeaderboardRow>
Database::readRatingsByUsers( const uint8_t type,
                              const std::vector<uint32_t> &userIDs ) {
    std::vector<LeaderboardRow> rows;
    const RatingFilter noFilter;
    for ( const uint32_t userID : userIDs ) {
        const std::string sql =
            "SELECT rank, user_id, nick, country, level, rating, races FROM "
            "(SELECT ROW_NUMBER() OVER (ORDER BY rating DESC, updated_at ASC) "
            "AS rank, user_id, nick, country, level, rating, races FROM "
            "ratings WHERE type = ?1) WHERE user_id = ?2;";
        Statement statement( pDatabase, sql.c_str() );
        if ( !statement.isValid() ) {
            continue;
        }
        statement.bind( 1, int64_t( type ) );
        statement.bind( 2, int64_t( userID ) );
        if ( sqlite3_step( statement.get() ) == SQLITE_ROW ) {
            rows.push_back( ReadRatingRow( statement ) );
        }
    }
    return rows;
}

static std::string GetSoloAggregateSource( const bool bLowerIsBetter,
                                           const RatingFilter &filter ) {
    return std::string(
               "(SELECT ROW_NUMBER() OVER (ORDER BY races DESC, rating " ) +
           ( bLowerIsBetter ? "ASC" : "DESC" ) +
           ", updated_at ASC) AS rank, user_id, nick, country, level, rating, "
           "races FROM (SELECT user_id, MAX(nick) AS nick, MAX(region) AS "
           "country, MAX(level) AS level, SUM(score) AS rating, COUNT(*) AS "
           "races, MAX(updated_at) AS updated_at FROM solo_scores WHERE theme "
           "= "
           "?1 GROUP BY user_id) WHERE 1 = 1" +
           GlobalFilterSQL( filter ) + ")";
}

std::vector<LeaderboardRow>
Database::readSoloTotalsByRank( const uint8_t theme,
                                const bool bLowerIsBetter,
                                const RatingFilter &filter,
                                const int32_t startRank,
                                const int32_t numRows ) {
    std::vector<LeaderboardRow> rows;
    const std::string sql =
        "SELECT rank, user_id, nick, country, level, rating, races FROM " +
        GetSoloAggregateSource( bLowerIsBetter, filter ) +
        " WHERE rank >= ?2 ORDER BY rank LIMIT ?3;";
    Statement statement( pDatabase, sql.c_str() );
    if ( !statement.isValid() ) {
        return rows;
    }
    statement.bind( 1, int64_t( theme ) );
    statement.bind( 2, int64_t( startRank < 1 ? 1 : startRank ) );
    statement.bind( 3, int64_t( numRows ) );
    while ( sqlite3_step( statement.get() ) == SQLITE_ROW ) {
        rows.push_back( ReadRatingRow( statement ) );
    }
    return rows;
}

int32_t Database::findSoloTotalsRank( const uint8_t theme,
                                      const bool bLowerIsBetter,
                                      const RatingFilter &filter,
                                      const uint32_t userID ) {
    const std::string sql = "SELECT rank FROM " +
                            GetSoloAggregateSource( bLowerIsBetter, filter ) +
                            " WHERE user_id = ?2;";
    Statement statement( pDatabase, sql.c_str() );
    if ( !statement.isValid() ) {
        return 0;
    }
    statement.bind( 1, int64_t( theme ) );
    statement.bind( 2, int64_t( userID ) );
    if ( sqlite3_step( statement.get() ) != SQLITE_ROW ) {
        return 0;
    }
    return sqlite3_column_int( statement.get(), 0 );
}

std::vector<LeaderboardRow>
Database::readSoloTotalsByUsers( const uint8_t theme,
                                 const bool bLowerIsBetter,
                                 const std::vector<uint32_t> &userIDs ) {
    std::vector<LeaderboardRow> rows;
    const RatingFilter noFilter;
    const std::string sql =
        "SELECT rank, user_id, nick, country, level, rating, races FROM " +
        GetSoloAggregateSource( bLowerIsBetter, noFilter ) +
        " WHERE user_id = ?2;";
    for ( const uint32_t userID : userIDs ) {
        Statement statement( pDatabase, sql.c_str() );
        if ( !statement.isValid() ) {
            continue;
        }
        statement.bind( 1, int64_t( theme ) );
        statement.bind( 2, int64_t( userID ) );
        if ( sqlite3_step( statement.get() ) == SQLITE_ROW ) {
            rows.push_back( ReadRatingRow( statement ) );
        }
    }
    return rows;
}

bool Database::CheckPassword( const Account &account,
                              const std::string &password ) {
    return HashPassword( password, account.PasswordSalt ) ==
           account.PasswordHash;
}

bool Database::areFriends( const uint32_t a, const uint32_t b ) {
    Statement statement( pDatabase, "SELECT 1 FROM friendships WHERE "
                                    "user_a = ?1 AND user_b = ?2;" );
    if ( !statement.isValid() ) {
        return false;
    }
    statement.bind( 1, int64_t( std::min( a, b ) ) );
    statement.bind( 2, int64_t( std::max( a, b ) ) );
    return sqlite3_step( statement.get() ) == SQLITE_ROW;
}

bool Database::hasFriendRequest( const uint32_t from, const uint32_t to ) {
    Statement statement( pDatabase, "SELECT 1 FROM friend_requests WHERE "
                                    "from_user = ?1 AND to_user = ?2;" );
    if ( !statement.isValid() ) {
        return false;
    }
    statement.bind( 1, int64_t( from ) );
    statement.bind( 2, int64_t( to ) );
    return sqlite3_step( statement.get() ) == SQLITE_ROW;
}

bool Database::storeUserStatistics( const uint32_t userID,
                                    const uint32_t level,
                                    const uint32_t carID,
                                    const uint8_t *pExtraDatas,
                                    const uint32_t extraSize ) {
    Statement statement(
        pDatabase,
        "INSERT INTO user_statistics (user_id, level, car_id, extra_datas, "
        "updated_at) VALUES (?1, ?2, ?3, ?4, strftime('%s')) "
        "ON CONFLICT (user_id) DO UPDATE SET level = excluded.level, "
        "car_id = excluded.car_id, extra_datas = excluded.extra_datas, "
        "updated_at = excluded.updated_at;" );
    if ( !statement.isValid() ) {
        return false;
    }
    statement.bind( 1, int64_t( userID ) );
    statement.bind( 2, int64_t( level ) );
    statement.bind( 3, int64_t( carID ) );
    statement.bindBlob( 4, pExtraDatas, int32_t( extraSize ) );
    return sqlite3_step( statement.get() ) == SQLITE_DONE;
}

bool Database::addFriendRequest( const uint32_t from, const uint32_t to ) {
    Statement statement( pDatabase,
                         "INSERT OR IGNORE INTO friend_requests (from_user, "
                         "to_user) VALUES (?1, ?2);" );
    if ( !statement.isValid() ) {
        return false;
    }
    statement.bind( 1, int64_t( from ) );
    statement.bind( 2, int64_t( to ) );
    return sqlite3_step( statement.get() ) == SQLITE_DONE;
}

bool Database::removeFriendRequest( const uint32_t from, const uint32_t to ) {
    Statement statement( pDatabase, "DELETE FROM friend_requests WHERE "
                                    "from_user = ?1 AND to_user = ?2;" );
    if ( !statement.isValid() ) {
        return false;
    }
    statement.bind( 1, int64_t( from ) );
    statement.bind( 2, int64_t( to ) );
    return sqlite3_step( statement.get() ) == SQLITE_DONE;
}

bool Database::addFriendship( const uint32_t a, const uint32_t b ) {
    Statement statement( pDatabase,
                         "INSERT OR IGNORE INTO friendships (user_a, user_b) "
                         "VALUES (?1, ?2);" );
    if ( !statement.isValid() ) {
        return false;
    }
    statement.bind( 1, int64_t( std::min( a, b ) ) );
    statement.bind( 2, int64_t( std::max( a, b ) ) );
    if ( sqlite3_step( statement.get() ) != SQLITE_DONE ) {
        return false;
    }
    removeFriendRequest( a, b );
    removeFriendRequest( b, a );
    return true;
}

std::vector<FriendEntry> Database::getFriends( const uint32_t id,
                                               const uint32_t maxCount ) {
    std::vector<FriendEntry> friends;
    Statement statement(
        pDatabase,
        "SELECT a.id, a.nick FROM friendships f JOIN accounts a ON a.id = "
        "(CASE WHEN f.user_a = ?1 THEN f.user_b ELSE f.user_a END) WHERE "
        "f.user_a = ?1 OR f.user_b = ?1 ORDER BY f.created_at, a.id LIMIT "
        "?2;" );
    if ( !statement.isValid() ) {
        return friends;
    }
    statement.bind( 1, int64_t( id ) );
    statement.bind( 2, int64_t( maxCount ) );
    while ( sqlite3_step( statement.get() ) == SQLITE_ROW ) {
        FriendEntry entry;
        entry.UserID = uint32_t( sqlite3_column_int64( statement.get(), 0 ) );
        entry.Nick = statement.columnText( 1 );
        friends.push_back( entry );
    }
    return friends;
}

std::vector<FriendEntry> Database::getFriendRequestsTo( const uint32_t id ) {
    std::vector<FriendEntry> requests;
    Statement statement( pDatabase,
                         "SELECT a.id, a.nick FROM friend_requests r JOIN "
                         "accounts a ON a.id = r.from_user WHERE r.to_user = "
                         "?1 ORDER BY r.created_at;" );
    if ( !statement.isValid() ) {
        return requests;
    }
    statement.bind( 1, int64_t( id ) );
    while ( sqlite3_step( statement.get() ) == SQLITE_ROW ) {
        FriendEntry entry;
        entry.UserID = uint32_t( sqlite3_column_int64( statement.get(), 0 ) );
        entry.Nick = statement.columnText( 1 );
        requests.push_back( entry );
    }
    return requests;
}

namespace {
    constexpr const char *kEbayListingColumns =
        "SELECT l.bid_id, l.seller, COALESCE(s.nick, ''), l.buyer, "
        "COALESCE(b.nick, ''), l.config_id, l.paint, l.rim, l.interior, "
        "l.pack, l.paint_type, l.colors, l.odometer, l.price, l.created_at, "
        "l.sold_at, l.state FROM ebay_listings l LEFT JOIN accounts s ON "
        "s.id = l.seller LEFT JOIN accounts b ON b.id = l.buyer";

    void ReadEbayListing( const Statement &statement,
                          EbayListing &outListing ) {
        sqlite3_stmt *pStatement = statement.get();
        outListing.BidID = uint32_t( sqlite3_column_int64( pStatement, 0 ) );
        outListing.Seller = uint32_t( sqlite3_column_int64( pStatement, 1 ) );
        outListing.SellerNick = statement.columnText( 2 );
        outListing.Buyer = uint32_t( sqlite3_column_int64( pStatement, 3 ) );
        outListing.BuyerNick = statement.columnText( 4 );
        outListing.ConfigID = uint32_t( sqlite3_column_int64( pStatement, 5 ) );
        edNetEbay::CarInfo &car = outListing.Car;
        car.PaintIndex = uint8_t( sqlite3_column_int( pStatement, 6 ) );
        car.RimID = uint8_t( sqlite3_column_int( pStatement, 7 ) );
        car.InteriorID = uint8_t( sqlite3_column_int( pStatement, 8 ) );
        car.PackHashcode = uint64_t( sqlite3_column_int64( pStatement, 9 ) );
        car.PaintType = uint8_t( sqlite3_column_int( pStatement, 10 ) );
        const void *pColors = sqlite3_column_blob( pStatement, 11 );
        if ( pColors != nullptr &&
             sqlite3_column_bytes( pStatement, 11 ) == sizeof( car.Colors ) ) {
            memcpy( car.Colors, pColors, sizeof( car.Colors ) );
        }
        car.Odometer = float( sqlite3_column_double( pStatement, 12 ) );
        outListing.Price = uint32_t( sqlite3_column_int64( pStatement, 13 ) );
        outListing.CreatedAt = sqlite3_column_int64( pStatement, 14 );
        outListing.SoldAt = sqlite3_column_int64( pStatement, 15 );
        outListing.State = uint8_t( sqlite3_column_int( pStatement, 16 ) );
    }

    // WHERE clause of an eBay list, with its bound values
    struct EbayFilterSQL {
        std::string Where;
        std::vector<int64_t> Integers;
        std::string Group;
        int32_t GroupIndex = 0;

        explicit EbayFilterSQL( const EbayFilter &filter ) {
            switch ( filter.List ) {
            case EbayFilter::L_Offers:
                Where = " WHERE l.state = 1";
                break;
            case EbayFilter::L_Purchases:
                Where = " WHERE l.state = 0 AND l.buyer = ?";
                Integers.push_back( int64_t( filter.UserID ) );
                break;
            case EbayFilter::L_Sales:
                Where = " WHERE l.state IN (0, 1) AND l.seller = ?";
                Integers.push_back( int64_t( filter.UserID ) );
                break;
            }

            const edNetEbay::Query &query = filter.Query;
            Where += " AND l.is_bike = ?";
            Integers.push_back( query.bWantBikes ? 1 : 0 );
            if ( query.BrandHash != ~0ull ) {
                Where += " AND l.brand = ?";
                Integers.push_back( int64_t( query.BrandHash ) );
            }
            if ( query.ModelCarID != -1 ) {
                Where += " AND l.config_id = ?";
                Integers.push_back( query.ModelCarID );
            }
            if ( query.MaxPrice != -1 ) {
                Where += " AND l.price <= ?";
                Integers.push_back( query.MaxPrice );
            }
            if ( query.MinLevel != -1 ) {
                Where += " AND l.level >= ?";
                Integers.push_back( query.MinLevel );
            }
            if ( !query.Group.empty() ) {
                Where += " AND l.grp = ?";
                Group = query.Group;
                GroupIndex = int32_t( Integers.size() ) + 1;
            }
        }

        void bind( Statement &statement ) const {
            for ( size_t i = 0; i < Integers.size(); i++ ) {
                statement.bind( int32_t( i ) + 1, Integers[i] );
            }
            if ( GroupIndex != 0 ) {
                statement.bind( GroupIndex, Group );
            }
        }
    };

    std::string GetEbayOrder( const EbayFilter &filter ) {
        const char *pColumn = "l.name";
        switch ( filter.Query.Sort ) {
        case edNetEbay::S_Price:
            pColumn = "l.price";
            break;
        case edNetEbay::S_Date:
            pColumn = ( filter.List == EbayFilter::L_Purchases )
                          ? "l.sold_at"
                          : "l.created_at";
            break;
        case edNetEbay::S_Group:
            pColumn = "l.grp";
            break;
        case edNetEbay::S_Status:
            pColumn = "l.state";
            break;
        default:
            break;
        }
        const char *pDirection = filter.Query.bReverse ? " DESC" : " ASC";
        return std::string( " ORDER BY " ) + pColumn + pDirection +
               ", l.bid_id" + pDirection;
    }
} // namespace

void Database::expireEbayListings() {
    execute( "UPDATE ebay_listings SET state = 2 WHERE state = 1 AND "
             "expires_at <= strftime('%s');" );
}

uint32_t Database::addEbayListing( const uint32_t seller,
                                   const uint32_t configID,
                                   const edNetEbay::CarInfo &car,
                                   const uint32_t price,
                                   const uint32_t lifeSeconds,
                                   const EbayCarMeta &meta ) {
    Statement statement(
        pDatabase,
        "INSERT INTO ebay_listings (seller, config_id, paint, rim, interior, "
        "pack, paint_type, colors, odometer, price, expires_at, brand, "
        "is_bike, grp, name, level) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, "
        "?9, ?10, strftime('%s') + ?11, ?12, ?13, ?14, ?15, ?16);" );
    if ( !statement.isValid() ) {
        return 0u;
    }
    statement.bind( 1, int64_t( seller ) );
    statement.bind( 2, int64_t( configID ) );
    statement.bind( 3, int64_t( car.PaintIndex ) );
    statement.bind( 4, int64_t( car.RimID ) );
    statement.bind( 5, int64_t( car.InteriorID ) );
    statement.bind( 6, int64_t( car.PackHashcode ) );
    statement.bind( 7, int64_t( car.PaintType ) );
    sqlite3_bind_blob( statement.get(), 8, car.Colors, sizeof( car.Colors ),
                       SQLITE_TRANSIENT );
    sqlite3_bind_double( statement.get(), 9, double( car.Odometer ) );
    statement.bind( 10, int64_t( price ) );
    statement.bind( 11, int64_t( lifeSeconds ) );
    statement.bind( 12, int64_t( meta.BrandHash ) );
    statement.bind( 13, int64_t( meta.bBike ? 1 : 0 ) );
    statement.bind( 14, meta.Group );
    statement.bind( 15, meta.Name );
    statement.bind( 16, int64_t( meta.Level ) );
    if ( sqlite3_step( statement.get() ) != SQLITE_DONE ) {
        return 0u;
    }
    return uint32_t( sqlite3_last_insert_rowid( pDatabase ) );
}

bool Database::cancelEbayListing( const uint32_t seller,
                                  const uint32_t bidID ) {
    expireEbayListings();
    Statement statement( pDatabase,
                         "UPDATE ebay_listings SET state = 3 WHERE bid_id = "
                         "?1 AND seller = ?2 AND state = 1;" );
    if ( !statement.isValid() ) {
        return false;
    }
    statement.bind( 1, int64_t( bidID ) );
    statement.bind( 2, int64_t( seller ) );
    return sqlite3_step( statement.get() ) == SQLITE_DONE &&
           sqlite3_changes( pDatabase ) == 1;
}

bool Database::buyEbayListing( const uint32_t buyer,
                               const uint32_t bidID,
                               EbayListing &outListing ) {
    expireEbayListings();
    {
        Statement statement(
            pDatabase,
            "UPDATE ebay_listings SET state = 0, buyer = ?1, sold_at = "
            "strftime('%s') WHERE bid_id = ?2 AND state = 1 AND seller <> "
            "?1;" );
        if ( !statement.isValid() ) {
            return false;
        }
        statement.bind( 1, int64_t( buyer ) );
        statement.bind( 2, int64_t( bidID ) );
        if ( sqlite3_step( statement.get() ) != SQLITE_DONE ||
             sqlite3_changes( pDatabase ) != 1 ) {
            return false;
        }
    }

    Statement statement( pDatabase, ( std::string( kEbayListingColumns ) +
                                      " WHERE l.bid_id = ?1;" )
                                        .c_str() );
    if ( !statement.isValid() ) {
        return false;
    }
    statement.bind( 1, int64_t( bidID ) );
    if ( sqlite3_step( statement.get() ) != SQLITE_ROW ) {
        return false;
    }
    ReadEbayListing( statement, outListing );
    return true;
}

uint8_t Database::getEbayListingStatus( const uint32_t seller,
                                        const uint32_t bidID ) {
    expireEbayListings();
    Statement statement( pDatabase,
                         "SELECT state FROM ebay_listings WHERE bid_id = ?1 "
                         "AND seller = ?2;" );
    if ( !statement.isValid() ) {
        return edNetEbay::CS_Cancelled;
    }
    statement.bind( 1, int64_t( bidID ) );
    statement.bind( 2, int64_t( seller ) );
    if ( sqlite3_step( statement.get() ) != SQLITE_ROW ) {
        return edNetEbay::CS_Cancelled;
    }
    return uint8_t( sqlite3_column_int( statement.get(), 0 ) );
}

uint32_t Database::countEbayListings( const EbayFilter &filter ) {
    expireEbayListings();
    const EbayFilterSQL sql( filter );
    Statement statement(
        pDatabase,
        ( "SELECT COUNT(*) FROM ebay_listings l" + sql.Where + ";" ).c_str() );
    if ( !statement.isValid() ) {
        return 0u;
    }
    sql.bind( statement );
    if ( sqlite3_step( statement.get() ) != SQLITE_ROW ) {
        return 0u;
    }
    return uint32_t( sqlite3_column_int64( statement.get(), 0 ) );
}

std::vector<EbayListing> Database::queryEbayListings( const EbayFilter &filter,
                                                      const uint32_t start,
                                                      const uint32_t count ) {
    std::vector<EbayListing> listings;
    expireEbayListings();
    const EbayFilterSQL sql( filter );
    const int32_t limitIndex =
        int32_t( sql.Integers.size() ) + ( sql.GroupIndex != 0 ? 1 : 0 ) + 1;
    const std::string query = kEbayListingColumns + sql.Where +
                              GetEbayOrder( filter ) + " LIMIT ?" +
                              std::to_string( limitIndex ) + " OFFSET ?" +
                              std::to_string( limitIndex + 1 ) + ";";
    Statement statement( pDatabase, query.c_str() );
    if ( !statement.isValid() ) {
        return listings;
    }
    sql.bind( statement );
    statement.bind( limitIndex, int64_t( count ) );
    statement.bind( limitIndex + 1, int64_t( start ) );
    while ( sqlite3_step( statement.get() ) == SQLITE_ROW ) {
        EbayListing listing;
        ReadEbayListing( statement, listing );
        listings.push_back( listing );
    }
    return listings;
}

namespace {
    std::string EncodeNewsParams(
        const std::vector<std::pair<std::string, std::string>> &params ) {
        std::string encoded;
        for ( const auto &param : params ) {
            encoded += param.first + '\t' + param.second + '\n';
        }
        return encoded;
    }

    std::vector<std::pair<std::string, std::string>>
    DecodeNewsParams( const std::string &encoded ) {
        std::vector<std::pair<std::string, std::string>> params;
        size_t start = 0;
        while ( start < encoded.size() ) {
            size_t end = encoded.find( '\n', start );
            if ( end == std::string::npos ) {
                end = encoded.size();
            }
            const std::string line = encoded.substr( start, end - start );
            const size_t separator = line.find( '\t' );
            if ( separator != std::string::npos ) {
                params.emplace_back( line.substr( 0, separator ),
                                     line.substr( separator + 1 ) );
            }
            start = end + 1;
        }
        return params;
    }
} // namespace

uint32_t Database::addNews( const NewsRow &row ) {
    const edNetNews::Entry &entry = row.Entry;
    Statement statement(
        pDatabase,
        "INSERT INTO news (kind, sub_kind, target_user, target_team, "
        "language, date, sender_id, sender_name, title_hash, title, "
        "title_params, text_hash, text, text_params, line0, line1, spot, "
        "club_name, team_id, expires_at) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, "
        "?8, ?9, ?10, ?11, ?12, ?13, ?14, ?15, ?16, ?17, ?18, ?19, ?20);" );
    if ( !statement.isValid() ) {
        return 0u;
    }
    statement.bind( 1, int64_t( entry.Kind ) );
    statement.bind( 2, int64_t( entry.SubKind ) );
    statement.bind( 3, int64_t( row.TargetUser ) );
    statement.bind( 4, int64_t( row.TargetTeam ) );
    statement.bind( 5, int64_t( row.Language ) );
    statement.bind( 6, int64_t( entry.Date ) );
    statement.bind( 7, int64_t( entry.SenderID ) );
    statement.bind( 8, entry.SenderName );
    statement.bind( 9, int64_t( entry.Title.Hashcode ) );
    statement.bind( 10, entry.Title.Text );
    statement.bind( 11, EncodeNewsParams( entry.Title.Params ) );
    statement.bind( 12, int64_t( entry.Text.Hashcode ) );
    statement.bind( 13, entry.Text.Text );
    statement.bind( 14, EncodeNewsParams( entry.Text.Params ) );
    statement.bind( 15, entry.Line0 );
    statement.bind( 16, entry.Line1 );
    statement.bind( 17, int64_t( entry.SpotHashcode ) );
    statement.bind( 18, entry.ClubName );
    statement.bind( 19, int64_t( entry.TeamID ) );
    statement.bind( 20, row.ExpiresAt );
    if ( sqlite3_step( statement.get() ) != SQLITE_DONE ) {
        return 0u;
    }
    return uint32_t( sqlite3_last_insert_rowid( pDatabase ) );
}

std::vector<edNetNews::Entry>
Database::getNewsAfter( const uint32_t lastNewsID,
                        const uint32_t userID,
                        const uint32_t teamID,
                        const uint16_t language,
                        const uint32_t maxCount ) {
    std::vector<edNetNews::Entry> news;
    Statement statement(
        pDatabase,
        "SELECT id, kind, sub_kind, target_user, date, sender_id, "
        "sender_name, title_hash, title, title_params, text_hash, text, "
        "text_params, line0, line1, spot, club_name, team_id FROM news WHERE "
        "id > ?1 AND (target_user = 0 OR target_user = ?2) AND (target_team "
        "= 0 OR target_team = ?3) AND (language = 0 OR language = ?4) AND "
        "(expires_at = 0 OR expires_at > strftime('%s')) ORDER BY id LIMIT "
        "?5;" );
    if ( !statement.isValid() ) {
        return news;
    }
    statement.bind( 1, int64_t( lastNewsID ) );
    statement.bind( 2, int64_t( userID ) );
    statement.bind( 3, int64_t( teamID ) );
    statement.bind( 4, int64_t( language ) );
    statement.bind( 5, int64_t( maxCount ) );
    sqlite3_stmt *pRow = statement.get();
    while ( sqlite3_step( pRow ) == SQLITE_ROW ) {
        edNetNews::Entry entry;
        entry.NewsID = uint32_t( sqlite3_column_int64( pRow, 0 ) );
        entry.Kind = uint8_t( sqlite3_column_int64( pRow, 1 ) );
        entry.SubKind = uint8_t( sqlite3_column_int64( pRow, 2 ) );
        entry.TargetID = uint32_t( sqlite3_column_int64( pRow, 3 ) );
        entry.Date = uint16_t( sqlite3_column_int64( pRow, 4 ) );
        entry.SenderID = uint32_t( sqlite3_column_int64( pRow, 5 ) );
        entry.SenderName = statement.columnText( 6 );
        entry.Title.Hashcode = uint64_t( sqlite3_column_int64( pRow, 7 ) );
        entry.Title.Text = statement.columnText( 8 );
        entry.Title.Params = DecodeNewsParams( statement.columnText( 9 ) );
        entry.Text.Hashcode = uint64_t( sqlite3_column_int64( pRow, 10 ) );
        entry.Text.Text = statement.columnText( 11 );
        entry.Text.Params = DecodeNewsParams( statement.columnText( 12 ) );
        entry.Line0 = statement.columnText( 13 );
        entry.Line1 = statement.columnText( 14 );
        entry.SpotHashcode = uint64_t( sqlite3_column_int64( pRow, 15 ) );
        entry.ClubName = statement.columnText( 16 );
        entry.TeamID = uint32_t( sqlite3_column_int64( pRow, 17 ) );
        news.push_back( std::move( entry ) );
    }
    return news;
}

namespace {
    constexpr const char *kTeamColumns =
        "id, name, description, text2, text3, reputation, level, field5c, "
        "field60, spot";
    constexpr const char *kMemberColumns =
        "user_id, team_id, field08, nick, text2, field30, field34, rights, "
        "field3c, field40";

    void ReadTeam( const Statement &statement, edNetTeam::TeamDetails &out ) {
        sqlite3_stmt *pRow = statement.get();
        out.TeamID = uint32_t( sqlite3_column_int64( pRow, 0 ) );
        out.Name = statement.columnText( 1 );
        out.Description = statement.columnText( 2 );
        out.Text2 = statement.columnText( 3 );
        out.Text3 = statement.columnText( 4 );
        out.Reputation = uint32_t( sqlite3_column_int64( pRow, 5 ) );
        out.Level = uint32_t( sqlite3_column_int64( pRow, 6 ) );
        out.Field5C = uint32_t( sqlite3_column_int64( pRow, 7 ) );
        out.Field60 = uint32_t( sqlite3_column_int64( pRow, 8 ) );
        out.SpotHashcode = uint64_t( sqlite3_column_int64( pRow, 9 ) );
    }

    void ReadMember( const Statement &statement,
                     edNetTeam::TeamMemberDetails &out ) {
        sqlite3_stmt *pRow = statement.get();
        out.UserID = uint32_t( sqlite3_column_int64( pRow, 0 ) );
        out.TeamID = uint32_t( sqlite3_column_int64( pRow, 1 ) );
        out.Field08 = uint64_t( sqlite3_column_int64( pRow, 2 ) );
        out.Nickname = statement.columnText( 3 );
        out.Text2 = statement.columnText( 4 );
        out.Field30 = int32_t( sqlite3_column_int64( pRow, 5 ) );
        out.Field34 = int32_t( sqlite3_column_int64( pRow, 6 ) );
        out.Rights = uint32_t( sqlite3_column_int64( pRow, 7 ) );
        out.Field3C = uint32_t( sqlite3_column_int64( pRow, 8 ) );
        out.Field40 = uint32_t( sqlite3_column_int64( pRow, 9 ) );
    }

    void BindMember( Statement &statement,
                     const edNetTeam::TeamMemberDetails &member ) {
        statement.bind( 1, int64_t( member.UserID ) );
        statement.bind( 2, int64_t( member.TeamID ) );
        statement.bind( 3, int64_t( member.Field08 ) );
        statement.bind( 4, member.Nickname );
        statement.bind( 5, member.Text2 );
        statement.bind( 6, int64_t( member.Field30 ) );
        statement.bind( 7, int64_t( member.Field34 ) );
        statement.bind( 8, int64_t( member.Rights ) );
        statement.bind( 9, int64_t( member.Field3C ) );
        statement.bind( 10, int64_t( member.Field40 ) );
    }
} // namespace

bool Database::findTeam( const uint32_t teamID,
                         edNetTeam::TeamDetails &outTeam ) {
    Statement statement( pDatabase, ( std::string( "SELECT " ) + kTeamColumns +
                                      " FROM teams WHERE id = ?1;" )
                                        .c_str() );
    if ( !statement.isValid() ) {
        return false;
    }
    statement.bind( 1, int64_t( teamID ) );
    if ( sqlite3_step( statement.get() ) != SQLITE_ROW ) {
        return false;
    }
    ReadTeam( statement, outTeam );
    return true;
}

bool Database::isTeamNameTaken( const std::string &name ) {
    Statement statement( pDatabase, "SELECT 1 FROM teams WHERE name = ?1;" );
    if ( !statement.isValid() ) {
        return true;
    }
    statement.bind( 1, name );
    return sqlite3_step( statement.get() ) == SQLITE_ROW;
}

uint32_t Database::createTeam( const edNetTeam::TeamDetails &team,
                               const edNetTeam::TeamMemberDetails &president ) {
    if ( !execute( "BEGIN;" ) ) {
        return 0u;
    }
    Statement statement(
        pDatabase,
        "INSERT INTO teams (name, description, text2, text3, reputation, "
        "level, field5c, field60, spot) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, "
        "?8, ?9);" );
    if ( !statement.isValid() ) {
        execute( "ROLLBACK;" );
        return 0u;
    }
    statement.bind( 1, team.Name );
    statement.bind( 2, team.Description );
    statement.bind( 3, team.Text2 );
    statement.bind( 4, team.Text3 );
    statement.bind( 5, int64_t( 0 ) );
    statement.bind( 6, int64_t( team.Level ) );
    statement.bind( 7, int64_t( team.Field5C ) );
    statement.bind( 8, int64_t( team.Field60 ) );
    statement.bind( 9, int64_t( team.SpotHashcode ) );
    if ( sqlite3_step( statement.get() ) != SQLITE_DONE ) {
        execute( "ROLLBACK;" );
        return 0u;
    }
    const uint32_t teamID = uint32_t( sqlite3_last_insert_rowid( pDatabase ) );

    edNetTeam::TeamMemberDetails member = president;
    member.TeamID = teamID;
    if ( !addTeamMember( member ) ) {
        execute( "ROLLBACK;" );
        return 0u;
    }
    return execute( "COMMIT;" ) ? teamID : 0u;
}

bool Database::updateTeam( const edNetTeam::TeamDetails &team ) {
    Statement statement(
        pDatabase, "UPDATE teams SET description = ?2, text2 = ?3, text3 = ?4, "
                   "level = ?6, field5c = ?7, field60 = ?8, spot = ?9 "
                   "WHERE id = ?1;" );
    if ( !statement.isValid() ) {
        return false;
    }
    statement.bind( 1, int64_t( team.TeamID ) );
    statement.bind( 2, team.Description );
    statement.bind( 3, team.Text2 );
    statement.bind( 4, team.Text3 );
    statement.bind( 6, int64_t( team.Level ) );
    statement.bind( 7, int64_t( team.Field5C ) );
    statement.bind( 8, int64_t( team.Field60 ) );
    statement.bind( 9, int64_t( team.SpotHashcode ) );
    return sqlite3_step( statement.get() ) == SQLITE_DONE &&
           sqlite3_changes( pDatabase ) > 0;
}

bool Database::deleteTeam( const uint32_t teamID ) {
    Statement teamScores( pDatabase,
                          "DELETE FROM club_team_scores WHERE team_id = ?1;" );
    Statement memberScores(
        pDatabase, "DELETE FROM club_member_scores WHERE team_id = ?1;" );
    if ( teamScores.isValid() && memberScores.isValid() ) {
        teamScores.bind( 1, int64_t( teamID ) );
        memberScores.bind( 1, int64_t( teamID ) );
        sqlite3_step( teamScores.get() );
        sqlite3_step( memberScores.get() );
    }
    Statement members( pDatabase,
                       "DELETE FROM team_members WHERE team_id = ?1;" );
    Statement team( pDatabase, "DELETE FROM teams WHERE id = ?1;" );
    if ( !members.isValid() || !team.isValid() ) {
        return false;
    }
    members.bind( 1, int64_t( teamID ) );
    team.bind( 1, int64_t( teamID ) );
    return sqlite3_step( members.get() ) == SQLITE_DONE &&
           sqlite3_step( team.get() ) == SQLITE_DONE &&
           sqlite3_changes( pDatabase ) > 0;
}

bool Database::findTeamMember( const uint32_t userID,
                               edNetTeam::TeamMemberDetails &outMember ) {
    Statement statement( pDatabase,
                         ( std::string( "SELECT " ) + kMemberColumns +
                           " FROM team_members WHERE user_id = ?1;" )
                             .c_str() );
    if ( !statement.isValid() ) {
        return false;
    }
    statement.bind( 1, int64_t( userID ) );
    if ( sqlite3_step( statement.get() ) != SQLITE_ROW ) {
        return false;
    }
    ReadMember( statement, outMember );
    return true;
}

bool Database::addTeamMember( const edNetTeam::TeamMemberDetails &member ) {
    Statement statement(
        pDatabase,
        "INSERT INTO team_members (user_id, team_id, field08, nick, text2, "
        "field30, field34, rights, field3c, field40) VALUES (?1, ?2, ?3, ?4, "
        "?5, ?6, ?7, ?8, ?9, ?10);" );
    if ( !statement.isValid() ) {
        return false;
    }
    BindMember( statement, member );
    return sqlite3_step( statement.get() ) == SQLITE_DONE;
}

bool Database::updateTeamMember( const edNetTeam::TeamMemberDetails &member ) {
    Statement statement(
        pDatabase,
        "UPDATE team_members SET team_id = ?2, field08 = ?3, nick = ?4, text2 "
        "= ?5, field30 = ?6, field34 = ?7, rights = ?8, field3c = ?9, field40 "
        "= ?10 WHERE user_id = ?1;" );
    if ( !statement.isValid() ) {
        return false;
    }
    BindMember( statement, member );
    return sqlite3_step( statement.get() ) == SQLITE_DONE &&
           sqlite3_changes( pDatabase ) > 0;
}

bool Database::removeTeamMember( const uint32_t userID ) {
    Statement scores( pDatabase,
                      "DELETE FROM club_member_scores WHERE user_id = ?1;" );
    if ( scores.isValid() ) {
        scores.bind( 1, int64_t( userID ) );
        sqlite3_step( scores.get() );
    }
    Statement statement( pDatabase,
                         "DELETE FROM team_members WHERE user_id = ?1;" );
    if ( !statement.isValid() ) {
        return false;
    }
    statement.bind( 1, int64_t( userID ) );
    return sqlite3_step( statement.get() ) == SQLITE_DONE &&
           sqlite3_changes( pDatabase ) > 0;
}

std::vector<edNetTeam::TeamMemberDetails>
Database::getTeamMembers( const uint32_t teamID, const uint32_t maxCount ) {
    std::vector<edNetTeam::TeamMemberDetails> members;
    Statement statement(
        pDatabase,
        ( std::string( "SELECT " ) + kMemberColumns +
          " FROM team_members WHERE team_id = ?1 ORDER BY rights DESC, "
          "joined_at, user_id LIMIT ?2;" )
            .c_str() );
    if ( !statement.isValid() ) {
        return members;
    }
    statement.bind( 1, int64_t( teamID ) );
    statement.bind( 2, int64_t( maxCount ) );
    while ( sqlite3_step( statement.get() ) == SQLITE_ROW ) {
        edNetTeam::TeamMemberDetails member;
        ReadMember( statement, member );
        members.push_back( member );
    }
    return members;
}

std::vector<edNetTeam::StatsTeamRow>
Database::getClubTeamRanking( const edNetTeam::StatsTeamFilter &filter ) {
    std::vector<edNetTeam::StatsTeamRow> rows;
    Statement statement( pDatabase,
                         "SELECT t.id, t.name, t.level, t.field60, "
                         "COALESCE(s.score, ?1) AS score FROM teams t "
                         "LEFT JOIN club_team_scores s ON s.team_id = t.id "
                         "WHERE (?2 = 0 OR t.field60 = ?3) AND "
                         "(?4 = 0 OR (t.level >= ?5 AND t.level <= ?6)) "
                         "ORDER BY score DESC, t.id ASC;" );
    if ( !statement.isValid() ) {
        return rows;
    }
    statement.bind( 1, int64_t( edNetTeam::kDefaultClubScore ) );
    statement.bind(
        2, int64_t( ( filter.Mode & edNetTeam::StatsTeamFilter::kByCountry )
                        ? 1
                        : 0 ) );
    statement.bind( 3, int64_t( filter.Country ) );
    statement.bind(
        4,
        int64_t( ( filter.Mode & edNetTeam::StatsTeamFilter::kByLevel ) ? 1
                                                                        : 0 ) );
    statement.bind( 5, int64_t( filter.LevelMin ) );
    statement.bind( 6, int64_t( filter.LevelMax ) );
    while ( sqlite3_step( statement.get() ) == SQLITE_ROW ) {
        edNetTeam::StatsTeamRow row;
        row.TeamID = uint32_t( sqlite3_column_int64( statement.get(), 0 ) );
        row.Name = statement.columnText( 1 );
        row.Level = uint32_t( sqlite3_column_int64( statement.get(), 2 ) );
        row.Country = uint32_t( sqlite3_column_int64( statement.get(), 3 ) );
        row.Score = int32_t( sqlite3_column_int64( statement.get(), 4 ) );
        row.Rank = uint32_t( rows.size() + 1u );
        row.SortKey = row.Rank;
        rows.push_back( row );
    }
    return rows;
}

std::vector<edNetTeam::StatsMemberRow>
Database::getClubMemberScores( const uint32_t teamID,
                               const uint32_t maxCount ) {
    std::vector<edNetTeam::StatsMemberRow> rows;
    Statement statement(
        pDatabase,
        "SELECT m.user_id, m.nick, COALESCE(s.level, 0), "
        "COALESCE(s.score, ?2) AS score FROM team_members m "
        "LEFT JOIN club_member_scores s ON s.user_id = m.user_id AND "
        "s.team_id = m.team_id WHERE m.team_id = ?1 "
        "ORDER BY score DESC, m.user_id ASC LIMIT ?3;" );
    if ( !statement.isValid() ) {
        return rows;
    }
    statement.bind( 1, int64_t( teamID ) );
    statement.bind( 2, int64_t( edNetTeam::kDefaultClubScore ) );
    statement.bind( 3, int64_t( maxCount ) );
    while ( sqlite3_step( statement.get() ) == SQLITE_ROW ) {
        edNetTeam::StatsMemberRow row;
        row.UserID = uint32_t( sqlite3_column_int64( statement.get(), 0 ) );
        row.Name = statement.columnText( 1 );
        row.Level = uint32_t( sqlite3_column_int64( statement.get(), 2 ) );
        row.Score = int32_t( sqlite3_column_int64( statement.get(), 3 ) );
        rows.push_back( row );
    }
    return rows;
}

namespace {
    int64_t ClampClubScore( const int64_t stored, const uint32_t rating ) {
        return std::clamp( int64_t( rating ),
                           stored - Database::kMaxClubScoreStep,
                           stored + Database::kMaxClubScoreStep );
    }
} // namespace

int64_t Database::setClubMemberScore(
    const edNetTeam::StatsMemberScoreUpdate &update ) {
    Statement current(
        pDatabase, "SELECT score FROM club_member_scores WHERE user_id = ?1 "
                   "AND team_id = ?2;" );
    if ( !current.isValid() ) {
        return -1;
    }
    current.bind( 1, int64_t( update.UserID ) );
    current.bind( 2, int64_t( update.TeamID ) );
    const int64_t stored = ( sqlite3_step( current.get() ) == SQLITE_ROW )
                               ? sqlite3_column_int64( current.get(), 0 )
                               : int64_t( edNetTeam::kDefaultClubScore );
    const int64_t score = ClampClubScore( stored, update.Rating );
    Statement upsert(
        pDatabase,
        "INSERT INTO club_member_scores (user_id, team_id, score, level) "
        "VALUES (?1, ?2, ?3, ?4) ON CONFLICT(user_id) DO UPDATE SET "
        "team_id = ?2, score = ?3, level = ?4, updated_at = strftime('%s');" );
    if ( !upsert.isValid() ) {
        return -1;
    }
    upsert.bind( 1, int64_t( update.UserID ) );
    upsert.bind( 2, int64_t( update.TeamID ) );
    upsert.bind( 3, score );
    upsert.bind( 4, int64_t( update.Level ) );
    return sqlite3_step( upsert.get() ) == SQLITE_DONE ? score : -1;
}

int64_t
Database::setClubTeamScore( const edNetTeam::StatsTeamScoreUpdate &update ) {
    Statement current(
        pDatabase, "SELECT score FROM club_team_scores WHERE team_id = ?1;" );
    if ( !current.isValid() ) {
        return -1;
    }
    current.bind( 1, int64_t( update.TeamID ) );
    const int64_t stored = ( sqlite3_step( current.get() ) == SQLITE_ROW )
                               ? sqlite3_column_int64( current.get(), 0 )
                               : int64_t( edNetTeam::kDefaultClubScore );
    const int64_t score = ClampClubScore( stored, update.Rating );
    Statement upsert(
        pDatabase,
        "INSERT INTO club_team_scores (team_id, score, level, region) "
        "VALUES (?1, ?2, ?3, ?4) ON CONFLICT(team_id) DO UPDATE SET "
        "score = ?2, level = ?3, region = ?4, updated_at = strftime('%s');" );
    if ( !upsert.isValid() ) {
        return -1;
    }
    upsert.bind( 1, int64_t( update.TeamID ) );
    upsert.bind( 2, score );
    upsert.bind( 3, int64_t( update.Level ) );
    upsert.bind( 4, int64_t( update.Region ) );
    if ( sqlite3_step( upsert.get() ) != SQLITE_DONE ) {
        return -1;
    }
    if ( score > stored ) {
        Statement win( pDatabase,
                       "UPDATE teams SET reputation = reputation + 1 "
                       "WHERE id = ?1;" );
        if ( win.isValid() ) {
            win.bind( 1, int64_t( update.TeamID ) );
            sqlite3_step( win.get() );
        }
    }
    return score;
}

uint32_t Database::countTeamMembers( const uint32_t teamID ) {
    Statement statement(
        pDatabase, "SELECT COUNT(*) FROM team_members WHERE team_id = ?1;" );
    if ( !statement.isValid() ) {
        return 0u;
    }
    statement.bind( 1, int64_t( teamID ) );
    if ( sqlite3_step( statement.get() ) != SQLITE_ROW ) {
        return 0u;
    }
    return uint32_t( sqlite3_column_int64( statement.get(), 0 ) );
}

namespace {
    static constexpr const char *kCustomChallengeColumns =
        "id, creator_id, name, fee, reward, game_type, field4, field7, "
        "created_at, expires_at, popularity, best_score, best_user, best_car";

    void ReadCustomChallenge( const Statement &statement,
                              CustomChallengeRow &outRow ) {
        sqlite3_stmt *pStatement = statement.get();
        outRow.ID = uint32_t( sqlite3_column_int64( pStatement, 0 ) );
        outRow.CreatorID = uint32_t( sqlite3_column_int64( pStatement, 1 ) );
        outRow.Name = statement.columnText( 2 );
        outRow.Fee = uint32_t( sqlite3_column_int64( pStatement, 3 ) );
        outRow.Reward = uint32_t( sqlite3_column_int64( pStatement, 4 ) );
        outRow.GameType = uint32_t( sqlite3_column_int64( pStatement, 5 ) );
        outRow.Field4 = uint32_t( sqlite3_column_int64( pStatement, 6 ) );
        outRow.Field7 = uint32_t( sqlite3_column_int64( pStatement, 7 ) );
        outRow.CreatedAt = sqlite3_column_int64( pStatement, 8 );
        outRow.ExpiresAt = sqlite3_column_int64( pStatement, 9 );
        outRow.Popularity = uint32_t( sqlite3_column_int64( pStatement, 10 ) );
        outRow.BestScore = uint32_t( sqlite3_column_int64( pStatement, 11 ) );
        outRow.BestUserID = uint32_t( sqlite3_column_int64( pStatement, 12 ) );
        outRow.BestCarID = uint32_t( sqlite3_column_int64( pStatement, 13 ) );
    }
} // namespace

uint32_t Database::setCustomChallenge( const CustomChallengeRow &row ) {
    settleExpiredCustomChallenges( row.CreatedAt );
    if ( !execute( "BEGIN;" ) ) {
        return 0u;
    }
    if ( !deleteCustomChallengeOf( row.CreatorID ) ) {
        execute( "ROLLBACK;" );
        return 0u;
    }
    Statement statement(
        pDatabase,
        "INSERT INTO custom_challenges (creator_id, name, fee, reward, "
        "game_type, field4, field7, created_at, expires_at) VALUES (?1, ?2, "
        "?3, ?4, ?5, ?6, ?7, ?8, ?9);" );
    if ( !statement.isValid() ) {
        execute( "ROLLBACK;" );
        return 0u;
    }
    statement.bind( 1, int64_t( row.CreatorID ) );
    statement.bind( 2, row.Name );
    statement.bind( 3, int64_t( row.Fee ) );
    statement.bind( 4, int64_t( row.Reward ) );
    statement.bind( 5, int64_t( row.GameType ) );
    statement.bind( 6, int64_t( row.Field4 ) );
    statement.bind( 7, int64_t( row.Field7 ) );
    statement.bind( 8, row.CreatedAt );
    statement.bind( 9, row.ExpiresAt );
    if ( sqlite3_step( statement.get() ) != SQLITE_DONE ) {
        execute( "ROLLBACK;" );
        return 0u;
    }
    const uint32_t challengeID =
        uint32_t( sqlite3_last_insert_rowid( pDatabase ) );
    return execute( "COMMIT;" ) ? challengeID : 0u;
}

bool Database::findActiveCustomChallengeOf( const uint32_t creatorID,
                                            const int64_t nowSeconds,
                                            CustomChallengeRow &outRow ) {
    Statement statement( pDatabase,
                         ( std::string( "SELECT " ) + kCustomChallengeColumns +
                           " FROM custom_challenges WHERE creator_id = ?1 AND "
                           "expires_at > ?2;" )
                             .c_str() );
    if ( !statement.isValid() ) {
        return false;
    }
    statement.bind( 1, int64_t( creatorID ) );
    statement.bind( 2, nowSeconds );
    if ( sqlite3_step( statement.get() ) != SQLITE_ROW ) {
        return false;
    }
    ReadCustomChallenge( statement, outRow );
    return true;
}

bool Database::findActiveCustomChallenge( const uint32_t challengeID,
                                          const int64_t nowSeconds,
                                          CustomChallengeRow &outRow ) {
    Statement statement( pDatabase,
                         ( std::string( "SELECT " ) + kCustomChallengeColumns +
                           " FROM custom_challenges WHERE id = ?1 AND "
                           "expires_at > ?2;" )
                             .c_str() );
    if ( !statement.isValid() ) {
        return false;
    }
    statement.bind( 1, int64_t( challengeID ) );
    statement.bind( 2, nowSeconds );
    if ( sqlite3_step( statement.get() ) != SQLITE_ROW ) {
        return false;
    }
    ReadCustomChallenge( statement, outRow );
    return true;
}

bool Database::settleExpiredCustomChallenges( const int64_t nowSeconds ) {
    // Payout rule (server design, docs/drivein_scope.md): the winner gets the
    // reward (the client credits 90 %), the creator the entry fees (the client
    // credits 10 %), or the reward + fees when nobody set a score.
    std::vector<CustomChallengeRow> expired;
    {
        Statement select(
            pDatabase,
            ( std::string( "SELECT " ) + kCustomChallengeColumns +
              " FROM custom_challenges WHERE expires_at <= ?1 AND id NOT IN "
              "(SELECT challenge_id FROM custom_challenge_settlements);" )
                .c_str() );
        if ( !select.isValid() ) {
            return false;
        }
        select.bind( 1, nowSeconds );
        while ( sqlite3_step( select.get() ) == SQLITE_ROW ) {
            CustomChallengeRow row;
            ReadCustomChallenge( select, row );
            expired.push_back( row );
        }
    }

    for ( const CustomChallengeRow &row : expired ) {
        Statement payout(
            pDatabase,
            "INSERT INTO custom_challenge_payouts (user_id, kind, "
            "challenge_id, best_score, amount, plays, name) VALUES (?1, ?2, "
            "?3, ?4, ?5, ?6, ?7);" );
        Statement settled( pDatabase,
                           "INSERT OR IGNORE INTO custom_challenge_settlements "
                           "(challenge_id) VALUES (?1);" );
        if ( !payout.isValid() || !settled.isValid() ) {
            return false;
        }
        const bool bSpeed = row.GameType == edNetCustomChallenge::GT_Speed;
        const uint64_t fees = uint64_t( row.Fee ) * row.Popularity;
        const uint64_t creatorAmount =
            ( row.BestUserID != 0u ) ? fees : fees + row.Reward;

        auto addPayout = [&]( const uint32_t userID, const uint8_t kind,
                              const uint64_t amount ) {
            sqlite3_reset( payout.get() );
            payout.bind( 1, int64_t( userID ) );
            payout.bind( 2, int64_t( kind ) );
            payout.bind( 3, int64_t( row.ID ) );
            payout.bind( 4, int64_t( row.BestScore ) );
            payout.bind( 5, int64_t( Min( amount, uint64_t( 0x7fffffff ) ) ) );
            payout.bind( 6, int64_t( row.Popularity ) );
            payout.bind( 7, row.Name );
            return sqlite3_step( payout.get() ) == SQLITE_DONE;
        };
        if ( !addPayout( row.CreatorID, bSpeed ? 3u : 1u, creatorAmount ) ) {
            return false;
        }
        if ( row.BestUserID != 0u &&
             !addPayout( row.BestUserID, bSpeed ? 4u : 2u, row.Reward ) ) {
            return false;
        }
        settled.bind( 1, int64_t( row.ID ) );
        if ( sqlite3_step( settled.get() ) != SQLITE_DONE ) {
            return false;
        }
        OTDU_LOG_INFO( "custom challenge %u '%s' settled: creator %u gets %llu "
                       "(x10%%), winner %u gets %u (x90%%)\n",
                       row.ID, row.Name.c_str(), row.CreatorID,
                       (unsigned long long)creatorAmount, row.BestUserID,
                       row.BestUserID != 0u ? row.Reward : 0u );
    }
    return true;
}

std::vector<CustomChallengePayout>
Database::takeCustomChallengePayouts( const uint32_t userID ) {
    std::vector<CustomChallengePayout> payouts;
    Statement select( pDatabase,
                      "SELECT kind, challenge_id, best_score, amount, plays, "
                      "name FROM custom_challenge_payouts WHERE user_id = ?1 "
                      "ORDER BY id;" );
    Statement remove(
        pDatabase, "DELETE FROM custom_challenge_payouts WHERE user_id = ?1;" );
    if ( !select.isValid() || !remove.isValid() ) {
        return payouts;
    }
    select.bind( 1, int64_t( userID ) );
    while ( sqlite3_step( select.get() ) == SQLITE_ROW ) {
        CustomChallengePayout payout;
        sqlite3_stmt *pStatement = select.get();
        payout.Kind = uint8_t( sqlite3_column_int64( pStatement, 0 ) );
        payout.ChallengeID = uint32_t( sqlite3_column_int64( pStatement, 1 ) );
        payout.BestScore = uint32_t( sqlite3_column_int64( pStatement, 2 ) );
        payout.Amount = uint32_t( sqlite3_column_int64( pStatement, 3 ) );
        payout.Plays = uint32_t( sqlite3_column_int64( pStatement, 4 ) );
        payout.Name = select.columnText( 5 );
        payouts.push_back( payout );
    }
    remove.bind( 1, int64_t( userID ) );
    sqlite3_step( remove.get() );
    return payouts;
}

bool Database::deleteCustomChallengeOf( const uint32_t creatorID ) {
    Statement results(
        pDatabase,
        "DELETE FROM custom_challenge_results WHERE challenge_id IN (SELECT "
        "id FROM custom_challenges WHERE creator_id = ?1);" );
    Statement challenge(
        pDatabase, "DELETE FROM custom_challenges WHERE creator_id = ?1;" );
    if ( !results.isValid() || !challenge.isValid() ) {
        return false;
    }
    results.bind( 1, int64_t( creatorID ) );
    challenge.bind( 1, int64_t( creatorID ) );
    return sqlite3_step( results.get() ) == SQLITE_DONE &&
           sqlite3_step( challenge.get() ) == SQLITE_DONE;
}

uint32_t Database::countActiveCustomChallenges( const int64_t nowSeconds ) {
    Statement statement(
        pDatabase,
        "SELECT COUNT(*) FROM custom_challenges WHERE expires_at > ?1;" );
    if ( !statement.isValid() ) {
        return 0u;
    }
    statement.bind( 1, nowSeconds );
    if ( sqlite3_step( statement.get() ) != SQLITE_ROW ) {
        return 0u;
    }
    return uint32_t( sqlite3_column_int64( statement.get(), 0 ) );
}

std::vector<CustomChallengeRow>
Database::listActiveCustomChallenges( const int64_t nowSeconds,
                                      const uint32_t startAt,
                                      const uint32_t maxCount ) {
    std::vector<CustomChallengeRow> rows;
    Statement statement(
        pDatabase, ( std::string( "SELECT " ) + kCustomChallengeColumns +
                     " FROM custom_challenges WHERE expires_at > ?1 ORDER BY "
                     "popularity DESC, id ASC LIMIT ?2 OFFSET ?3;" )
                       .c_str() );
    if ( !statement.isValid() ) {
        return rows;
    }
    statement.bind( 1, nowSeconds );
    statement.bind( 2, int64_t( maxCount ) );
    statement.bind( 3, int64_t( startAt ) );
    while ( sqlite3_step( statement.get() ) == SQLITE_ROW ) {
        CustomChallengeRow row;
        ReadCustomChallenge( statement, row );
        rows.push_back( row );
    }
    return rows;
}

bool Database::addCustomChallengeParticipation( const uint32_t challengeID ) {
    Statement statement( pDatabase,
                         "UPDATE custom_challenges SET popularity = popularity "
                         "+ 1 WHERE id = ?1;" );
    if ( !statement.isValid() ) {
        return false;
    }
    statement.bind( 1, int64_t( challengeID ) );
    return sqlite3_step( statement.get() ) == SQLITE_DONE &&
           sqlite3_changes( pDatabase ) > 0;
}

bool Database::submitCustomChallengeScore( const uint32_t challengeID,
                                           const uint32_t userID,
                                           const uint32_t score,
                                           const uint32_t carID,
                                           const bool bLowerIsBetter,
                                           bool *pOutImproved,
                                           bool *pOutNewBest ) {
    if ( pOutImproved != nullptr ) {
        *pOutImproved = false;
    }
    if ( pOutNewBest != nullptr ) {
        *pOutNewBest = false;
    }
    const char *pBetter = bLowerIsBetter ? "<" : ">";
    if ( !execute( "BEGIN;" ) ) {
        return false;
    }
    Statement own(
        pDatabase,
        ( std::string( "INSERT INTO custom_challenge_results (challenge_id, "
                       "user_id, score, car_id) VALUES (?1, ?2, ?3, ?4) ON "
                       "CONFLICT (challenge_id, user_id) DO UPDATE SET score "
                       "= excluded.score, car_id = excluded.car_id, "
                       "updated_at = strftime('%s') WHERE score = 0 OR "
                       "excluded.score " ) +
          pBetter + " score;" )
            .c_str() );
    Statement best(
        pDatabase,
        ( std::string( "UPDATE custom_challenges SET best_score = ?2, "
                       "best_user = ?3, best_car = ?4 WHERE id = ?1 AND "
                       "(best_score = 0 OR ?2 " ) +
          pBetter + " best_score);" )
            .c_str() );
    if ( !own.isValid() || !best.isValid() ) {
        execute( "ROLLBACK;" );
        return false;
    }
    own.bind( 1, int64_t( challengeID ) );
    own.bind( 2, int64_t( userID ) );
    own.bind( 3, int64_t( score ) );
    own.bind( 4, int64_t( carID ) );
    best.bind( 1, int64_t( challengeID ) );
    best.bind( 2, int64_t( score ) );
    best.bind( 3, int64_t( userID ) );
    best.bind( 4, int64_t( carID ) );
    if ( sqlite3_step( own.get() ) != SQLITE_DONE ) {
        execute( "ROLLBACK;" );
        return false;
    }
    const bool bImproved = sqlite3_changes( pDatabase ) > 0;
    if ( sqlite3_step( best.get() ) != SQLITE_DONE ) {
        execute( "ROLLBACK;" );
        return false;
    }
    const bool bNewBest = sqlite3_changes( pDatabase ) > 0;
    if ( !execute( "COMMIT;" ) ) {
        return false;
    }
    if ( pOutImproved != nullptr ) {
        *pOutImproved = bImproved;
    }
    if ( pOutNewBest != nullptr ) {
        *pOutNewBest = bNewBest;
    }
    return true;
}

bool Database::setCustomChallengeCheckpoints(
    const uint32_t challengeID,
    const uint32_t userID,
    const std::vector<uint32_t> &times ) {
    Statement statement(
        pDatabase,
        "INSERT INTO custom_challenge_results (challenge_id, user_id, "
        "checkpoints) VALUES (?1, ?2, ?3) ON CONFLICT (challenge_id, user_id) "
        "DO UPDATE SET checkpoints = excluded.checkpoints, updated_at = "
        "strftime('%s');" );
    if ( !statement.isValid() ) {
        return false;
    }
    statement.bind( 1, int64_t( challengeID ) );
    statement.bind( 2, int64_t( userID ) );
    statement.bindBlob( 3, times.data(),
                        int32_t( times.size() * sizeof( uint32_t ) ) );
    return sqlite3_step( statement.get() ) == SQLITE_DONE;
}

std::vector<uint32_t>
Database::getCustomChallengeCheckpoints( const uint32_t challengeID,
                                         const uint32_t userID ) {
    std::vector<uint32_t> times;
    Statement statement( pDatabase,
                         "SELECT checkpoints FROM custom_challenge_results "
                         "WHERE challenge_id = ?1 AND user_id = ?2;" );
    if ( !statement.isValid() ) {
        return times;
    }
    statement.bind( 1, int64_t( challengeID ) );
    statement.bind( 2, int64_t( userID ) );
    if ( sqlite3_step( statement.get() ) != SQLITE_ROW ) {
        return times;
    }
    const void *pBlob = sqlite3_column_blob( statement.get(), 0 );
    const int32_t size = sqlite3_column_bytes( statement.get(), 0 );
    if ( pBlob != nullptr && size > 0 ) {
        times.resize( size_t( size ) / sizeof( uint32_t ) );
        memcpy( times.data(), pBlob, times.size() * sizeof( uint32_t ) );
    }
    return times;
}
