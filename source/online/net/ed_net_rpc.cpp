#include "shared.h"
#include "ed_net_rpc.h"

#include "core/hash/crc32.h"

#define OTDU_NET_MESSAGE_ID( name, signature )                                 \
    uint16_t name() {                                                          \
        static const uint16_t kID = MessageID( signature );                    \
        return kID;                                                            \
    }

namespace edNetRPC {
    uint16_t MessageID( const char *pSignature ) {
        return uint16_t( TestDriveCRC32( pSignature ) );
    }

    OTDU_NET_MESSAGE_ID(
        RCallAction,
        "edNetServiceHandlerAction::r_callaction(uint,uint,object)" )
    OTDU_NET_MESSAGE_ID(
        RCallActionUnreliable,
        "edNetServiceHandlerAction::r_callaction_unreliable(object)" )
    OTDU_NET_MESSAGE_ID(
        ACallAction,
        "edNetServiceHandlerAction::a_callaction(uint,object=NULL)" )
    OTDU_NET_MESSAGE_ID( ACallActionWithNetBufferID,
                         "edNetServiceHandlerAction::a_callaction_with_"
                         "netbufferid(uint,uint,object=NULL)" )
    OTDU_NET_MESSAGE_ID( ECallActionAck,
                         "edNetServiceHandlerAction::e_callaction_ack(uint)" )

    OTDU_NET_MESSAGE_ID(
        RGetNetBuffer,
        "edNetServiceNetBuffer::r_get_ednetbuffer(uint bufferid,uint offset)" )
    OTDU_NET_MESSAGE_ID(
        AGetNetBuffer,
        "edNetServiceNetBuffer::a_get_ednetbuffer(uint bufferid,byte "
        "errcode,{uint offset,uint totalsize,ushort buffer_crc,buffer}=NULL)" )
    OTDU_NET_MESSAGE_ID(
        EGetNetBufferAck,
        "edNetServiceNetBuffer::e_get_ednetbuffer_ack(uint bufferid)" )

    OTDU_NET_MESSAGE_ID(
        RLoginPC,
        "Database::r_login_pc(string,string,uint,ulonglong,byte,string)" )
    OTDU_NET_MESSAGE_ID( ALogin, "Database::a_login(byte,uint,uint)" )
    OTDU_NET_MESSAGE_ID( RNewGame, "Database::r_newgame(uint)" )

    OTDU_NET_MESSAGE_ID( RCarDealerFilterCars,
                         "Actors::r_cardealer_filtercars(int* id_car)" )
    OTDU_NET_MESSAGE_ID( ACarDealerFilterCars,
                         "Actors::a_cardealer_filtercars(int* id_car)" )
    OTDU_NET_MESSAGE_ID( RCarDealerBuy, "Actors::r_cardealer_buy(int id_car)" )

    OTDU_NET_MESSAGE_ID( REbayQueryCount2Group,
                         "Database::r_ebayquerycount2(uint,uint)_group" )
    OTDU_NET_MESSAGE_ID( AEbayQueryCount, "Database::a_ebayquerycount(byte)" )
    OTDU_NET_MESSAGE_ID( REbayQuery2Group,
                         "Database::r_ebayquery2(uint,uint,uint,uint)_"
                         "packhcode_deluxe_odometer_deluxesec2_group" )
    OTDU_NET_MESSAGE_ID( AEbayQuery,
                         "Database::a_ebayquery(uint,uint,uint,uint)_"
                         "packhcode_deluxe_odometer_deluxesec2" )
    OTDU_NET_MESSAGE_ID( REbayHistoBuyQueryCountGroup,
                         "Database::r_ebayhistobuyquerycount(uint,uint)_group" )
    OTDU_NET_MESSAGE_ID( AEbayHistoBuyQueryCount,
                         "Database::a_ebayhistobuyquerycount(uint,uint)" )
    OTDU_NET_MESSAGE_ID(
        REbayHistoBuyQueryGroup,
        "Database::r_ebayhistobuyquery(uint,uint)_deluxe_group" )
    OTDU_NET_MESSAGE_ID( AEbayHistoBuyQuery,
                         "Database::a_ebayhistobuyquery(uint,uint)_deluxe" )
    OTDU_NET_MESSAGE_ID(
        REbayHistoSellQueryCountGroup,
        "Database::r_ebayhistosellquerycount(uint,uint)_group" )
    OTDU_NET_MESSAGE_ID( AEbayHistoSellQueryCount,
                         "Database::a_ebayhistosellquerycount(uint,uint)" )
    OTDU_NET_MESSAGE_ID(
        REbayHistoSellQueryGroup,
        "Database::r_ebayhistosellquery(uint,uint)_deluxe_group" )
    OTDU_NET_MESSAGE_ID( AEbayHistoSellQuery,
                         "Database::a_ebayhistosellquery(uint,uint)_deluxe" )
    OTDU_NET_MESSAGE_ID( REbaySell,
                         "Database::r_ebaysell(uint,uint,uint)_packhcode_"
                         "deluxe_odometer_deluxesec2" )
    OTDU_NET_MESSAGE_ID( AEbaySell,
                         "Database::a_ebaysell(byte,uint)_packhcode_deluxe_"
                         "odometer_deluxesec2" )
    OTDU_NET_MESSAGE_ID( REbayRemoveSell, "Database::r_ebayremovesell(uint)" )
    OTDU_NET_MESSAGE_ID( AEbayRemoveSell,
                         "Database::a_ebayremovesell(byte,uint)" )
    OTDU_NET_MESSAGE_ID( REbayBuy,
                         "Database::r_ebaybuy(uint,uint,uint,uint)_packhcode_"
                         "deluxe_odometer_deluxesec2" )
    OTDU_NET_MESSAGE_ID( AEbayBuy,
                         "Database::a_ebaybuy(uint,uint,uint,uint)whithCarInfo_"
                         "packhcode_deluxe_odometer_deluxesec2" )
    OTDU_NET_MESSAGE_ID( REbayCheck, "Database::r_ebay_check()" )
    OTDU_NET_MESSAGE_ID( AEbayCheck, "Database::a_ebay_check()" )
    OTDU_NET_MESSAGE_ID( RDriverData, "Database::r_driverdata(uint)" )
    OTDU_NET_MESSAGE_ID( ADriverData, "Database::a_driverdata(uint)" )

    OTDU_NET_MESSAGE_ID(
        RGetLastNewsBuffer,
        "News::r_getlastnewsbuffer(uint,uint,uint,int,int_paramLocalized)" )
    OTDU_NET_MESSAGE_ID( AGetLastNewsBuffer,
                         "News::a_getlastnewsbuffer(uint,uint,uint,int)" )
    OTDU_NET_MESSAGE_ID( NewsBuffer,
                         "News::newsbuffer({byte,uint,uint,buffer_with_full_"
                         "infos_with_localized_txt_title_param}...)" )
    OTDU_NET_MESSAGE_ID( ENotifyNews, "News::e_notifynews()" )

    OTDU_NET_MESSAGE_ID( RCreateReplayStream,
                         "coreresquests::r_create_replay_stream(uint "
                         "user_id_in,string user_name_in,string "
                         "stream_name_in,object playerdata = NULL)" )
    OTDU_NET_MESSAGE_ID( ACreateReplayStream,
                         "coreresquests::a_create_replay_stream(byte errcode, "
                         "uint stream_id_out)" )
    OTDU_NET_MESSAGE_ID( ROpenReplayStream,
                         "coreresquests::r_open_replay_stream(uint "
                         "user_id_in,string user_name_in,uint "
                         "stream_id_in,object playerdata = NULL)" )
    OTDU_NET_MESSAGE_ID( AOpenReplayStream,
                         "coreresquests::a_open_replay_stream(byte errcode, "
                         "uint stream_id_out)" )
    OTDU_NET_MESSAGE_ID( RReliableAppendReplayStream,
                         "coreresquests::r_reliableappend_replay_stream(uint "
                         "stream_id_in,object store)" )
    OTDU_NET_MESSAGE_ID(
        AReliableAppendReplayStream,
        "coreresquests::a_reliableappend_replay_stream(byte errcode)" )
    OTDU_NET_MESSAGE_ID( EUnreliableAppendReplayStream,
                         "coreresquests::e_unreliableappend_replay_stream(uint "
                         "stream_id_in,object store)" )
    OTDU_NET_MESSAGE_ID(
        RCloseReplayStream,
        "coreresquests::r_close_replay_stream(uint stream_id_in)" )
    OTDU_NET_MESSAGE_ID( ACloseReplayStream,
                         "coreresquests::a_close_replay_stream(byte "
                         "errcode,uint stream_id_in)" )
    OTDU_NET_MESSAGE_ID( ROpenViewerStream,
                         "coreresquests::r_open_viewer_stream(uint "
                         "user_id_in,string user_name_in,uint stream_id_in)" )
    OTDU_NET_MESSAGE_ID( AOpenViewerStream,
                         "coreresquests::a_open_viewer_stream(byte "
                         "errcode,object streamstate= NULL)" )
    OTDU_NET_MESSAGE_ID( RGetNextResource,
                         "coreresquests::r_getnext_resource(uint "
                         "current_resourceID,string filter_prefix,uint "
                         "crc_res_type)" )
    OTDU_NET_MESSAGE_ID( AGetNextResource,
                         "coreresquests::a_getnext_resource(byte "
                         "errcode,object orb_resource=NULL)" )
    OTDU_NET_MESSAGE_ID( Resource,
                         "coreresquests::resource(string resname,ednetclient "
                         "owner,uint crc_res_type,uint revision,string "
                         "displayname)" )
    OTDU_NET_MESSAGE_ID(
        EOpenReplayStreamCmd,
        "CP2GameAction::e_openreplaystream_cmd(uint streamid)" )
    OTDU_NET_MESSAGE_ID(
        ECloseReplayStreamCmd,
        "CP2GameAction::e_closereplaystream_cmd(uint streamid)" )
    OTDU_NET_MESSAGE_ID( EdNetClientV3, "edNetClient::edNetClientV3()" )

    // Stats club rankings (DAT_f1a648..DAT_f1a7dc)
    OTDU_NET_MESSAGE_ID( RStatsMemberList, "Stats::r_stats_member_list(xuid)" )
    OTDU_NET_MESSAGE_ID( AStatsMemberList, "Stats::a_stats_member_list(xuid)" )
    OTDU_NET_MESSAGE_ID( AStatsMemberListPlain, "Stats::a_stats_member_list()" )
    OTDU_NET_MESSAGE_ID( RStatsMemberSetScore,
                         "Stats::r_stats_member_set_score()" )
    OTDU_NET_MESSAGE_ID( RStatsTeamAround, "Stats::r_stats_team_around()" )
    OTDU_NET_MESSAGE_ID( AStatsTeamAround, "Stats::a_stats_team_around()" )
    OTDU_NET_MESSAGE_ID( RStatsTeamList, "Stats::r_stats_team_list()" )
    OTDU_NET_MESSAGE_ID( AStatsTeamList, "Stats::a_stats_team_list()" )
    OTDU_NET_MESSAGE_ID(
        RStatsTeamSetScore,
        "Stats::r_stats_team_set_score(char,int,int,int,long)" )
    OTDU_NET_MESSAGE_ID( AStatsTeamSetScore,
                         "Stats::a_stats_team_set_score(int,int)" )

    OTDU_NET_MESSAGE_ID( RFriendsTeams,
                         "coreresquests::club_r_friends_teams(uint user_id_in, "
                         "uint nb_friends, uint *friends_ids)" )
    OTDU_NET_MESSAGE_ID( AFriendsTeams,
                         "coreresquests::club_a_friends_teams(TeamResult "
                         "res_out, char *buffer_out)" )
    OTDU_NET_MESSAGE_ID( RTeamMemberEnum,
                         "coreresquests::team_r_teammember_enum(uint "
                         "user_id_in, uint team_id_in)" )
    OTDU_NET_MESSAGE_ID( ATeamMemberEnum,
                         "coreresquests::team_a_teammember_enum(int "
                         "nb_members_out, char *buffer_out)" )
    OTDU_NET_MESSAGE_ID( RTeamMemberDetails,
                         "coreresquests::team_r_teammember_details(uint "
                         "user_id_in, uint member_id_in)" )
    OTDU_NET_MESSAGE_ID( ATeamMemberDetails,
                         "coreresquests::team_a_teammember_details(TeamResult "
                         "res_out, STeamMemberDetails member_details_out)" )
    OTDU_NET_MESSAGE_ID( RTeamMemberUpdate,
                         "coreresquests::team_r_teammember_update(uint "
                         "user_id_in, STeamMemberDetails member_details_in)" )
    OTDU_NET_MESSAGE_ID(
        ATeamMemberUpdate,
        "coreresquests::team_a_teammember_update(TeamResult res_out)" )
    OTDU_NET_MESSAGE_ID( RTeamMemberDelete,
                         "coreresquests::club_r_teammember_delete(uint "
                         "user_id_in, uint team_id_in, uint member_id_in)" )
    OTDU_NET_MESSAGE_ID(
        ATeamMemberDelete,
        "coreresquests::club_a_teammember_delete(TeamResult res_out)" )
    OTDU_NET_MESSAGE_ID( RTeamMemberAdd,
                         "coreresquests::team_r_teammember_add(uint "
                         "user_id_in, STeamMemberDetails member_details_in)" )
    OTDU_NET_MESSAGE_ID( ATeamMemberAdd,
                         "coreresquests::team_a_teammember_add(TeamResult "
                         "res_out, STeamMemberDetails member_details_out)" )
    OTDU_NET_MESSAGE_ID(
        RTeamDetails,
        "coreresquests::club_r_team_details(uint user_id_in, uint team_id_in)" )
    OTDU_NET_MESSAGE_ID( ATeamDetails,
                         "coreresquests::club_a_team_details(TeamResult "
                         "res_out, STeamDetails team_details_out)" )
    OTDU_NET_MESSAGE_ID( RTeamUpdate,
                         "coreresquests::club_r_team_update(uint user_id_in, "
                         "STeamDetails team_details_in)" )
    OTDU_NET_MESSAGE_ID(
        ATeamUpdate, "coreresquests::club_a_team_update(TeamResult res_out)" )
    OTDU_NET_MESSAGE_ID(
        RTeamDelete,
        "coreresquests::club_r_team_delete(uint user_id_in, uint team_id_in)" )
    OTDU_NET_MESSAGE_ID(
        ATeamDelete, "coreresquests::club_a_team_delete(TeamResult res_out)" )
    OTDU_NET_MESSAGE_ID( RTeamAdd,
                         "coreresquests::team_r_team_add(uint user_id_in, "
                         "STeamDetails team_details_in)" )
    OTDU_NET_MESSAGE_ID( ATeamAdd,
                         "coreresquests::team_a_team_add(TeamResult res_out, "
                         "STeamDetails team_details_out)" )
    OTDU_NET_MESSAGE_ID( RTeamExist,
                         "coreresquests::club_r_team_exist(uint user_id_in, "
                         "STeamDetails team_details_in)" )
    OTDU_NET_MESSAGE_ID(
        ATeamExist, "coreresquests::club_a_team_exist(TeamResult res_out)" )
    OTDU_NET_MESSAGE_ID( RCreateNews,
                         "News::r_createnews(uint,uint,uint,string,longlong,{"
                         "object|string},longlong,{object|string},byte,byte,"
                         "string,string,longlong,string,string,uint,uint)" )
    OTDU_NET_MESSAGE_ID( ACreateNews, "News::r_createnews(byte,uint,uint)" )
    OTDU_NET_MESSAGE_ID(
        EAvatarConfig,
        "avatarconfig::avatarconfig(edU32 style,edU32 body,edU32 skin,edU16 "
        "eye,edU12.4 _clotheID[2][9],_color,edU8 opfaceParam[31],edU8 "
        "moto_clothes)" )
    OTDU_NET_MESSAGE_ID( EMemberState,
                         "gmclub::memberstate(edU32 game_index,edU32 "
                         "player_index, bool host,edU32 spot_index)" )
    OTDU_NET_MESSAGE_ID( EMemberStateError,
                         "gmclub::memberstate_error(edU32 member)" )
    OTDU_NET_MESSAGE_ID( EExcludeMember, "gmclub::e_exclude_member()" )
    OTDU_NET_MESSAGE_ID( EDeleteClub, "gmclub::e_delete_club()" )
    OTDU_NET_MESSAGE_ID(
        ENamePresident,
        "gmclub::e_name_president(edU32 team_id,edU32 new_pres_id)" )
    OTDU_NET_MESSAGE_ID(
        ENameVicePresident,
        "gmclub::e_name_vice_pres(edU32 team_id,edU32 vice_pres_id)" )
    OTDU_NET_MESSAGE_ID(
        RNotifyUser,
        "coreresquests::r_notify_user(uint user_id_in,edStore object_in)" )

    OTDU_NET_MESSAGE_ID(
        ROpenFile,
        "ednetresourceorb::r_open_file(byte facility,uint user_id,string "
        "filename,byte bupdload_wanted,ed32 uploadtotalsize)" )
    OTDU_NET_MESSAGE_ID(
        AOpenFile,
        "ednetresourceorb::a_open_file(byte errcode,uint fileid,uint "
        "totalsize,uint maxretry,uint timeout)" )
    OTDU_NET_MESSAGE_ID(
        RGetFile, "ednetresourceorb::r_getfile(uint fileid,uint offset)" )
    OTDU_NET_MESSAGE_ID(
        AGetFile,
        "ednetresourceorb::a_getfile(byte errcode,uint fileid,uint "
        "offset,ushort nexttimewait,buffer datas=NULL)" )
    OTDU_NET_MESSAGE_ID(
        RPutFile,
        "ednetresourceorb::r_putfile(uint fileid,uint offset,buffer datas)" )
    OTDU_NET_MESSAGE_ID(
        APutFile,
        "ednetresourceorb::a_putfile(byte errcode,uint fileid,uint offset)" )
    OTDU_NET_MESSAGE_ID( RFileExists,
                         "ednetresourceorb::r_fileexists(byte facility,uint "
                         "user_id,string filename)" )
    OTDU_NET_MESSAGE_ID( AFileExists,
                         "ednetresourceorb::a_fileexists(byte errcode)" )
    OTDU_NET_MESSAGE_ID( RRenameFile,
                         "ednetresourceorb::r_renamefile(byte facility,uint "
                         "user_id,string filename_currrent_name,string "
                         "filename_new_name)" )
    OTDU_NET_MESSAGE_ID( ARenameFile,
                         "ednetresourceorb::a_renamefile(byte errcode)" )

    OTDU_NET_MESSAGE_ID( RCustomChallengeRequestCP,
                         "Database::r_custom_challenge_requestcp()" )
    OTDU_NET_MESSAGE_ID( ACustomChallengeRequestCP,
                         "Database::a_custom_challenge_requestcp()" )
    OTDU_NET_MESSAGE_ID( RCustomChallengeCheck,
                         "Database::r_custom_challenge_check(uint)" )
    OTDU_NET_MESSAGE_ID(
        ACustomChallengeCheck,
        "Database::a_custom_challenge_check(uint,string,unique)" )
    OTDU_NET_MESSAGE_ID(
        RCustomChallengeList,
        "Database::r_custom_challenge_list(startat,popularity,xuid,hc)" )
    OTDU_NET_MESSAGE_ID( ACustomChallengeList,
                         "Database::a_custom_challenge_list(uint*,name,car,"
                         "theme,event,popularity,nresult,xuid,xuid,byte)" )
    OTDU_NET_MESSAGE_ID( RCustomChallengeCount,
                         "Database::r_custom_challenge_count()" )
    OTDU_NET_MESSAGE_ID( ACustomChallengeCount,
                         "Database::a_custom_challenge_count()" )
    OTDU_NET_MESSAGE_ID( RCustomChallengeIsValid,
                         "Database::r_custom_challenge_is_valid(uint,uint,"
                         "char)" )
    OTDU_NET_MESSAGE_ID( ACustomChallengeIsValid,
                         "Database::a_custom_challenge_is_valid(bool,uint,"
                         "uint,char)" )
    OTDU_NET_MESSAGE_ID( ECustomChallengeParticipate,
                         "Database::e_custom_challenge_participate(uint,"
                         "uint)" )
    OTDU_NET_MESSAGE_ID( ECustomChallengeClear,
                         "Database::e_custom_challenge_clear(uint)" )
    OTDU_NET_MESSAGE_ID( RCustomChallengeSetCP,
                         "Database::r_custom_challenge_setcp(uint,uint)" )
    OTDU_NET_MESSAGE_ID( ACustomChallengeSetCP,
                         "Database::a_custom_challenge_setcp(uint,uint)" )
    OTDU_NET_MESSAGE_ID( RCustomChallengeSetTime,
                         "Database::r_custom_challenge_settime(uint,uint,uint,"
                         "uint)" )
    OTDU_NET_MESSAGE_ID( ACustomChallengeSetTime,
                         "Database::a_custom_challenge_settime(uint,uint,uint,"
                         "uint)" )
    OTDU_NET_MESSAGE_ID( ECustomChallengeSet,
                         "Database::e_custom_challenge_set(uint,uint,uint,"
                         "uint,uint,string,uint)" )
    OTDU_NET_MESSAGE_ID( RGetDriverInfos,
                         "Database::r_getdriverinfos(uint)WithTeamSpotHash" )
    OTDU_NET_MESSAGE_ID( AGetDriverInfos,
                         "Database::a_getdriverinfos(byte,uint,string,uint)" )
    OTDU_NET_MESSAGE_ID( RLoginChanged, "Database::r_loginchanged(char*)" )
    OTDU_NET_MESSAGE_ID( ALoginChanged, "Database::a_loginchanged()" )
    OTDU_NET_MESSAGE_ID( CheckRCheckString, "Check::r_check_string(char*)" )
    OTDU_NET_MESSAGE_ID( CheckACheckString, "Check::a_check_string(char*)" )

    OTDU_NET_MESSAGE_ID(
        EUserStatisticsUpdateV2,
        "Stats::e_user_statistics_update_v2(object userrights)" )
    OTDU_NET_MESSAGE_ID( UserStatisticsV1, "Stats::user_statistics_v1()" )
    OTDU_NET_MESSAGE_ID( RankingRUpdateStatsSolo,
                         "Ranking::r_update_stats_solo(int,byte,longlong,int,"
                         "int,int,int,string)" )
    OTDU_NET_MESSAGE_ID( RankingAUpdateStatsSolo,
                         "Ranking::a_update_stats_solo(int)" )
    OTDU_NET_MESSAGE_ID( CheckRCheckPhys, "Check::r_check_phys(int,int,int)" )
    OTDU_NET_MESSAGE_ID( CheckEBadPhys, "Check::e_check_bad_phys(int)" )
    OTDU_NET_MESSAGE_ID( CheckEInvalidPack, "Check::e_check_invalid_pack(int)" )
    OTDU_NET_MESSAGE_ID( CheckENoAnswer, "Check::e_check_no_answer(int)" )
    OTDU_NET_MESSAGE_ID( CheckACheckPhysV4,
                         "Check::a_check_phys_v4(int,int,int,int,longlong,"
                         "float,int,float,float[,string])" )
    OTDU_NET_MESSAGE_ID( RankingRUpdateStatsMulti,
                         "Ranking::r_update_stats_multi(byte,int,int,int,array,"
                         "array,array,array,array)" )
    OTDU_NET_MESSAGE_ID( RankingAUpdateStatsMulti,
                         "Ranking::a_update_stats_multi(int)" )
    OTDU_NET_MESSAGE_ID(
        RankingRReadSoloChallRank,
        "Ranking::r_read_stats_solo_chall_rank(byte,longlong,int,int)" )
    OTDU_NET_MESSAGE_ID(
        RankingRReadSoloChallAround,
        "Ranking::r_read_stats_solo_chall_around(byte,longlong,int,int,int)" )
    OTDU_NET_MESSAGE_ID(
        RankingRReadSoloChallUsers,
        "Ranking::r_read_stats_solo_chall_users(byte,longlong,int,array)" )
    OTDU_NET_MESSAGE_ID( RankingAReadSoloChall,
                         "Ranking::a_read_stats_solo_chall("
                         "SoloChallResultHeader,SoloChallResultRow[])" )
    OTDU_NET_MESSAGE_ID(
        RankingRReadGlobalRank,
        "Ranking::r_read_stats_global_rank(byte,int,int,filters)" )
    OTDU_NET_MESSAGE_ID(
        RankingRReadGlobalAround,
        "Ranking::r_read_stats_global_around(byte,int,int,int,filters)" )
    OTDU_NET_MESSAGE_ID( RankingRReadGlobalUsers,
                         "Ranking::r_read_stats_global_users(byte,int,array)" )
    OTDU_NET_MESSAGE_ID(
        RankingAReadGlobal,
        "Ranking::a_read_stats_global(GlobalResultHeader,GlobalResultRow[])" )
    OTDU_NET_MESSAGE_ID( SavegameRCheck, "Savegame::r_check()" )
    OTDU_NET_MESSAGE_ID( SavegameACheck, "Savegame::a_check()" )
    OTDU_NET_MESSAGE_ID( SavegameRSave, "Savegame::r_save()" )
    OTDU_NET_MESSAGE_ID( SavegameASave, "Savegame::a_save()" )
    OTDU_NET_MESSAGE_ID( UserStatisticsExtraDatasV1,
                         "Stats::user_statistics_extra_datas_v1()" )

    OTDU_NET_MESSAGE_ID(
        PlayerDesc,
        "CP2PGameService::playerwith_userid_color_paint_rim_interior_lockTable_"
        "avatar_windows_deluxe3_networkedstate_nattype_packhcode_level_country_"
        "stateflags_deluxesec2_score_carname_groupname_upgrade_icr_"
        "gamespyinfos()" )
    OTDU_NET_MESSAGE_ID( ExtendedInfoGamespy,
                         "CExtendedInfoGamespy::CExtendedInfoGamespy()" )
    OTDU_NET_MESSAGE_ID( SessionClientV3,
                         "edNetSessionClient::edNetSessionClientV3()" )
    OTDU_NET_MESSAGE_ID(
        RP2PLogin,
        "CP2GameAction::r_p2plogin(object session, uint gameId, "
        "uint userID, object player with windows)v9" )
    OTDU_NET_MESSAGE_ID( AP2PLogin, "CP2GameAction::a_p2plogin(int index)v8" )
    OTDU_NET_MESSAGE_ID(
        CurrentSessionInfos,
        "CP2GameAction::crc_current_session_infos(int your_index,byte "
        "islobbying,int nettime,[byte object_index,object player]=NULL,...)v7" )
    OTDU_NET_MESSAGE_ID( EIncomingPlayer,
                         "CP2GameAction::e_incoming_player(uint gameid,int "
                         "player index,object p2player)" )
    OTDU_NET_MESSAGE_ID(
        EKeepAlive,
        "CP2GameAction::e_keepalive(uint gameId, int player_index)" )
    OTDU_NET_MESSAGE_ID( ELeavingPlayer,
                         "CP2GameAction::e_leaving_player(int player_index)" )
    OTDU_NET_MESSAGE_ID(
        EP2PPlayerState,
        "CP2GameAction::e_p2p_player_state(int player_index,ubyte state)" )
    OTDU_NET_MESSAGE_ID(
        ENewConfig,
        "CP2GameAction::e_new_config(byte index,float qos_retime,float "
        "qos_gameobjects,float,float,float,float,int localcorrection,int "
        "debugmode,float correction_range)" )
    OTDU_NET_MESSAGE_ID(
        EPlayerPos, "CP2GameAction::e_player_pos(byte index,edMatrix pos)" )
    OTDU_NET_MESSAGE_ID(
        EPlayerPosLobby,
        "CP2GameAction::e_player_pos_lobby(byte index,edMatrix "
        "pos,uint score)" )
    OTDU_NET_MESSAGE_ID( EDeclarePlayerState,
                         "CP2GameAction::e_declare_player_state(int "
                         "player_index,uint state)" )
    OTDU_NET_MESSAGE_ID( EStartSignal,
                         "CP2GameAction::e_start_signal(byte "
                         "gamemaster_index, [byte player_index],...)" )
    OTDU_NET_MESSAGE_ID( EGMechanics, "CP2GameAction::e_gmechanics()" )
    OTDU_NET_MESSAGE_ID( EUpdateSession, "CP2GameAction::e_update_session()V2" )
    OTDU_NET_MESSAGE_ID( EInterClubInfo, "gmclub::e_inter_club_info()" )
    OTDU_NET_MESSAGE_ID( RJoinInterClub, "gmclub::r_join_inter_club()" )
    OTDU_NET_MESSAGE_ID( AJoinInterClub, "gmclub::a_join_inter_club()" )
    OTDU_NET_MESSAGE_ID( RCreateInterClub, "gmclub::r_create_inter_club()" )
    OTDU_NET_MESSAGE_ID( ACreateInterClub, "gmclub::a_create_inter_club()" )
    OTDU_NET_MESSAGE_ID( RFindJoinInterClub,
                         "gmclub::r_find_join_inter_club()" )
    OTDU_NET_MESSAGE_ID( AFindJoinInterClub,
                         "gmclub::a_find_join_inter_club()" )
    OTDU_NET_MESSAGE_ID( RInterClubInfo, "gmclub::r_inter_club_info()" )
    OTDU_NET_MESSAGE_ID( SessionTDU, "edNetSessionTDU::edNetSessionTDU()" )
    OTDU_NET_MESSAGE_ID( RCreate, "SessionMaster::r_Create(object)" )
    OTDU_NET_MESSAGE_ID( ACreate,
                         "SessionMaster::a_Create(byte,uint,object=NULL)" )
    OTDU_NET_MESSAGE_ID( RSearchEx,
                         "OpenTDU::SessionMaster::r_search_ex(object filter,"
                         "uint max)" )
    OTDU_NET_MESSAGE_ID( ASearch, "SessionMaster::a_Search(uint,object)" )
    OTDU_NET_MESSAGE_ID( RJoinFree,
                         "SessionMaster::r_JoinFree(object client,object "
                         "sessiondesc,object blacklist)" )
    OTDU_NET_MESSAGE_ID( AJoinFree,
                         "SessionMaster::a_JoinFree(byte,uint,object=NULL)" )
    OTDU_NET_MESSAGE_ID( RUpdate, "SessionMaster::r_update(uint,ushort,uint)" )
    OTDU_NET_MESSAGE_ID( RDelete, "SessionMaster::r_Delete(uint)" )
    OTDU_NET_MESSAGE_ID( ChallengeSearchFilter,
                         "OpenTDU::edNetChallengeSearchFilter(kind,id)" )
    OTDU_NET_MESSAGE_ID(
        RDeclareEvent,
        "clobby::r_declare_event(ushort,int,int,int,int,int,int,ulonglong)" )
    OTDU_NET_MESSAGE_ID( RCheckThisPlayer,
                         "CP2GameAction::r_check_this_player(byte player "
                         "index,uint gameid,byte player_to_check_index,uint "
                         "player_to_check_userid)" )
    OTDU_NET_MESSAGE_ID( ACheckThisPlayer,
                         "CP2GameAction::a_check_this_player(byte player "
                         "index,uint gameid,byte player_to_check_index,uint "
                         "player_to_check_userid,uint duration_no_recv,"
                         "edMatrix4 pos)" )
    OTDU_NET_MESSAGE_ID( ECarHasChanged,
                         "CP2GameAction::e_car_has_changed(byte index,int "
                         "car_id,int car_color,int rimIndice,int "
                         "interiorIndice)" )
    OTDU_NET_MESSAGE_ID(
        EViewpointUpdate,
        "CP2GameAction::e_viewpoint_update(byte index,edVector3 pos)" )
    OTDU_NET_MESSAGE_ID( EPlayerHonking,
                         "CP2GameAction::e_player_honking(byte index)" )
    OTDU_NET_MESSAGE_ID( EVoicePacket, "CP2GameAction::e_voice_packet()V1" )
    OTDU_NET_MESSAGE_ID(
        EWeatherSync,
        "CP2GameAction::e_weather_sync(float time,float speed_coef)" )
    OTDU_NET_MESSAGE_ID(
        EPlayerWindows,
        "CP2GameAction::e_player_windows(byte index,byte direction)" )
    // OTDU_ADDITION: eLightSignal bits (headlight mode, indicators, hazards)
    OTDU_NET_MESSAGE_ID(
        EPlayerLights,
        "OpenTDU::CP2GameAction::e_player_lights(byte index,byte signals)" )
    OTDU_NET_MESSAGE_ID( RMessage,
                         "CP2PGameAction::r_message(int player_index,string)" )
    OTDU_NET_MESSAGE_ID(
        RRetimePhysicVariable,
        "CP2GameAction::r_retime_physic_variable(byte playerindex,edU32 "
        "timestamp,byte carstateflags,edvector3 pos,edvector3 at,edvector3 "
        "up,\t\t\t\t\t\t   float accel,float brake,float handbrake,float "
        "steer,float clutch ,\t\t\t\t\t\t   ushort gear,edvector3 "
        "angularvelocity,edvector linearvelocity,\t\t\t\t\t\t   float "
        "lean,edU16 wheeling)" )
    OTDU_NET_MESSAGE_ID( RMinimalUpdate,
                         "CP2GameAction::r_minimal_update(byte "
                         "playerindexindex,byte carstateflags,edVector3 pos)" )
    OTDU_NET_MESSAGE_ID( EIamTheNewGameMaster,
                         "CP2GameAction::e_iam_the_newgamemaster(byte player "
                         "index,uint gameid)" )
    OTDU_NET_MESSAGE_ID( RP2PProbe,
                         "CP2GameAction::r_p2pprobe(byte player_index)" )
    OTDU_NET_MESSAGE_ID( AP2PProbe,
                         "CP2GameAction::a_p2pprobe(byte player_index,byte "
                         "nb_active_players)" )
    OTDU_NET_MESSAGE_ID(
        RRoundTripUpdate,
        "CP2GameAction::r_roundtrip_update(byte idx,byte reqid)" )
    OTDU_NET_MESSAGE_ID( ARoundTripUpdate,
                         "CP2GameAction::a_roundtrip_update(byte idx,byte "
                         "reqid,edF32 t2,edF32 t3)" )
    OTDU_NET_MESSAGE_ID( EGameObjectDico,
                         "CP2GameAction::e_gameobject_dico_v18(uint gameid)" )

    OTDU_NET_MESSAGE_ID( EFreeRideElectConfirm,
                         "CP2FreeRide::e_freeride_elect_confirm(byte "
                         "index,byte group_index)" )
    // The exe string has no closing parenthesis
    OTDU_NET_MESSAGE_ID( EFreeRideElectCreateFromThisSession,
                         "CP2FreeRide::e_freeride_elect_createfromthissession("
                         "uint userid,uint gameid,buffer keys,[uint "
                         "userid]=NULL" )
    OTDU_NET_MESSAGE_ID( RLockStateWith,
                         "CP2GameAction::r_lock_state_with(uint gameid,byte "
                         "index, byte locked)" )
    OTDU_NET_MESSAGE_ID( RAskLockStateWith,
                         "CP2GameAction::r_ask_lock_state_with(uint gameid,"
                         "byte index)" )
    OTDU_NET_MESSAGE_ID( AAskLockStateWith,
                         "CP2GameAction::a_ask_lock_state_with(uint gameid,"
                         "byte answer)" )
    OTDU_NET_MESSAGE_ID( RAskIsolate,
                         "CP2GameAction::r_ask_isolate(uint gameid)" )
    OTDU_NET_MESSAGE_ID( AAskIsolate,
                         "CP2GameAction::a_ask_isolate(uint gameid, byte "
                         "answer)" )
    OTDU_NET_MESSAGE_ID( RIsolateOrder,
                         "CP2GameAction::r_isolate_order(uint gameid)" )

    OTDU_NET_MESSAGE_ID( IChallengeYou,
                         "MngFRMeetingIC::IChallengeYou(listofchallengers)" )
    OTDU_NET_MESSAGE_ID( ChallengeRefused,
                         "MngFRMeetingIC::ChallengeRefused(newcase)" )
    OTDU_NET_MESSAGE_ID(
        StartPosition,
        "GM_GME::StartPosition( EICOnlinePositionType, float, float, float )" )
    OTDU_NET_MESSAGE_ID( StartPositionNR2,
                         "GM_GME::StartPositionNR2( vector, vector )" )
    OTDU_NET_MESSAGE_ID( CancelIC, "GM_GME::CancelIC()" )
    OTDU_NET_MESSAGE_ID( LetsGoIC, "GM_GME::LetsGoIC()" )

    OTDU_NET_MESSAGE_ID(
        RCreateOrJoinFreeRideEx,
        "SessionMaster::r_createorjoin_freeride_ex(object "
        "edNetSessionClient,object edNetSessionMasterBlackList,object "
        "edNetSessionFreeRide,object extraproperties=NULL)" )
    OTDU_NET_MESSAGE_ID( ACreateOrJoinFreeRide,
                         "SessionMaster::a_createorjoin_freeride(byte "
                         "errcode,[object edNetSessionFreeRide])" )
    OTDU_NET_MESSAGE_ID(
        RUpdateFreeRide,
        "SessionMaster::r_update_freeride(object edNetSessionFreeRide)" )
    OTDU_NET_MESSAGE_ID( ENotify, "SessionMaster::e_notify(uint,byte,uint)" )
    OTDU_NET_MESSAGE_ID( RGetSessionInfos,
                         "SessionMaster::r_GetSessionInfos(uint)" )
    OTDU_NET_MESSAGE_ID( AGetSessionInfos,
                         "SessionMaster::a_GetSessionInfos(uint,object=NULL)" )
    OTDU_NET_MESSAGE_ID( RSessionDensity, "SessioMaster::r_sessiondensity()" )
    OTDU_NET_MESSAGE_ID( ASessionDensity, "SessioMaster::a_sessiondensity()" )
    OTDU_NET_MESSAGE_ID( EUpdateSpotDensityByID,
                         "SessioMaster::e_update_spotdensity_by_id(edU64 "
                         "hashcode, int nbPlayer)" )
    OTDU_NET_MESSAGE_ID(
        EUpdateUser,
        "coreresquests::e_update_user(uint user_id_in, uint team_id_in, string "
        "gamertag_in, int nat_type, ULONGLONG xuid, short client_type, float "
        "coord_x_in, float coord_z_in, int level_in, int car_type_in, uint "
        "game_id_in, edU64 car_cat)" )
    OTDU_NET_MESSAGE_ID( RFriendsGetIDs,
                         "coreresquests::r_friends_getids(uint nb_friends, "
                         "XUID *friends_xuids)" )
    OTDU_NET_MESSAGE_ID( AFriendsGetIDs,
                         "coreresquests::a_friends_getids(uint nb_friends, "
                         "unsigned int *friends_ids)" )
    OTDU_NET_MESSAGE_ID(
        RTrackUsers,
        "gpstracker::r_track_users(short client type, uint userID,uint "
        "teamID,uint gameID, uint nbusers,float PosX, float PosY, float PosZ, "
        "object pref = NULL v5)" )
    OTDU_NET_MESSAGE_ID(
        ATrackUsers,
        "gpstracker::a_track_users(uint nbusers,{float PosX, float PosY, float "
        "PosZ, string name,uint gid,ushort type, ubyte level, long uid, "
        "longlong xuid, byte friend, byte clubv4})" )
    OTDU_NET_MESSAGE_ID( RGetDensityMapByLevelEx2Plus,
                         "gpstracker::r_get_density_map_by_level_ex2_plus("
                         "ushort client_type,byte level,uint current_filter)" )
    OTDU_NET_MESSAGE_ID( AGetDensityMapByLevelEx2Plus,
                         "gpstracker::a_get_density_map_by_level_ex2_plus("
                         "buffer map,uint players)" )
    OTDU_NET_MESSAGE_ID( EP2PInvite,
                         "coreresquests::e_p2pinvite(uint gameid,byte err,"
                         "object serverdesc)" )
    OTDU_NET_MESSAGE_ID( EQueryP2P,
                         "coreresquests::e_queryp2p(uint sessionid,uint "
                         "userid,object clientdesc)" )
    OTDU_NET_MESSAGE_ID( ERequestNatForward,
                         "coreresquests::e_request_nat_forward(uint gameid, "
                         "uint userid, int index, int cookie)" )
    OTDU_NET_MESSAGE_ID( EUpdateGameSessionPlayerInfosEx,
                         "coreresquests::e_updategamesession_playerinfos_ex("
                         "uint gameID,edU8 client_index,object "
                         "createorjoin_extrainfos_ex)" )
    OTDU_NET_MESSAGE_ID( SessionFreeRide,
                         "edNetSessionFreeRide(longlong,uint,uint,uint,string,"
                         "string,byte,byte,byte,float,float,float,float,"
                         "buffer)" )
    OTDU_NET_MESSAGE_ID(
        SessionMasterBlackList,
        "ednetgamemaster::blacklist([uint gameid,float timeout_relative],...)" )
    OTDU_NET_MESSAGE_ID(
        CreateOrJoinExtraInfosEx,
        "coreresquests::createorjoin_extrainfos_ex(uint32 localuserID,byte "
        "clientnat_type,short client_type,byte language,int DBcarID,byte "
        "level,byte reputation,uint userID,uint userID,uint userID,uint "
        "userID,uint userID,uint userID,uint userID,uint teamID,uint "
        "FilterSubcat,uint friendID[100])" )
    OTDU_NET_MESSAGE_ID(
        GameSessionExtraInfos,
        "coreresquests::gamesession_extra_infos({byte clientnat_type,uint "
        "userID,short client_type,byte language,int DBcarID,byte "
        "level}=NULL)" )

    OTDU_NET_MESSAGE_ID( REcho, "edNetServiceHandlerEcho::r_echo()" )
    OTDU_NET_MESSAGE_ID( AEcho, "edNetServiceHandlerEcho::a_echo()" )

    OTDU_NET_MESSAGE_ID(
        RGetRequestHandlersEx,
        "coreresquests::r_get_request_handlers_ex(uint user_id_in,ulonglong "
        "session_id_in,ushort "
        "request_crc_in[COREREQUESTS_MAX_GETRPC_HANDLERS_EX],object "
        "context=NULL)" )
    OTDU_NET_MESSAGE_ID( RGetServerTime, "Stats::r_getservertime()" )
    OTDU_NET_MESSAGE_ID( AGetServerTime,
                         "Stats::a_getservertime(uint timesec,uint "
                         "timesecgmt)" )
    OTDU_NET_MESSAGE_ID(
        RLogStat,
        "coreresquests::r_logstat(string "
        "clientname[LOGSTAT_MAX_CLIENT_NAME],string "
        "application_name[LOGSTAT_MAX_APP_NAME],string "
        "section[LOGSTAT_MAX_SECTION_NAME],string "
        "event[LOGSTAT_MAX_EVENT_NAME],ushort status,uint count)" )
    OTDU_NET_MESSAGE_ID(
        AGetRequestHandlersEx,
        "coreresquests::a_get_request_handlers_ex((ushort request_crc_in,uint "
        "ip_address,ushort port)[COREREQUESTS_MAX_GETRPC_HANDLERS_EX])" )
} // namespace edNetRPC
