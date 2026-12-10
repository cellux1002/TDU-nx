#include "shared.h"
#include "mod_installer.h"

#include "audio/radio/gs_radio.h"
#include "database/gs_database.h"
#include "file_direct_access.h"
#include "file_path_register.h"
#include "player_data/driver.h"
#include "player_data/gs_playerdata.h"
#include "player_data/player_data_interface.h"
#include "player_data/saved_mailbox.h"
#include "player_data/saved_news.h"
#include "player_data/saved_string_table.h"

static ModInstaller gModInstaller = {};
ModInstaller *gpModInstaller = &gModInstaller; // DAT_0147aef0

const std::string &ModDBString::resolve( const char *pLanguage ) const {
    const ModDBStringTranslation *pFallback = nullptr;
    for ( const ModDBStringTranslation &translation : Translations ) {
        if ( pLanguage != nullptr &&
             StringNCmpI( translation.Language, pLanguage, 2 ) == 0 ) {
            return translation.Value;
        }
        if ( StringNCmpI( translation.Language, "us", 2 ) == 0 ) {
            pFallback = &translation;
        }
    }

    return ( pFallback != nullptr ) ? pFallback->Value : Value;
}

static bool IsValidDBStringValue( const std::string &value ) {
    return value.find_first_of( "{}\r\n" ) == std::string::npos;
}

ModInstaller::ModInstaller()
    : contentDescSize( 0 ), numRadioSlots( 0 ), reader( nullptr, true ) {
    pDescription[0] = '\0';
}

ModInstaller::~ModInstaller() {}

void ModInstaller::reset() {
    // FUN_008a3750
    for ( FoundCar &car : foundCars ) {
        car = FoundCar();
    }

    for ( int32_t i = 0; i < numRadioSlots; i++ ) {
        ModRadioSlot &slot = radioSlots[i];
        for ( RadioStation *&pStation : slot.pStations ) {
            if ( pStation != nullptr && gpRadio != nullptr ) {
                gpRadio->removeStation( pStation );
                pStation = nullptr;
            }
        }
        gFilePathRegister.unmountUnit( slot.UnitName );
        slot.UnitName.clear();
    }
    numRadioSlots = 0;

    installedContent.clear();
    dbInjections.clear();
    contentDescBuffer.clear();
    contentDescSize = 0;
    pDescription[0] = '\0';
}

void ModInstaller::markInjectionsMandatory( const std::wstring &packName ) {
    for ( ModDBInjection &injection : dbInjections ) {
        if ( injection.PackName == packName ) {
            injection.bMandatory = true;
        }
    }
}

void ModInstaller::markInjectionsOfficial( const std::wstring &packName,
                                           const uint32_t revision ) {
    for ( ModDBInjection &injection : dbInjections ) {
        if ( injection.PackName == packName ) {
            injection.bOfficial = true;
            injection.OfficialRevision = revision;
        }
    }
}

static std::string GetTrimmedData( const CMarkup &reader ) {
    static constexpr const char *kXMLSpaces = " \t\r\n";

    const std::string data = reader.getData();
    const size_t begin = data.find_first_not_of( kXMLSpaces );
    if ( begin == std::string::npos ) {
        return "";
    }
    return data.substr( begin,
                        data.find_last_not_of( kXMLSpaces ) - begin + 1 );
}

static std::string GetActionName( const CMarkup &reader ) {
    const std::string type = reader.getAttrib( "type" );
    return type.empty() ? reader.getAttrib( "name" ) : type;
}

static std::string GetLanguageText( const CMarkup &reader ) {
    static constexpr const char *kXMLSpaces = " \t\r\n";

    const std::string value = reader.getAttrib( "value" );
    const size_t begin = value.find_first_not_of( kXMLSpaces );
    if ( begin == std::string::npos ) {
        return GetTrimmedData( reader );
    }
    return value.substr( begin,
                         value.find_last_not_of( kXMLSpaces ) - begin + 1 );
}

static inline const char *NullIfEmpty( const std::string &value ) {
    return value.empty() ? nullptr : value.c_str();
}

static void GetActiveLanguage( char *pOutLanguage, const size_t size ) {
    OTDU_ASSERT( pOutLanguage != nullptr && size > 1 );

    const char *pLanguage =
        ( gpPlayerData != nullptr ) ? gpPlayerData->getLanguage() : "us";
    strncpy( pOutLanguage, pLanguage, size - 1 );
    pOutLanguage[size - 1] = '\0';
}

FoundCar *ModInstaller::findCarSlot( const uint32_t databaseId,
                                     const char *pEnvName ) {
    // FUN_008a3520
    if ( pEnvName == nullptr ) {
        return nullptr;
    }

    for ( FoundCar &car : foundCars ) {
        if ( car.DatabaseID == databaseId &&
             StringNCmpI( car.CardealerSpotName, pEnvName, 0x20 ) == 0 ) {
            return &car;
        }
    }

    return nullptr;
}

FoundCar *ModInstaller::allocateCarSlot() {
    // FUN_008a3580
    for ( FoundCar &car : foundCars ) {
        if ( car.DatabaseID == 0 ) {
            return &car;
        }
    }

    return nullptr;
}

const FoundCar *ModInstaller::findCar( const uint32_t databaseId,
                                       const char *pEnvName ) const {
    return const_cast<ModInstaller *>( this )->findCarSlot( databaseId,
                                                            pEnvName );
}

void ModInstaller::onAddVehicle( const char *pLanguage,
                                 const uint32_t databaseId,
                                 const char *pEnvName ) {
    // FUN_008a36d0
    if ( pEnvName == nullptr || databaseId == 0 ) {
        OTDU_LOG_WARN( "ADDVEHICLE needs both envname and database_id\n" );
        return;
    }

    OTDU_LOG_DEBUG( "OnAddVehicule(env=%s,id=%u,lang=%s)\n", pEnvName,
                    databaseId, pLanguage );

    if ( findCarSlot( databaseId, pEnvName ) != nullptr ) {
        OTDU_LOG_DEBUG( "==>Already Added\n" );
        return;
    }

    FoundCar *pCar = allocateCarSlot();
    if ( pCar == nullptr ) {
        OTDU_LOG_WARN( "**WARNING** ==>no more Slot Available\n" );
        return;
    }

    *pCar = FoundCar();
    pCar->DatabaseID = databaseId;
    strncpy( pCar->CardealerSpotName, pEnvName,
             sizeof( pCar->CardealerSpotName ) - 1 );
}

void ModInstaller::onUnlockVehicle( const char *pLanguage,
                                    const uint32_t databaseId,
                                    const char *pEnvName ) {
    // FUN_008a3660
    if ( pEnvName == nullptr || databaseId == 0 ) {
        OTDU_LOG_WARN( "UNLOCKVEHICLE needs both envname and database_id\n" );
        return;
    }

    OTDU_LOG_DEBUG( "OnUnlockVehicule(env=%s,id=%u,lang=%s)\n", pEnvName,
                    databaseId, pLanguage );

    FoundCar *pCar = findCarSlot( databaseId, pEnvName );
    if ( pCar == nullptr ) {
        pCar = allocateCarSlot();
        if ( pCar == nullptr ) {
            OTDU_LOG_WARN( "**WARNING** ==>no more Slot Available\n" );
            return;
        }
    }

    *pCar = FoundCar();
    pCar->DatabaseID = databaseId;
    pCar->bUnlocked = true;
    strncpy( pCar->CardealerSpotName, pEnvName,
             sizeof( pCar->CardealerSpotName ) - 1 );
}

void ModInstaller::onPostNews( const char *pEnvName,
                               const char *pText,
                               const int32_t moneyReward ) {
    // FUN_008a3bf0
    OTDU_LOG_DEBUG( "OnPostNews(text=%s,mon=%d)\n", pText, moneyReward );

    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    if ( pEnvName == nullptr || pSave == nullptr || !pSave->isReady() ) {
        return;
    }

    SavedStringTable *pStringTable = pSave->getStringTable();
    const char *pPostedValue = pStringTable->findValue( pEnvName );
    if ( pPostedValue != nullptr ) {
        OTDU_LOG_DEBUG( "News %s already posted", pPostedValue );
        return;
    }
    pStringTable->setValue( pEnvName, "1" );

    const char *pTitle = gpDatabase->getStringByHashcode( 0, 0x34e5752ull );
    if ( pTitle == nullptr ) {
        pTitle = "#MarketPlace Info";
    }

    const time_t nowSeconds = time( nullptr );
    const struct tm *pNow = localtime( &nowSeconds );

    MailMessage message;
    message.Language = GetMailLanguageCode( gpPlayerData->getLanguage() );
    message.Kind = 1;
    message.Category = 1;
    if ( pNow != nullptr ) {
        message.Date = PackSaveDate( uint32_t( pNow->tm_year + 1900 ),
                                     uint32_t( pNow->tm_mon + 1 ),
                                     uint32_t( pNow->tm_mday ) );
    }

    strncpy( message.Title, pTitle, MailMessage::kTitleLength );
    message.Title[MailMessage::kTitleLength - 1u] = '\0';
    strncpy( message.Body, pText, MailMessage::kBodyLength );
    message.Body[0x76f] = '\0';

    pSave->getMailbox()->post( message );

    if ( moneyReward != 0 ) {
        Driver *pDriver = pSave->getDriver();
        pDriver->setMoneyAndNotify( int32_t( pDriver->getMoney() ) +
                                    moneyReward );
    }

    gpPlayerData->requestSave( 2 );
}

int32_t ModInstaller::onAddRadioStation( const char *pEnvName,
                                         const EnumerateContextItem &item,
                                         int32_t radioSlot ) {
    // FUN_008a3d90
    if ( pEnvName == nullptr ) {
        return radioSlot;
    }

    if ( radioSlot == -1 ) {
        if ( kMaxRadioSlots - 1 < numRadioSlots + 1 ) {
            OTDU_LOG_WARN( "**WARNING** ==>no more Radio Slot Available\n" );
            return -1;
        }

        char unitName[16];
        snprintf( unitName, sizeof( unitName ), "radio%d", numRadioSlots );

        std::error_code errorCode;
        if ( !std::filesystem::is_directory( item.Filename, errorCode ) ) {
            return -1;
        }
        gFilePathRegister.mountUnit( unitName, item.Filename );
        radioSlots[numRadioSlots].UnitName = unitName;

        radioSlot = numRadioSlots++;
    }

    char workingDir[16];
    snprintf( workingDir, sizeof( workingDir ), "radio%d:\\", radioSlot );

    char stationFile[512];
    snprintf( stationFile, sizeof( stationFile ), "%s%s.station", workingDir,
              pEnvName );

    if ( gpRadio == nullptr ) {
        return radioSlot;
    }

    for ( RadioStation *&pStation : radioSlots[radioSlot].pStations ) {
        if ( pStation == nullptr ) {
            pStation = gpRadio->addStation( stationFile, workingDir );
            OTDU_LOG_DEBUG( "OnAddRadioStation(%s) => %s\n", stationFile,
                            ( pStation != nullptr ) ? "OK" : "FAILED" );
            return radioSlot;
        }
    }

    return radioSlot;
}

ModDBInjection &
ModInstaller::getInjectionSlot( const EnumerateContextItem &item,
                                const char *pTable ) {
    for ( ModDBInjection &injection : dbInjections ) {
        if ( injection.PackName == item.DisplayName &&
             StringCmpI( injection.Table.c_str(), pTable ) == 0 ) {
            return injection;
        }
    }

    ModDBInjection injection;
    injection.PackName = item.DisplayName;
    injection.Table = pTable;
    dbInjections.push_back( injection );

    return dbInjections.back();
}

void ModInstaller::onAddDBRow( const EnumerateContextItem &item,
                               const char *pTable,
                               const char *pRow,
                               const bool bReplace ) {
    const char *pActionName = bReplace ? "REPLACEDBROW" : "ADDDBROW";
    if ( pTable == nullptr || *pTable == '\0' || pRow == nullptr ||
         *pRow == '\0' ) {
        OTDU_LOG_WARN( "%s needs a table attribute and a row body\n",
                       pActionName );
        return;
    }

    if ( strchr( pRow, '\n' ) != nullptr || strchr( pRow, '\r' ) != nullptr ) {
        OTDU_LOG_ERROR( "%s for '%s' spans several lines; a row must be "
                        "a single ';'-separated line\n",
                        pActionName, pTable );
        return;
    }

    if ( bReplace && strchr( pRow, ';' ) == nullptr ) {
        OTDU_LOG_ERROR( "REPLACEDBROW for '%s' has no ';'-terminated key\n",
                        pTable );
        return;
    }

    OTDU_LOG_DEBUG( "On%s(table=%s,row=%.64s)\n", pActionName, pTable, pRow );
    ModDBInjection &injection = getInjectionSlot( item, pTable );
    ( bReplace ? injection.ReplacedRows : injection.Rows ).push_back( pRow );
}

void ModInstaller::readDBStringTranslations( ModDBString &string ) {
    while ( reader.findElem( nullptr ) ) {
        const std::string language = reader.getTagName();
        if ( language.size() != 2 ) {
            OTDU_LOG_WARN( "ADDDBSTRING %llu: <%s> is not a language code\n",
                           string.Hashcode, language.c_str() );
            continue;
        }

        ModDBStringTranslation translation;
        translation.Language[0] = (char)tolower( language[0] );
        translation.Language[1] = (char)tolower( language[1] );
        translation.Value = GetLanguageText( reader );

        if ( !IsValidDBStringValue( translation.Value ) ) {
            OTDU_LOG_ERROR( "ADDDBSTRING %llu <%s> contains a brace or a "
                            "newline\n",
                            string.Hashcode, translation.Language );
            continue;
        }

        string.Translations.push_back( translation );
    }
}

static void ParseBankRequirement( const std::string &value,
                                  ModPackRequirements &outRequirements ) {
    if ( value.empty() ) {
        return;
    }

    std::array<uint32_t, ModPackRequirements::kNumBankTypes> sizes = {};
    size_t numSizes = 0;
    const char *pCursor = value.c_str();
    while ( numSizes < sizes.size() ) {
        char *pEnd = nullptr;
        const unsigned long size = strtoul( pCursor, &pEnd, 10 );
        if ( pEnd == pCursor || size > 64 ) {
            break;
        }
        sizes[numSizes++] = (uint32_t)size;
        if ( *pEnd != ',' ) {
            break;
        }
        pCursor = pEnd + 1;
    }

    if ( numSizes == sizes.size() ) {
        outRequirements.BankCapacityMiB = sizes;
    } else if ( numSizes == 1 && sizes[0] != 0u ) {
        outRequirements.bDefaultBigBNK = true;
    } else {
        OTDU_LOG_WARN( "Ignoring bigbnk=\"%s\": expected 1, or "
                       "body,interior,rims,traffic in whole MiB\n",
                       value.c_str() );
    }
}

bool ModInstaller::ReadPackDescription( const std::string &packPath,
                                        ModDBString &outDescription,
                                        ModPackOrigin &outOrigin,
                                        ModPackRequirements &outRequirements ) {
    std::filesystem::path descPath( packPath );
    descPath /= kContentDescFilename;

    std::ifstream stream( descPath, std::ifstream::in | std::ifstream::binary );
    if ( !stream.is_open() ) {
        return false;
    }

    std::string contentDesc( ( std::istreambuf_iterator<char>( stream ) ),
                             std::istreambuf_iterator<char>() );
    if ( contentDesc.empty() || contentDesc.size() >= kMaxContentDescSize ) {
        return false;
    }

    CMarkup descReader( nullptr, true );
    if ( !descReader.setDoc( contentDesc.c_str() ) ||
         !descReader.findElem( "CONTENTDESC" ) ) {
        return false;
    }

    outOrigin.bOfficial =
        StringCmpI( descReader.getAttrib( "origin" ).c_str(), "xbox360" ) == 0;
    outOrigin.Revision = (uint32_t)strtoul(
        descReader.getAttrib( "revision" ).c_str(), nullptr, 10 );
    ParseBankRequirement( descReader.getAttrib( "bigbnk" ), outRequirements );

    descReader.intoElem();
    while ( descReader.findElem( "ACTION" ) ) {
        if ( StringCmpI( GetActionName( descReader ).c_str(), "DESC" ) != 0 ) {
            continue;
        }

        descReader.intoElem();
        while ( descReader.findElem( nullptr ) ) {
            const std::string language = descReader.getTagName();
            if ( language.size() != 2 ) {
                continue;
            }

            ModDBStringTranslation translation;
            translation.Language[0] = (char)tolower( language[0] );
            translation.Language[1] = (char)tolower( language[1] );
            translation.Value = GetLanguageText( descReader );
            if ( !translation.Value.empty() ) {
                outDescription.Translations.push_back( translation );
            }
        }
        descReader.outOfElem();
    }

    return !outDescription.Translations.empty();
}

void ModInstaller::onAddDBString( const EnumerateContextItem &item,
                                  const char *pTable,
                                  const char *pHashcode,
                                  const char *pValue ) {
    if ( pTable == nullptr || *pTable == '\0' || pHashcode == nullptr ||
         *pHashcode == '\0' ) {
        OTDU_LOG_WARN( "ADDDBSTRING needs table and id attributes\n" );
        return;
    }

    ModDBString string;
    string.Hashcode = strtoull( pHashcode, nullptr, 10 );
    string.Value = ( pValue != nullptr ) ? pValue : "";

    if ( string.Hashcode == 0 ) {
        OTDU_LOG_ERROR( "ADDDBSTRING id '%s' is not a valid hashcode\n",
                        pHashcode );
        return;
    }

    if ( !IsValidDBStringValue( string.Value ) ) {
        OTDU_LOG_ERROR( "ADDDBSTRING %llu contains a brace or a newline\n",
                        string.Hashcode );
        return;
    }

    readDBStringTranslations( string );

    if ( string.Value.empty() ) {
        if ( string.Translations.empty() ) {
            OTDU_LOG_WARN( "ADDDBSTRING %llu has neither a body nor a "
                           "translation\n",
                           string.Hashcode );
            return;
        }
        string.Value = string.resolve( "us" );
    }

    OTDU_LOG_DEBUG( "OnAddDBString(table=%s,id=%llu,value=%.64s,"
                    "translations=%zu)\n",
                    pTable, string.Hashcode, string.Value.c_str(),
                    string.Translations.size() );
    getInjectionSlot( item, pTable ).Strings.push_back( string );
}

bool ModInstaller::addInstalledContent( const std::wstring &displayName,
                                        const uint32_t actionMask ) {
    // FUN_008a35c0
    if ( installedContent.size() >= kMaxInstalledContent ) {
        return false;
    }

    InstalledContent content;
    content.DisplayName = displayName;
    content.ActionMask = actionMask;
    installedContent.push_back( content );

    return true;
}

eContentDescResult ModInstaller::checkContentFromMem() {
    // FUN_008a39b0
    reader.resetPos();
    return reader.findElem( "CONTENTDESC" ) ? CDR_Valid : CDR_Invalid;
}

eContentDescResult ModInstaller::loadFromMem( const uint32_t licenceFlags,
                                              const EnumerateContextItem &item,
                                              const bool bApplyContent ) {
    // FUN_008a3ee0
    char pLanguage[32] = {};
    GetActiveLanguage( pLanguage, sizeof( pLanguage ) );

    reader.resetPos();
    if ( !reader.findElem( "CONTENTDESC" ) ) {
        return CDR_Invalid;
    }

    pDescription[0] = '\0';

    uint32_t actionMask = 0;
    eContentDescResult result = CDR_NoVehicle;

    OTDU_LOG_DEBUG(
        "=====In CXmlInstaller::LoadFromMem(licence_flags_in=%u)=======\n",
        licenceFlags );

    int32_t radioSlot = -1;
    reader.intoElem();
    while ( reader.findElem( "ACTION" ) ) {
        const std::string actionName = GetActionName( reader );
        const std::string envName = reader.getAttrib( "envname" );
        const std::string databaseIdText = reader.getAttrib( "database_id" );
        const std::string licenceFlagsText = reader.getAttrib( "licenceflags" );
        const std::string moneyText = reader.getAttrib( "mon" );
        const std::string table = reader.getAttrib( "table" );
        const std::string hashcodeText = reader.getAttrib( "id" );
        const std::string actionBody = GetTrimmedData( reader );

        const char *pActionName = actionName.c_str();
        const char *pEnvName = envName.c_str();
        const char *pTable = NullIfEmpty( table );
        const char *pHashcodeText = NullIfEmpty( hashcodeText );
        const char *pActionBody = actionBody.c_str();

        const bool bHasName = !actionName.empty();
        const bool bHasEnvName = !envName.empty();
        const bool bHasLicenceFlags = !licenceFlagsText.empty();

        const uint32_t databaseId = (uint32_t)atoi( databaseIdText.c_str() );
        const uint32_t actionLicenceFlags =
            bHasLicenceFlags ? (uint32_t)atoi( licenceFlagsText.c_str() ) : 0;
        const int32_t moneyReward = atoi( moneyText.c_str() );

        OTDU_LOG_DEBUG( " found ACTION %s , envname=%s database_id=%u "
                        "licenceflags(%s=%u)  mon=%u\n",
                        bHasName ? pActionName : "NULL",
                        bHasEnvName ? pEnvName : "NULL", databaseId,
                        bHasLicenceFlags ? "yes" : "no", actionLicenceFlags,
                        moneyReward );

        if ( !bHasName ||
             ( bHasLicenceFlags &&
               ( actionLicenceFlags & licenceFlags ) != actionLicenceFlags ) ) {
            OTDU_LOG_DEBUG( "=>Action Skipped\n" );
            continue;
        }

        reader.intoElem();

        if ( StringCmpI( pActionName, "ADDVEHICLE" ) == 0 ) {
            onAddVehicle( pLanguage, databaseId,
                          bHasEnvName ? pEnvName : nullptr );
            result = CDR_Valid;

            // UNLOCKVEHICLE and ADDVEHICLE are mutually exclusive in the mask.
            if ( ( actionMask & CA_UnlockVehicle ) == 0 ) {
                actionMask |= CA_AddVehicle;
            }
        } else if ( StringCmpI( pActionName, "UNLOCKVEHICLE" ) == 0 ) {
            onUnlockVehicle( pLanguage, databaseId,
                             bHasEnvName ? pEnvName : nullptr );
            actionMask = ( actionMask & ~CA_AddVehicle ) | CA_UnlockVehicle;
        } else if ( StringCmpI( pActionName, "POSTNEWS" ) == 0 ) {
            if ( reader.findElem( pLanguage ) || reader.findElem( "us" ) ) {
                const std::string news = GetLanguageText( reader );
                if ( bApplyContent && bHasEnvName && !news.empty() ) {
                    onPostNews( pEnvName, news.c_str(), moneyReward );
                }
            }
        } else if ( StringCmpI( pActionName, "DESC" ) == 0 ) {
            if ( reader.findElem( pLanguage ) || reader.findElem( "us" ) ) {
                const std::string desc = GetLanguageText( reader );
                if ( !desc.empty() ) {
                    strncpy( pDescription, desc.c_str(),
                             kMaxContentDescriptionLength - 1 );
                    pDescription[kMaxContentDescriptionLength - 1] = '\0';
                    OTDU_LOG_DEBUG( "OnDesc(%s)\n", pDescription );
                }
            }
        } else if ( StringCmpI( pActionName, "ADDRADIOSTATION" ) == 0 ) {
            radioSlot = onAddRadioStation( bHasEnvName ? pEnvName : nullptr,
                                           item, radioSlot );
            actionMask |= CA_AddRadioStation;
        } else if ( StringCmpI( pActionName, "ADDDBSTRING" ) == 0 ) {
            onAddDBString( item, pTable, pHashcodeText, pActionBody );
        } else if ( StringCmpI( pActionName, "ADDDBROW" ) == 0 ) {
            onAddDBRow( item, pTable, pActionBody, false );
        } else if ( StringCmpI( pActionName, "REPLACEDBROW" ) == 0 ) {
            onAddDBRow( item, pTable, pActionBody, true );
        } else {
            OTDU_LOG_WARN( "Unknown ACTION '%s' in %s\n", pActionName,
                           kContentDescFilename );
        }

        reader.outOfElem();
    }
    reader.outOfElem();

    OTDU_LOG_DEBUG(
        "==============================================================\n" );
    addInstalledContent( item.DisplayName, actionMask );

    return result;
}

bool ModInstaller::HasContentDesc( const EnumerateContextItem &item ) {
    std::error_code errorCode;
    std::filesystem::path descPath( item.Filename );
    descPath /= kContentDescFilename;

    return std::filesystem::is_regular_file( descPath, errorCode );
}

eContentDescResult
ModInstaller::loadContentDesc( const EnumerateContextItem &item,
                               const bool bApplyContent ) {
    // FUN_008a48e0
    contentDescBuffer.clear();
    contentDescSize = 0;

    std::filesystem::path descPath( item.Filename );
    descPath /= kContentDescFilename;

    FileDirectAccess file;
    file.bNeedName = false;

    if ( !file.openFile( descPath.string().c_str(), true, false ) ) {
        return CDR_Invalid;
    }

    const uint32_t fileSize = file.getFileSize();
    if ( fileSize == 0 || fileSize >= kMaxContentDescSize ) {
        OTDU_LOG_ERROR( "'%s' is %u bytes; the limit is %u\n",
                        descPath.string().c_str(), fileSize,
                        kMaxContentDescSize );
        file.close();
        return CDR_Invalid;
    }

    contentDescBuffer.resize( fileSize );
    const uint32_t numBytesRead =
        file.readFromFile( contentDescBuffer.data(), fileSize );
    file.close();

    if ( numBytesRead != fileSize ) {
        OTDU_LOG_ERROR( "Failed to read '%s'\n", descPath.string().c_str() );
        contentDescBuffer.clear();
        return CDR_Invalid;
    }

    contentDescSize = fileSize;

    const std::string contentDesc( contentDescBuffer.data(), contentDescSize );
    if ( !reader.setDoc( contentDesc.c_str() ) ) {
        OTDU_LOG_ERROR( "Failed to parse '%s': %s\n", descPath.string().c_str(),
                        reader.getError().c_str() );
        return CDR_Invalid;
    }

    if ( checkContentFromMem() == CDR_Invalid ) {
        OTDU_LOG_ERROR( "'%s' has no <CONTENTDESC> root\n",
                        descPath.string().c_str() );
        return CDR_Invalid;
    }

    return loadFromMem( 0, item, bApplyContent );
}
