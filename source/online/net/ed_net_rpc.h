#pragma once

namespace edNetRPC {
    uint16_t MessageID( const char *pSignature );

    // edNetServiceHandlerAction
    uint16_t RCallAction();
    uint16_t RCallActionUnreliable();
    uint16_t ACallAction();
    uint16_t ACallActionWithNetBufferID();
    uint16_t ECallActionAck();

    // edNetServiceNetBuffer
    uint16_t RGetNetBuffer();
    uint16_t AGetNetBuffer();
    uint16_t EGetNetBufferAck();

    // edNetServiceHandlerEcho
    uint16_t REcho();
    uint16_t AEcho();

    // coreresquests service discovery
    uint16_t RGetRequestHandlersEx();
    uint16_t AGetRequestHandlersEx();
    uint16_t RLogStat();

    // Stats server time (photo upload frequency)
    uint16_t RGetServerTime();
    uint16_t AGetServerTime();

    // Database (USERDATABASE handler): login
    uint16_t RLoginPC();
    uint16_t ALogin();
    uint16_t RNewGame();

    // Database (USERDATABASE handler): eBay. Only the _group request variants
    // are sent; each reply keeps the retail non-group name.
    uint16_t REbayQueryCount2Group();
    uint16_t AEbayQueryCount();
    uint16_t REbayQuery2Group();
    uint16_t AEbayQuery();
    uint16_t REbayHistoBuyQueryCountGroup();
    uint16_t AEbayHistoBuyQueryCount();
    uint16_t REbayHistoBuyQueryGroup();
    uint16_t AEbayHistoBuyQuery();
    uint16_t REbayHistoSellQueryCountGroup();
    uint16_t AEbayHistoSellQueryCount();
    uint16_t REbayHistoSellQueryGroup();
    uint16_t AEbayHistoSellQuery();
    uint16_t REbaySell();
    uint16_t AEbaySell();
    uint16_t REbayRemoveSell();
    uint16_t AEbayRemoveSell();
    uint16_t REbayBuy();
    uint16_t AEbayBuy();
    uint16_t REbayCheck();
    uint16_t AEbayCheck();
    uint16_t RDriverData();
    uint16_t ADriverData();

    // News
    uint16_t RGetLastNewsBuffer();
    uint16_t AGetLastNewsBuffer();
    uint16_t NewsBuffer();
    uint16_t ENotifyNews();
    uint16_t RNotifyUser();

    // Replay streams ("TDU TV")
    uint16_t RCreateReplayStream();
    uint16_t ACreateReplayStream();
    uint16_t ROpenReplayStream();
    uint16_t AOpenReplayStream();
    uint16_t RReliableAppendReplayStream();
    uint16_t AReliableAppendReplayStream();
    uint16_t EUnreliableAppendReplayStream();
    uint16_t RCloseReplayStream();
    uint16_t ACloseReplayStream();
    uint16_t ROpenViewerStream();
    uint16_t AOpenViewerStream();
    uint16_t RGetNextResource();
    uint16_t AGetNextResource();
    uint16_t Resource();
    uint16_t EOpenReplayStreamCmd();
    uint16_t ECloseReplayStreamCmd();
    uint16_t EdNetClientV3();

    // TEAM service (clubs) + News::r_createnews
    uint16_t RStatsMemberList();
    uint16_t AStatsMemberList();
    uint16_t AStatsMemberListPlain();
    uint16_t RStatsMemberSetScore();
    uint16_t RStatsTeamAround();
    uint16_t AStatsTeamAround();
    uint16_t RStatsTeamList();
    uint16_t AStatsTeamList();
    uint16_t RStatsTeamSetScore();
    uint16_t AStatsTeamSetScore();
    uint16_t RFriendsTeams();
    uint16_t AFriendsTeams();
    uint16_t RTeamMemberEnum();
    uint16_t ATeamMemberEnum();
    uint16_t RTeamMemberDetails();
    uint16_t ATeamMemberDetails();
    uint16_t RTeamMemberUpdate();
    uint16_t ATeamMemberUpdate();
    uint16_t RTeamMemberDelete();
    uint16_t ATeamMemberDelete();
    uint16_t RTeamMemberAdd();
    uint16_t ATeamMemberAdd();
    uint16_t RTeamDetails();
    uint16_t ATeamDetails();
    uint16_t RTeamUpdate();
    uint16_t ATeamUpdate();
    uint16_t RTeamDelete();
    uint16_t ATeamDelete();
    uint16_t RTeamAdd();
    uint16_t ATeamAdd();
    uint16_t RTeamExist();
    uint16_t ATeamExist();
    uint16_t RCreateNews();
    uint16_t ACreateNews();

    // GMClub P2P club session actions (DAT_014d5c38..DAT_014d5c44)
    uint16_t EAvatarConfig();
    uint16_t EMemberState();
    uint16_t EMemberStateError();
    uint16_t EExcludeMember();
    uint16_t EDeleteClub();
    uint16_t ENamePresident();
    uint16_t ENameVicePresident();

    // edNetResourceORB (PTS/PUS storage handlers): file transfer
    uint16_t ROpenFile();
    uint16_t AOpenFile();
    uint16_t RGetFile();
    uint16_t AGetFile();
    uint16_t RPutFile();
    uint16_t APutFile();
    uint16_t RFileExists();
    uint16_t AFileExists();
    uint16_t RRenameFile();
    uint16_t ARenameFile();

    uint16_t RCustomChallengeRequestCP();
    uint16_t ACustomChallengeRequestCP();
    uint16_t RCustomChallengeCheck();
    uint16_t ACustomChallengeCheck();
    uint16_t RCustomChallengeList();
    uint16_t ACustomChallengeList();
    uint16_t RCustomChallengeCount();
    uint16_t ACustomChallengeCount();
    uint16_t RCustomChallengeIsValid();
    uint16_t ACustomChallengeIsValid();
    uint16_t ECustomChallengeParticipate();
    uint16_t ECustomChallengeClear();
    uint16_t RCustomChallengeSetCP();
    uint16_t ACustomChallengeSetCP();
    uint16_t RCustomChallengeSetTime();
    uint16_t ACustomChallengeSetTime();
    uint16_t ECustomChallengeSet();
    uint16_t RGetDriverInfos();
    uint16_t AGetDriverInfos();
    uint16_t RLoginChanged();
    uint16_t ALoginChanged();
    uint16_t CheckRCheckString();
    uint16_t CheckACheckString();

    // Stats / Savegame (sent right after login, never waited on)
    uint16_t EUserStatisticsUpdateV2();
    uint16_t UserStatisticsV1();
    // Ranking (leaderboards)
    uint16_t RankingRUpdateStatsSolo();
    uint16_t RankingAUpdateStatsSolo();
    uint16_t RankingRUpdateStatsMulti();
    uint16_t RankingAUpdateStatsMulti();
    uint16_t RankingRReadSoloChallRank();
    uint16_t RankingRReadSoloChallAround();
    uint16_t RankingRReadSoloChallUsers();
    uint16_t RankingAReadSoloChall();
    uint16_t RankingRReadGlobalRank();
    uint16_t RankingRReadGlobalAround();
    uint16_t RankingRReadGlobalUsers();
    uint16_t RankingAReadGlobal();

    // Check (anti-cheat)
    uint16_t CheckRCheckPhys();
    uint16_t CheckEBadPhys();
    uint16_t CheckEInvalidPack();
    uint16_t CheckENoAnswer();
    uint16_t CheckACheckPhysV4();

    uint16_t SavegameRCheck();
    uint16_t SavegameACheck();
    uint16_t SavegameRSave();
    uint16_t SavegameASave();
    uint16_t UserStatisticsExtraDatasV1();

    // P2P
    uint16_t PlayerDesc();
    uint16_t ExtendedInfoGamespy();
    uint16_t SessionClientV3();
    uint16_t RP2PLogin();
    uint16_t AP2PLogin();
    uint16_t CurrentSessionInfos();
    uint16_t EIncomingPlayer();
    uint16_t EKeepAlive();
    uint16_t ELeavingPlayer();
    uint16_t EP2PPlayerState();
    uint16_t ENewConfig();
    uint16_t EPlayerPos();
    uint16_t EPlayerPosLobby();
    uint16_t ECarHasChanged();
    uint16_t EPlayerHonking();
    uint16_t EViewpointUpdate();
    uint16_t EVoicePacket();
    uint16_t EWeatherSync();
    uint16_t EPlayerWindows();
    uint16_t EPlayerLights(); // OTDU_ADDITION
    uint16_t RMessage();
    uint16_t RRetimePhysicVariable();
    uint16_t RMinimalUpdate();
    uint16_t EIamTheNewGameMaster();
    uint16_t RRoundTripUpdate();
    uint16_t RP2PProbe();
    uint16_t AP2PProbe();
    uint16_t ARoundTripUpdate();
    uint16_t EGameObjectDico();
    uint16_t RCheckThisPlayer();
    uint16_t EDeclarePlayerState();
    uint16_t EStartSignal();
    uint16_t EGMechanics();
    uint16_t EUpdateSession();
    uint16_t RDeclareEvent();
    uint16_t SessionTDU();
    uint16_t RCreate();
    uint16_t ACreate();
    uint16_t RSearchEx();
    uint16_t ASearch();
    uint16_t RJoinFree();
    uint16_t AJoinFree();
    uint16_t RUpdate();
    uint16_t RDelete();
    uint16_t ChallengeSearchFilter();
    uint16_t EInterClubInfo();
    uint16_t RJoinInterClub();
    uint16_t AJoinInterClub();
    uint16_t RCreateInterClub();
    uint16_t ACreateInterClub();
    uint16_t RFindJoinInterClub();
    uint16_t AFindJoinInterClub();
    uint16_t RInterClubInfo();
    uint16_t ACheckThisPlayer();

    // CP2PFreeRideMgr (peer to peer)
    uint16_t EFreeRideElectConfirm();
    uint16_t EFreeRideElectCreateFromThisSession();
    uint16_t RLockStateWith();
    uint16_t RAskLockStateWith();
    uint16_t AAskLockStateWith();
    uint16_t RAskIsolate();
    uint16_t AAskIsolate();
    uint16_t RIsolateOrder();

    // Instant challenges (peer to peer)
    uint16_t IChallengeYou();
    uint16_t ChallengeRefused();
    uint16_t StartPosition();
    uint16_t StartPositionNR2();
    uint16_t CancelIC();
    uint16_t LetsGoIC();

    // SessionMaster (GAMEMASTER handler)
    uint16_t RCreateOrJoinFreeRideEx();
    uint16_t ACreateOrJoinFreeRide();
    uint16_t RUpdateFreeRide();
    uint16_t ENotify();
    uint16_t RGetSessionInfos();
    uint16_t AGetSessionInfos();
    uint16_t RSessionDensity();
    uint16_t ASessionDensity();
    uint16_t EUpdateSpotDensityByID();
    uint16_t EP2PInvite();
    uint16_t EQueryP2P();
    uint16_t ERequestNatForward();
    uint16_t EUpdateGameSessionPlayerInfosEx();
    uint16_t SessionFreeRide();
    uint16_t SessionMasterBlackList();
    uint16_t CreateOrJoinExtraInfosEx();
    uint16_t GameSessionExtraInfos();

    // Actors (CARDEALER service)
    uint16_t RCarDealerFilterCars();
    uint16_t ACarDealerFilterCars();
    uint16_t RCarDealerBuy();

    // Friends (TEAM service)
    uint16_t RFriendsGetIDs();
    uint16_t AFriendsGetIDs();

    // UserMap / GPSTracker
    uint16_t EUpdateUser();
    uint16_t RTrackUsers();
    uint16_t ATrackUsers();
    uint16_t RGetDensityMapByLevelEx2Plus();
    uint16_t AGetDensityMapByLevelEx2Plus();

    static constexpr uint32_t kMaxRequestHandlers = 128;

    // Signatures requested by the client during service discovery, in slot
    // order (slot 22 is shared by CHECK_SERVER and SAVEGAME_SERVER).
    static constexpr const char *kRequestHandlerSignatures[] = {
        "coreresquests::r_log(string server_name,string hostname_in,string "
        "txt)",
        "coreresquests::r_gettime()",
        "gpstracker::r_get_density_map_by_level(byte level)",
        "Database::r_login(string,string,uint,ulonglong)"
        "WithEbayStatusAndTeamSpotHashAndRegion",
        "coreresquests::e_update_user(uint user_id_in, uint team_id_in, string "
        "gamertag_in, int nat_type, ULONGLONG xuid, short client_type, float "
        "coord_x_in, float coord_z_in, int level_in, int car_type_in, uint "
        "game_id_in, edU64 car_cat)",
        "coreresquests::team_r_team_add(uint user_id_in, STeamDetails "
        "team_details_in)",
        "News::r_getnews(uint,uint)",
        "coreresquests::r_create_replay_stream(uint user_id_in,string "
        "user_name_in,string stream_name_in,object playerdata = NULL)",
        "Actors::r_cardealer_server()",
        "Stats::r_stats_server()",
        "PUS/TDU/0",
        "PUS/TDU/1",
        "PUS/TDU/2",
        "PUS/TDU/3",
        "PUS/TDU/4",
        "PUS/TDU/5",
        "PUS/TDU/6",
        "PUS/TDU/7",
        "PUS/TDU/8",
        "PUS/TDU/9",
        "PTS/TDU",
        "Ranking::r_ranking_server()",
        "Check::r_check_phys(int,int,int)",
    };
    static constexpr uint32_t kNumRequestHandlerSignatures =
        sizeof( kRequestHandlerSignatures ) / sizeof( const char * );
} // namespace edNetRPC
