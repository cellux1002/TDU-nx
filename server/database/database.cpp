#include "shared.h"
#include "database.h"

#include "core/hash/sha256.h"

#include <sqlite3.h>

#include <algorithm>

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
