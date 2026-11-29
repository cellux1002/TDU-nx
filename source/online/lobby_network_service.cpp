#include "shared.h"
#include "lobby_network_service.h"

#include "p2p_game_service.h"
#include "gs_online.h"
#include "ed_net_gamespy_manager.h"
#include "online/net/ed_net_dbgcom.h"
#include "online/net/ed_net_rpc.h"

#include "game/gm_base.h"
#include "flash/gs_flash.h"
#include "flash/implementation/flash_player.h"
#include "flash/modal_message_box.h"
#include "game/lobby/gm_lobby.h"
#include "game/scenaric/event_parameters.h"
#include "game/scenaric/gs_scenaric.h"
#include "tdu_instance.h"
#include "database/gs_database.h"
#include "game/map/gm_map.h"
#include "game/scenaric/spots.h"
#include "player_data/gs_playerdata.h"
#include "player_data/player_data_interface.h"
#include "world/gs_world.h"
#include "world/gs_world_streaming.h"
#include "world/streaming_manager.h"

CLobbyNetworkService gLobbyNetworkService;

struct WellknownCRCEntry {
    const char *pName;
    const char *pSignature;
};

static const WellknownCRCEntry kCommonCRCs[] = {
    {"CRC_R_LOGIN",                        "Database::r_login(string,string,uint,ulonglong)"
                     "WithEbayStatusAndTeamSpotHashAndRegion"                         },
    {"CRC_R_LOGIN_CHKSAVE",
     "Database::r_login_chksave(string,string,uint,ulonglong,byte)"                                      },
    {"CRC_R_LOGIN_CHANGED",                "Database::r_loginchanged(char*)"                             },
    {"CRC_E_NEWGAME",                      "Database::r_newgame(uint)"                                   },
    {"CRC_R_OLD_LOGIN",                    "Database::r_login(string,string,ulonglong)"
                         "WithEbayStatusAndTeamSpotIdAndRegion"                   },
    {"CRC_A_LOGIN",                        "Database::a_login(byte,uint,uint)"                           },
    {"CRC_A_LOGIN_CHANGED",                "Database::a_loginchanged()"                                  },
    {"CRC_R_DRIVERDATA",                   "Database::r_driverdata(uint)"                                },
    {"CRC_A_DRIVERDATA",                   "Database::a_driverdata(uint)"                                },
    {"CRC_R_GETDRIVERINFOS",
     "Database::r_getdriverinfos(uint)WithTeamSpotHash"                                                  },
    {"CRC_R_OLD_GETDRIVERINFOS",           "Database::r_getdriverinfos(uint)"                            },
    {"CRC_A_GETDRIVERINFOS",
     "Database::a_getdriverinfos(byte,uint,string,uint)"                                                 },
    {"CRC_R_NEWCURRENTCAR",                "Database::r_newcurrentcar(uint,ushort)"                      },
    {"CRC_A_NEWCURRENTCAR",                "Database::a_newcurrentcar(uint)"                             },
    {"CRC_R_RADIOS",                       "Database::r_radios()"                                        },
    {"CRC_A_RADIOS",
     "Database::a_radios([ushort,string,string,string]=NULL,...)"                                        },
    {"CRC_R_ADVERTS",                      "Database::r_adverts()"                                       },
    {"CRC_A_ADVERTS",                      "Database::a_adverts([ushort,string,string]=NULL,...)"        },
    {"CRC_R_DELETECAR",                    "Database::r_deleteCar(uint,ushort)"                          },
    {"CRC_A_DELETECAR",                    "Database::a_deleteCar(uint,ushort)"                          },
    {"CRC_R_RANKING",                      "Database::r_ranking(uint,uint,uint)"                         },
    {"CRC_A_RANKING",                      "Database::a_ranking()"                                       },
    {"CRC_R_SETSCORE",                     "Database::r_setscore(uint,uint,uint,unit)"                   },
    {"CRC_A_SETSCORE",                     "Database::a_setscore()"                                      },
    {"CRC_R_SETRANKINGDATA",               "Database::r_setrankingdata(uint,uint,buffer)"                },
    {"CRC_R_SETCHECKPOINTS",
     "Database::r_setcheckpoints(uint,uint,uint,ushort,uint)"                                            },
    {"CRC_R_SETSCOREDATA",                 "Database::r_setscoredata(uint,uint,buffer)"                  },
    {"CRC_R_EXCHANGE",                     "Database::r_exchange(uint,object,uint,object)"               },
    {"CRC_A_EXCHANGE",                     "Database::a_exchange(uint)"                                  },
    {"CRC_R_BUYVEHICULE",                  "Database::r_buyvehicule(uint,object,uint,object)"            },
    {"CRC_A_BUYVEHICULE",                  "Database::a_buyvehicule(uint,object,uint,object)"            },
    {"CRC_R_DIRECTSELLVEHICULE",
     "Database::r_directsellvehicule(uint,object,uint,object)"                                           },
    {"CRC_A_DIRECTSELLVEHICULE",
     "Database::a_directsellvehicule(uint,object,uint,object)"                                           },
    {"CRC_R_EBAYQUERYCOUNT2",              "Database::r_ebayquerycount2(uint,uint)"                      },
    {"CRC_R_EBAYQUERYCOUNT2GROUP",
     "Database::r_ebayquerycount2(uint,uint)_group"                                                      },
    {"CRC_A_EBAYQUERYCOUNT",               "Database::a_ebayquerycount(byte)"                            },
    {"CRC_R_EBAYQUERY2",                   "Database::r_ebayquery2(uint,uint,uint,uint)_"
                          "packhcode_deluxe_odometer_deluxesec2"                 },
    {"CRC_R_EBAYQUERY2GROUP",              "Database::r_ebayquery2(uint,uint,uint,uint)_"
                               "packhcode_deluxe_odometer_deluxesec2_group" },
    {"CRC_R_EBAYHISTOBUYQUERYCOUNT",
     "Database::r_ebayhistobuyquerycount(uint,uint)"                                                     },
    {"CRC_R_EBAYHISTOBUYQUERYCOUNTGROUP",
     "Database::r_ebayhistobuyquerycount(uint,uint)_group"                                               },
    {"CRC_A_EBAYHISTOBUYQUERYCOUNT",
     "Database::a_ebayhistobuyquerycount(uint,uint)"                                                     },
    {"CRC_R_EBAYHISTOBUYQUERY",
     "Database::r_ebayhistobuyquery(uint,uint)_deluxe"                                                   },
    {"CRC_R_EBAYHISTOBUYQUERYGROUP",
     "Database::r_ebayhistobuyquery(uint,uint)_deluxe_group"                                             },
    {"CRC_A_EBAYHISTOBUYQUERY",
     "Database::a_ebayhistobuyquery(uint,uint)_deluxe"                                                   },
    {"CRC_R_EBAYHISTOSELLQUERYCOUNT",
     "Database::r_ebayhistosellquerycount(uint,uint)"                                                    },
    {"CRC_R_EBAYHISTOSELLQUERYCOUNTGROUP",
     "Database::r_ebayhistosellquerycount(uint,uint)_group"                                              },
    {"CRC_A_EBAYHISTOSELLQUERYCOUNT",
     "Database::a_ebayhistosellquerycount(uint,uint)"                                                    },
    {"CRC_R_EBAYHISTOSELLQUERY",
     "Database::r_ebayhistosellquery(uint,uint)_deluxe"                                                  },
    {"CRC_R_EBAYHISTOSELLQUERYGROUP",
     "Database::r_ebayhistosellquery(uint,uint)_deluxe_group"                                            },
    {"CRC_A_EBAYHISTOSELLQUERY",
     "Database::a_ebayhistosellquery(uint,uint)_deluxe"                                                  },
    {"CRC_R_EBAYSELL",                     "Database::r_ebaysell(uint,uint,uint)_packhcode_deluxe_"
                        "odometer_deluxesec2"                                      },
    {"CRC_A_EBAYSELL",
     "Database::a_ebaysell(byte,uint)_packhcode_deluxe_odometer_deluxesec2"                              },
    {"CRC_R_EBAYREMOVESELL",               "Database::r_ebayremovesell(uint)"                            },
    {"CRC_A_EBAYREMOVESELL",               "Database::a_ebayremovesell(byte,uint)"                       },
    {"CRC_R_EBAYBUY",                      "Database::r_ebaybuy(uint,uint,uint,uint)_packhcode_"
                       "deluxe_odometer_deluxesec2"                                 },
    {"CRC_A_EBAYBUY",                      "Database::a_ebaybuy(uint,uint,uint,uint)whithCarInfo_"
                       "packhcode_deluxe_odometer_deluxesec2"                       },
    {"CRC_E_CUSTOMCHA_SET",                "Database::e_custom_challenge_set(uint,uint,uint,"
                             "uint,uint,string,uint)"                         },
    {"CRC_E_CUSTOMCHA_EVENT",              "Database::e_custom_challenge_event(uint,uint,"
                               "uint,uint,uint,string,uint)"                },
    {"CRC_E_CUSTOMCHA_CLEAR",              "Database::e_custom_challenge_clear(uint)"                    },
    {"CRC_E_CUSTOMCHA_PARTICIPATE",
     "Database::e_custom_challenge_participate(uint,uint)"                                               },
    {"CRC_R_CUSTOMCHA_SETTIME",
     "Database::r_custom_challenge_settime(uint,uint,uint,uint)"                                         },
    {"CRC_A_CUSTOMCHA_SETTIME",
     "Database::a_custom_challenge_settime(uint,uint,uint,uint)"                                         },
    {"CRC_R_CUSTOMCHA_SETCP",
     "Database::r_custom_challenge_setcp(uint,uint)"                                                     },
    {"CRC_A_CUSTOMCHA_SETCP",
     "Database::a_custom_challenge_setcp(uint,uint)"                                                     },
    {"CRC_R_CUSTOMCHA_ISVALID",
     "Database::r_custom_challenge_is_valid(uint,uint,char)"                                             },
    {"CRC_A_CUSTOMCHA_ISVALID",
     "Database::a_custom_challenge_is_valid(bool,uint,uint,char)"                                        },
    {"CRC_R_CUSTOMCHA_COUNT",              "Database::r_custom_challenge_count()"                        },
    {"CRC_A_CUSTOMCHA_COUNT",              "Database::a_custom_challenge_count()"                        },
    {"CRC_R_CUSTOMCHA_LIST",
     "Database::r_custom_challenge_list(startat,popularity,xuid)"                                        },
    {"CRC_A_CUSTOMCHA_LIST",               "Database::a_custom_challenge_list(uint*,name,"
                              "car,theme,event,popularity,nresult,xuid,xuid)"},
    {"CRC_R_CUSTOMCHA_LIST_HC",
     "Database::r_custom_challenge_list(startat,popularity,xuid,hc)"                                     },
    {"CRC_A_CUSTOMCHA_LIST_HC",
     "Database::a_custom_challenge_list(uint*,name,car,theme,event,popularity,"
      "nresult,xuid,xuid,byte)"                                                                          },
    {"CRC_R_CUSTOMCHA_CHECK",              "Database::r_custom_challenge_check(uint)"                    },
    {"CRC_A_CUSTOMCHA_CHECK",
     "Database::a_custom_challenge_check(uint,string,unique)"                                            },
    {"CRC_R_CUSTOMCHA_REQUESTCP",          "Database::r_custom_challenge_requestcp()"                    },
    {"CRC_A_CUSTOMCHA_REQUESTCP",          "Database::a_custom_challenge_requestcp()"                    },
    {"CRC_R_EBAY_CHECK",                   "Database::r_ebay_check()"                                    },
    {"CRC_A_EBAY_CHECK",                   "Database::a_ebay_check()"                                    },
};

static const WellknownCRCEntry kNewsCRCs[] = {
    {"CRC_R_GETNEWS",           "News::r_getnews(uint,uint)"                                       },
    {"CRC_A_GETNEWS",
     "News::a_getnews(byte,uint,uint,buffer_with_full_infos)"                                      },
    {"CRC_R_GETLASTNEWS",       "News::r_getlastnews(uint,uint,uint,int)"                          },
    {"CRC_R_GETLASTNEWSBUFFER",
     "News::r_getlastnewsbuffer(uint,uint,uint,int,int_paramLocalized)"                            },
    {"CRC_A_GETLASTNEWSBUFFER",
     "News::a_getlastnewsbuffer(uint,uint,uint,int)"                                               },
    {"CRC_NEWSBUFFER",          "News::newsbuffer({byte,uint,uint,buffer_with_full_"
                        "infos_with_localized_txt_title_param}...)"          },
    {"CRC_A_GETLASTNEWS",       "News::a_getlastnews(byte,uint,{uint}=NULL)"                       },
    {"CRC_R_CREATENEWS",        "News::r_createnews(uint,uint,uint,string,longlong,{"
                          "object|string},longlong,{object|string},byte,byte,"
                          "string,string,longlong,string,string,uint,uint)"},
    {"CRC_A_CREATENEWS",        "News::r_createnews(byte,uint,uint)"                               },
};

static const WellknownCRCEntry kCarDealersCRCs[] = {
    {"CRC_R_CARDEALER_SERVER",       "Actors::r_cardealer_server()"       },
    {"CRC_A_CARDEALER_SERVER",       "Actors::a_cardealer_server()"       },
    {"CRC_R_CARDEALER_FILTERCARS",
     "Actors::r_cardealer_filtercars(int* id_car)"                        },
    {"CRC_A_CARDEALER_FILTERCARS",
     "Actors::a_cardealer_filtercars(int* id_car)"                        },
    {"CRC_R_CARDEALER_REQUESTPRICE",
     "Actors::r_cardealer_requestprice(int id_car)"                       },
    {"CRC_A_CARDEALER_REQUESTPRICE",
     "Actors::a_cardealer_requestprice(int id_car)"                       },
    {"CRC_R_CARDEALER_BUY",          "Actors::r_cardealer_buy(int id_car)"},
    {"CRC_A_CARDEALER_BUY",          "Actors::a_cardealer_buy(int id_car)"},
};

static const WellknownCRCEntry kStatsCRCs[] = {
    {"CRC_R_STATS_SERVER",                 "Stats::r_stats_server()"               },
    {"CRC_A_STATS_SERVER",                 "Stats::a_stats_server()"               },
    {"CRC_R_STATS_TEAM_SET_SCORE",
     "Stats::r_stats_team_set_score(char,int,int,int,long)"                        },
    {"CRC_A_STATS_TEAM_SET_SCORE",         "Stats::a_stats_team_set_score(int,int)"},
    {"CRC_R_STATS_TEAM_LIST",              "Stats::r_stats_team_list()"            },
    {"CRC_A_STATS_TEAM_LIST",              "Stats::a_stats_team_list()"            },
    {"CRC_R_STATS_TEAM_AROUND",            "Stats::r_stats_team_around()"          },
    {"CRC_A_STATS_TEAM_AROUND",            "Stats::a_stats_team_around()"          },
    {"CRC_R_STATS_MEMBER_SET_SCORE",       "Stats::r_stats_member_set_score()"     },
    {"CRC_A_STATS_MEMBER_SET_SCORE",       "Stats::a_stats_member_set_score()"     },
    {"CRC_R_STATS_MEMBER_LIST",            "Stats::r_stats_member_list(xuid)"      },
    {"CRC_A_STATS_MEMBER_LIST",            "Stats::a_stats_member_list(xuid)"      },
    {"CRC_R_STATS_MEMBER_LIST_OLD",        "Stats::r_stats_member_list()"          },
    {"CRC_A_STATS_MEMBER_LIST_OLD",        "Stats::a_stats_member_list()"          },
    {"CRC_E_STATS_RANKTABLE_UPDATE",       "Stats::e_stats_ranktable_update()"     },
    {"CRC_E_STATS_USER_STATISTICS_UPDATE",
     "Stats::e_user_statistics_update_v2(object userrights)"                       },
    {"CRC_R_STATS_GETSERVERTIME",          "Stats::r_getservertime()"              },
    {"CRC_A_STATS_GETSERVERTIME",
     "Stats::a_getservertime(uint timesec,uint timesecgmt)"                        },
};

static const WellknownCRCEntry kRankCRCs[] = {
    {"CRC_R_RANKING_SERVER",               "Ranking::r_ranking_server()"                              },
    {"CRC_A_RANKING_SERVER",               "Ranking::a_ranking_server()"                              },
    {"CRC_R_UPDATE_STATS_SOLO",            "Ranking::r_update_stats_solo(int,byte,"
                                 "longlong,int,int,int,int,string)"    },
    {"CRC_A_UPDATE_STATS_SOLO",            "Ranking::a_update_stats_solo(int)"                        },
    {"CRC_R_UPDATE_STATS_MULTI",           "Ranking::r_update_stats_multi(byte,int,int,"
                                  "int,array,array,array,array,array)"},
    {"CRC_A_UPDATE_STATS_MULTI",           "Ranking::a_update_stats_multi(int)"                       },
    {"CRC_R_READ_STATS_SOLO_CHALL_RANK",
     "Ranking::r_read_stats_solo_chall_rank(byte,longlong,int,int)"                                   },
    {"CRC_R_READ_STATS_SOLO_CHALL_AROUND",
     "Ranking::r_read_stats_solo_chall_around(byte,longlong,int,int,int)"                             },
    {"CRC_R_READ_STATS_SOLO_CHALL_USERS",
     "Ranking::r_read_stats_solo_chall_users(byte,longlong,int,array)"                                },
    {"CRC_A_READ_STATS_SOLO_CHALL",
     "Ranking::a_read_stats_solo_chall(SoloChallResultHeader,"
      "SoloChallResultRow[])"                                                                         },
    {"CRC_R_READ_STATS_GLOBAL_RANK",
     "Ranking::r_read_stats_global_rank(byte,int,int,filters)"                                        },
    {"CRC_R_READ_STATS_GLOBAL_AROUND",
     "Ranking::r_read_stats_global_around(byte,int,int,int,filters)"                                  },
    {"CRC_R_READ_STATS_GLOBAL_USERS",
     "Ranking::r_read_stats_global_users(byte,int,array)"                                             },
    {"CRC_A_READ_STATS_GLOBAL",
     "Ranking::a_read_stats_global(GlobalResultHeader,GlobalResultRow[])"                             },
};

static const WellknownCRCEntry kSanityCheckCRCs[] = {
    {"CRC_R_CHECK_PHYS_AND_PACK",    "Check::r_check_phys(int,int,int)"},
    {"CRC_A_CHECK_PHYS_AND_PACK_V1",
     "Check::a_check_phys(int,int,longlong,float[,string])"            },
    {"CRC_A_CHECK_PHYS_AND_PACK_V2",
     "Check::a_check_phys_v2(int,int,int,longlong,float[,string])"     },
    {"CRC_A_CHECK_PHYS_AND_PACK_V3",
     "Check::a_check_phys_v3(int,int,int,int,longlong,float[,string])" },
    {"CRC_A_CHECK_PHYS_AND_PACK_V4",
     "Check::a_check_phys_v4(int,int,int,int,longlong,float,int,float,float[,"
      "string])"                                                       },
    {"CRC_E_CHECK_NO_ANSWER",        "Check::e_check_no_answer(int)"   },
    {"CRC_E_CHECK_BAD_PHYS",         "Check::e_check_bad_phys(int)"    },
    {"CRC_E_CHECK_INVALID_PACK",     "Check::e_check_invalid_pack(int)"},
    {"CRC_R_CHECK_STRING",           "Check::r_check_string(char*)"    },
    {"CRC_A_CHECK_STRING",           "Check::a_check_string(char*)"    },
};

static const WellknownCRCEntry kSaveCRCs[] = {
    {"CRC_R_SAVEGAME_SAVE",  "Savegame::r_save()" },
    {"CRC_A_SAVEGAME_SAVE",  "Savegame::a_save()" },
    {"CRC_R_SAVEGAME_CHECK", "Savegame::r_check()"},
    {"CRC_A_SAVEGAME_CHECK", "Savegame::a_check()"},
};

template <size_t N>
static void RegisterWellknownCRCs( const WellknownCRCEntry ( &entries )[N] ) {
    for ( const WellknownCRCEntry &entry : entries ) {
        gEdStoreBank.registerWellknownCRC(
            edNetRPC::MessageID( entry.pSignature ), entry.pName, 0u );
    }
}

static void RegisterCommonCRCs() {
    // FUN_0087e0d0
    RegisterWellknownCRCs( kCommonCRCs );
}

static void RegisterNewsCRCs() {
    // FUN_0087e900
    RegisterWellknownCRCs( kNewsCRCs );
}

static void RegisterCarDealersCRCs() {
    // FUN_0087ea00
    RegisterWellknownCRCs( kCarDealersCRCs );
}

static void RegisterStatsCRCs() {
    // FUN_0087eae0
    RegisterWellknownCRCs( kStatsCRCs );
}

static void RegisterRankCRCs() {
    // FUN_0087ecd0
    RegisterWellknownCRCs( kRankCRCs );
}

static void RegisterSanityCheckCRCs() {
    // FUN_0087ee50
    RegisterWellknownCRCs( kSanityCheckCRCs );
}

static void RegisterSaveCRCs() {
    // FUN_0087db80
    RegisterWellknownCRCs( kSaveCRCs );
}

CLobbyNetworkService::CLobbyNetworkService()
    : pDatabaseListener( nullptr ),
      bInitialized( false ),
      joinState( JS_None ),
      inviteMaxPlayers( 0 ),
      inviteGameID( 0u ),
      inviteSpotHashcode( 0ull ),
      pSessionListener( nullptr ),
      bWaitingPopupShown( false ),
      bServicesActive( false ),
      bP2PInit( false ) {}

void CLobbyNetworkService::initialize() {
    // FUN_00880030
    if ( bInitialized ) {
        return;
    }

    RegisterCommonCRCs();
    RegisterNewsCRCs();
    RegisterCarDealersCRCs();
    RegisterStatsCRCs();
    RegisterRankCRCs();
    RegisterSanityCheckCRCs();
    RegisterSaveCRCs();

    bInitialized = true;
    bServicesActive = true;
    if ( gpCP2PGameService->init() ) {
        bP2PInit = true;
        OTDU_LOG_INFO( "GET_CUR_P2P()->Init() succeded (UDP %u)\n",
                       gpCP2PGameService->getSocket().getLocalPort() );
    }
}

void CLobbyNetworkService::refresh() {
    // FUN_00880cf0
    if ( joinState == JS_Requested ) {
        joinState = JS_JoinPending;
        launchInviteSpot();
    } else if ( joinState == JS_JoinAsync ) {
        OTDU_LOG_DEBUG( "CLobbyNetworkService::Refresh(JoinAsync)->"
                        "GetSessionState()== e_SessionState_Joined\n" );
        gpCP2PGameService->setGameID( inviteGameID );
        gpCP2PGameService->setMaxPlayers( inviteMaxPlayers );
        gpCP2PGameService->setHostAddress( inviteHostAddress );
        gpCP2PGameService->changeSessionMode( CP2PGameService::SM_JoinP2P );
        joinState = JS_JoinP2P;
    } else if ( joinState == JS_JoinP2P &&
                !gpActiveGameMode->isMessageBoxVisible() ) {
        FlashPlayer *pGeneral = gpFlash->getFlashPlayer( "GENERAL" );
        if ( pGeneral != nullptr ) {
            bWaitingPopupShown = true;
            pGeneral->setVariableValue(
                "/:msg", gpDatabase->getStringByHashcode( 0, 0x3b863c2 ) );
            pGeneral->showFrame( "waiting_more", "/waiting", true );
        }
    }

    if ( bServicesActive ) {
        gpCP2PGameService->pollSocket();
    }

    if ( bP2PInit ) {
        gpCP2PGameService->refresh();
    }
    LobbySessionClient &lobbyClient = gOnline.getLobbySessionClient();
    if ( lobbyClient.isBusy() ) {
        lobbyClient.poll();
    }
}

void CLobbyNetworkService::launchInviteSpot() {
    // FUN_00880cf0 (JoinRequested)
    Spots &spots = gpScenaric->getSpotList();
    SpotMap *pSpot = spots.getWorldSpotChecked(
        spots.getSpotMapIndex( inviteSpotHashcode ) );
    if ( pSpot == nullptr ) {
        OTDU_LOG_WARN( "CLobbyNetworkService::Refresh(JoinRequested) ==> spot "
                       "is NULL\n" );
        return;
    }

    gpScenaric->setClubChallengeKind( 0 );
    IPlayerData *pSave = gpPlayerData->getLoadedSave();
    if ( pSave != nullptr && pSave->getAvatar() != nullptr ) {
        TestDrive::RebakePlayerAvatar();
    }

    if ( gpActiveGameMode != nullptr &&
         gpActiveGameMode->getCurrentGameMode() == GM_Map ) {
        static_cast<GMMap *>( gpActiveGameMode )->startSpotExit( pSpot );
        return;
    }

    Eigen::Vector4f position( pSpot->X, pSpot->Y, pSpot->Z, 1.0f );
    OTDU_LOG_DEBUG( "CLobbyNetworkService::Refresh(JoinRequested) ==> "
                    "Launching spot at pos x:%.2f y:%.2f z:%.2f\n",
                    pSpot->X, pSpot->Y, pSpot->Z );
    if ( gpWorld->isAreaStreamingEnabled() ) {
        gpWorld->setStreamingPositionPtr( nullptr );
        if ( gpWorldStreaming->isStreamingActive() ) {
            gpWorldStreaming->setStreamCenter( nullptr );
        }
    }
    gpWorld->setStreamingPosition( &position );
    if ( gpWorldStreaming->isStreamingActive() ) {
        gpWorldStreaming->setStreamCenter( nullptr );
        gpWorldStreaming->setStreamCenterPosition( position );
        gpWorldStreaming->updateStreaming();
    }

    StreamingManager *pStreaming = gpWorld->getStreamingManager();
    pStreaming->sectorManager.bNeedStreamUpdate = true;
    pStreaming->sectorManager.bDrawSector = false;
    pStreaming->sectorManager.bStreamSector = true;
    gpWorldStreaming->updateStreaming();

    gpScenaric->setCurrentSpotIndex( spots.getSpotMapIndex( pSpot->Hashcode ) );
    LaunchSpotLevel( pSpot, true );
}

void CLobbyNetworkService::terminate() {
    // FUN_0087c620
    bServicesActive = false;
    gpCP2PGameService->term();
    bWaitingPopupShown = false;
    bP2PInit = false;
}

void CLobbyNetworkService::resetCreateJoinRequestState() {
    // FUN_0087fb80
    OTDU_LOG_DEBUG( "CLobbyNetworkService::ResetCreateJoinRequestState()\n" );
    joinState = JS_None;
    if ( bWaitingPopupShown ) {
        bWaitingPopupShown = false;
        FlashPlayer *pGeneral = gpFlash->getFlashPlayer( "GENERAL" );
        if ( pGeneral != nullptr ) {
            pGeneral->showFrame( "w_out", "/waiting", false );
        }
    }
}

bool CLobbyNetworkService::startGame() {
    // FUN_0087f350
    for ( int32_t i = 0; i < gpCP2PGameService->getMaxPlayers(); i++ ) {
        P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( i );
        if ( pPlayer->isActive() ) {
            pPlayer->setInLobby( false );
        }
    }

    gpEdNetGamespyManager->updateSessionInfo(
        uint16_t( gpCP2PGameService->getSessionPlayerCount() ),
        edNetSessionTDU::GS_InProgress );
    gpCP2PGameService->changeSessionMode(
        CP2PGameService::SM_FromCurrentListKeepCarstate );
    gpCP2PGameService->setLobbying( false );

    EventParameters &eventParameters = gpScenaric->getSelectedEventParameters();
    eventParameters.setRequestedName(
        gpCP2PGameService->getSessionChallengeName() );
    eventParameters.setSource( EventParameters::ES_IGEFile );
    eventParameters.setField124( kOnlineEventField124 );
    gpTestDriveInstance->setNextGameMode( GM_Mission );
    gpActiveGameMode->requestExit();
    return true;
}

void CLobbyNetworkService::setSpectatorOrPlayerOnJoin() {
    // FUN_00880130
    // NOTE: Retail only runs this with GM_Lobby active and does not check it.
    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    if ( gpActiveGameMode == nullptr || pLocal == nullptr ||
         gpActiveGameMode->getCurrentGameMode() != GM_Lobby ) {
        OTDU_LOG_DEBUG( "CLobbyNetworkService::SetSpectatorOrPlayerOnJoin() "
                        "==> Null pointers\n" );
        return;
    }

    GMLobby *pLobby = static_cast<GMLobby *>( gpActiveGameMode );
    if ( !gpCP2PGameService->isLobbying() ) {
        OTDU_LOG_DEBUG( "CLobbyNetworkService::SetSpectatorOrPlayerOnJoin() "
                        "==> Spectator mode\n" );
        pLobby->setLobbyState( GMLobby::LS_SpectatorView );
        gpCP2PGameService->setGhostingDisabled(
            gpEdNetGamespyManager->getSessionDesc().Collisions == 0 );
        pLocal->setInLobby( true );
        gpCP2PGameService->sendPlayerState();
        return;
    }

    OTDU_LOG_DEBUG( "CLobbyNetworkService::SetSpectatorOrPlayerOnJoin() ==> "
                    "Player view mode\n" );
    pLocal->setInLobby( true );
    pLobby->setLobbyState( GMLobby::LS_PlayersView );
}

void CLobbyNetworkService::declareEvent(
    const uint16_t eventID, const CP2PGameService::LobbyEventParams &params ) {
    // FUN_0087ff60
    gpCP2PGameService->declareEvent( eventID, params );
    if ( eventID == LE_HostQuit ) {
        gpEdNetGamespyManager->deleteSessionMultiChallenge();
    }
}

void CLobbyNetworkService::onNetworkEvent(
    const uint16_t eventID,
    const int32_t senderIndex,
    const CP2PGameService::LobbyEventParams &params ) {
    // FUN_00806820
    static constexpr uint64_t kKickedHashcode = 0x520674ull;
    static constexpr int32_t kKickedDatabaseIndex = 0xb;

    switch ( eventID ) {
    case LE_PlayerIsReady: {
        P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( senderIndex );
        if ( pPlayer != nullptr ) {
            pPlayer->setReady( params.Values[0] != 0u );
        }
        gpCP2PGameService->getGameDataNotifiable().notify(
            MngLobby::kSessionDataChanged );
        OTDU_LOG_DEBUG( "OnNetworkEvent Notify PLAYER_IS_READY\n" );
        return;
    }
    case LE_CarHasChanged:
        gpCP2PGameService->installDeclaredCar( senderIndex, params );
        gpCP2PGameService->getGameDataNotifiable().notify(
            MngLobby::kSessionDataChanged );
        OTDU_LOG_DEBUG( "OnNetworkEvent Notify CAR_HAS_CHANGED\n" );
        return;
    case LE_Launch:
        if ( gpCP2PGameService->getSessionMode() == CP2PGameService::SM_None ) {
            return;
        }
        gpCP2PGameService->setRaceLaunched( true );
        gpCP2PGameService->setGhostingDisabled(
            gpEdNetGamespyManager->getSessionDesc().Collisions == 0 );
        gpCP2PGameService->setCorrectionMode(
            gNetworkTimings[gActiveNetworkTimings].CorrectionActive );
        gpScenaric->setFromGameInvite( true );
        // NOTE: StartGame always succeeds, so the "launch failed" prompt
        // (0x3987fb2) shown from GM_Mission is dead code.
        startGame();
        return;
    case LE_Kick: {
        const int32_t target = int32_t( params.Values[0] );
        P2PPlayer *pTarget = gpCP2PGameService->getPlayer( target );
        if ( pTarget == nullptr || !pTarget->isActive() ||
             gpCP2PGameService->getLocalPlayerIndex() != target ) {
            return;
        }
        TestDrive::DisplayModalPrompt(
            false, kKickedHashcode, kKickedDatabaseIndex, nullptr, nullptr,
            nullptr, 0, nullptr, true, false, MPT_Warning, gpFlashMessageBox );
        gOnline.getLobbySessionClient().leave();
        GMLobby *pLobby = GetActiveLobby();
        if ( gpTestDriveInstance->getActiveGameMode() == GM_Lobby &&
             pLobby != nullptr ) {
            pLobby->leaveLobbySession();
            if ( gpScenaric->getClubChallengeKind() != 0 ) {
                pLobby->quitLobby();
            }
        }
        if ( gpScenaric->getClubChallengeKind() == 0 ) {
            FlashPlayer *pChallenge = gpFlash->getFlashPlayer( "CHALLENG" );
            if ( pChallenge != nullptr ) {
                pChallenge->showFrame( "multi", "/", true );
            }
        }
        return;
    }
    default:
        return;
    }
}
