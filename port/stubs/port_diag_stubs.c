/**
 * port_diag_stubs.c — tiny accessors that let port/ layer code read game
 * state (currently the active scene) without pulling the entire sc/ header
 * chain into port/*.cpp files. Compiled as part of the decomp target so it
 * has full visibility of SCCommonData and the nSCKind* enum.
 */

#include <ssb_types.h>
#include <ft/ftdef.h>
#include <gr/grdef.h>
#include <gr/ground.h>
#include <sc/scene.h>
#include <sc/scmanager.h>
#include <sys/taskman.h>
#include <sys/utils.h>

u8 port_diag_get_scene_curr(void)
{
	return gSCManagerSceneData.scene_curr;
}

u8 port_diag_get_scene_prev(void)
{
	return gSCManagerSceneData.scene_prev;
}

s32 port_diag_is_vs_battle_playable(void)
{
	if ((gSCManagerSceneData.scene_curr != nSCKindVSBattle) || (gSCManagerBattleState == NULL)) {
		return FALSE;
	}
	switch (gSCManagerBattleState->game_status) {
	case nSCBattleGameStatusGo:
	case nSCBattleGameStatusPause:
	case nSCBattleGameStatusUnpause:
		return TRUE;
	default:
		return FALSE;
	}
}

void port_diag_reset_rollback_rng(void)
{
	syUtilsSetRandomSeed(0x5EED1234);
	syUtilsSetVisualRandomSeed(0x5EED1234);
}

void port_diag_set_rollback_rng(s32 seed)
{
	syUtilsSetRandomSeed(seed);
	syUtilsSetVisualRandomSeed(seed);
}

void port_diag_reset_rollback_stage(void)
{
	if ((gSCManagerBattleState == NULL) || (gSCManagerBattleState->gkind != nGRKindPupupu)) {
		return;
	}

	gGRCommonStruct.pupupu.leaves_xf = NULL;
	gGRCommonStruct.pupupu.dust_xf = NULL;
	gGRCommonStruct.pupupu.whispy_eyes_status = -1;
	gGRCommonStruct.pupupu.whispy_mouth_status = -1;
	gGRCommonStruct.pupupu.whispy_mouth_texture = -1;
	gGRCommonStruct.pupupu.whispy_eyes_texture = -1;
	gGRCommonStruct.pupupu.whispy_status = 0;
	gGRCommonStruct.pupupu.lr_players = 1;
	gGRCommonStruct.pupupu.whispy_wind_wait = syUtilsRandIntRange(GRPUPUPU_WHISPY_WAIT_DURATION_RANDOM) + GRPUPUPU_WHISPY_WAIT_DURATION_BASE;
	gGRCommonStruct.pupupu.whispy_wind_duration = 0;
	gGRCommonStruct.pupupu.whispy_blink_wait = syUtilsRandIntRange(GRPUPUPU_WHISPY_BLINK_WAIT_RANDOM) + GRPUPUPU_WHISPY_BLINK_WAIT_BASE;
	gGRCommonStruct.pupupu.flowers_back_status = 0;
	gGRCommonStruct.pupupu.flowers_front_status = 0;
	gGRCommonStruct.pupupu.flowers_back_wait = 15;
	gGRCommonStruct.pupupu.flowers_front_wait = 22;
	gGRCommonStruct.pupupu.rumble_wait = 0;
}

s32 port_diag_start_rollback_vs_battle(s32 p1_character, s32 p2_character, s32 stocks)
{
	s32 i;
	s32 p1_fkind;
	s32 p2_fkind;

	if (p1_character < 1) p1_character = 1;
	if (p1_character > 12) p1_character = 12;
	if (p2_character < 1) p2_character = 1;
	if (p2_character > 12) p2_character = 12;
	if (stocks < 1) stocks = 1;
	if (stocks > 99) stocks = 99;

	p1_fkind = nFTKindPlayableStart + (p1_character - 1);
	p2_fkind = nFTKindPlayableStart + (p2_character - 1);

	gSCManagerTransferBattleState = dSCManagerDefaultBattleState;
	gSCManagerTransferBattleState.game_type = nSCBattleGameTypeRoyal;
	gSCManagerTransferBattleState.gkind = nGRKindPupupu;
	gSCManagerTransferBattleState.is_team_battle = FALSE;
	gSCManagerTransferBattleState.game_rules = SCBATTLE_GAMERULE_STOCK;
	gSCManagerTransferBattleState.pl_count = 2;
	gSCManagerTransferBattleState.cp_count = 0;
	gSCManagerTransferBattleState.stocks = stocks;
	gSCManagerTransferBattleState.time_limit = 0;
	gSCManagerTransferBattleState.handicap = nSCBattleHandicapOff;
	gSCManagerTransferBattleState.is_team_attack = FALSE;
	gSCManagerTransferBattleState.is_stage_select = TRUE;
	gSCManagerTransferBattleState.damage_ratio = 100;
	gSCManagerTransferBattleState.item_toggles = 0;
	gSCManagerTransferBattleState.item_appearance_rate = nSCBattleItemSwitchNone;
	gSCManagerTransferBattleState.is_show_score = FALSE;
	gSCManagerTransferBattleState.is_reset_players = FALSE;
	gSCManagerTransferBattleState.game_status = nSCBattleGameStatusWait;

	for (i = 0; i < GMCOMMON_PLAYERS_MAX; i++)
	{
		gSCManagerTransferBattleState.players[i].player = i;
		gSCManagerTransferBattleState.players[i].team = i;
		gSCManagerTransferBattleState.players[i].color = i;
		gSCManagerTransferBattleState.players[i].tag = i;
		gSCManagerTransferBattleState.players[i].handicap = 9;
		gSCManagerTransferBattleState.players[i].level = 3;
		gSCManagerTransferBattleState.players[i].costume = 0;
		gSCManagerTransferBattleState.players[i].shade = 0;
		gSCManagerTransferBattleState.players[i].is_single_stockicon = FALSE;
		gSCManagerTransferBattleState.players[i].stock_count = stocks;
		gSCManagerTransferBattleState.players[i].pkind = nFTPlayerKindNot;
		gSCManagerTransferBattleState.players[i].fkind = nFTKindNull;
	}

	gSCManagerTransferBattleState.players[0].pkind = nFTPlayerKindMan;
	gSCManagerTransferBattleState.players[0].fkind = p1_fkind;
	gSCManagerTransferBattleState.players[0].color = 0;
	gSCManagerTransferBattleState.players[0].tag = 0;

	gSCManagerTransferBattleState.players[1].pkind = nFTPlayerKindMan;
	gSCManagerTransferBattleState.players[1].fkind = p2_fkind;
	gSCManagerTransferBattleState.players[1].color = 1;
	gSCManagerTransferBattleState.players[1].tag = 1;

	gSCManagerSceneData.gkind = nGRKindPupupu;
	gSCManagerSceneData.scene_prev = gSCManagerSceneData.scene_curr;
	gSCManagerSceneData.scene_curr = nSCKindVSBattle;
	gSCManagerSceneData.is_reset = FALSE;
	syTaskmanSetLoadScene();

	return TRUE;
}

const char *port_diag_get_scene_name(u8 id)
{
	switch (id) {
	case nSCKindNoController:     return "NoController";
	case nSCKindTitle:            return "Title";
	case nSCKindDebugMaps:        return "DebugMaps";
	case nSCKindDebugCube:        return "DebugCube";
	case nSCKindDebugBattle:      return "DebugBattle";
	case nSCKindDebugFalls:       return "DebugFalls";
	case nSCKindDebugUnknown:     return "DebugUnknown";
	case nSCKindModeSelect:       return "ModeSelect";
	case nSCKind1PMode:           return "1PMode";
	case nSCKindVSMode:           return "VSMode";
	case nSCKindVSOptions:        return "VSOptions";
	case nSCKindVSItemSwitch:     return "VSItemSwitch";
	case nSCKindMessage:          return "Message";
	case nSCKind1PChallenger:     return "1PChallenger";
	case nSCKind1PIntro:          return "1PIntro";
	case nSCKindScreenAdjust:     return "ScreenAdjust";
	case nSCKindPlayersVS:        return "PlayersVS";
	case nSCKind1PGamePlayers:    return "1PGamePlayers";
	case nSCKindPlayers1PTraining:return "Players1PTraining";
	case nSCKind1PBonus1Players:  return "1PBonus1Players";
	case nSCKind1PBonus2Players:  return "1PBonus2Players";
	case nSCKindMaps:             return "Maps";
	case nSCKindVSBattle:         return "VSBattle";
	case nSCKindUnknownMario:     return "UnknownMario";
	case nSCKindVSResults:        return "VSResults";
	case nSCKindVSRecord:         return "VSRecord";
	case nSCKindCharacters:       return "Characters";
#if defined(REGION_US)
	case nSCKindStartup:          return "Startup";
#endif
	case nSCKindOpeningRoom:      return "OpeningRoom";
	case nSCKindOpeningPortraits: return "OpeningPortraits";
	case nSCKindOpeningMario:     return "OpeningMario";
	case nSCKindOpeningDonkey:    return "OpeningDonkey";
	case nSCKindOpeningSamus:     return "OpeningSamus";
	case nSCKindOpeningFox:       return "OpeningFox";
	case nSCKindOpeningLink:      return "OpeningLink";
	case nSCKindOpeningYoshi:     return "OpeningYoshi";
	case nSCKindOpeningPikachu:   return "OpeningPikachu";
	case nSCKindOpeningKirby:     return "OpeningKirby";
	case nSCKindOpeningRun:       return "OpeningRun";
	case nSCKindOpeningYoster:    return "OpeningYoster";
	case nSCKindOpeningCliff:     return "OpeningCliff";
	case nSCKindOpeningStandoff:  return "OpeningStandoff";
	case nSCKindOpeningYamabuki:  return "OpeningYamabuki";
	case nSCKindOpeningClash:     return "OpeningClash";
	case nSCKindOpeningSector:    return "OpeningSector";
	case nSCKindOpeningJungle:    return "OpeningJungle";
	case nSCKindOpeningNewcomers: return "OpeningNewcomers";
	case nSCKindBackupClear:      return "BackupClear";
	case nSCKindEnding:           return "Ending";
	case nSCKind1PContinue:       return "1PContinue";
	case nSCKind1PScoreUnk:       return "1PScoreUnk";
	case nSCKind1PStageClear:     return "1PStageClear";
	case nSCKind1PGame:           return "1PGame";
	case nSCKind1PBonusStage:     return "1PBonusStage";
	case nSCKind1PTrainingMode:   return "1PTrainingMode";
#if defined(REGION_US)
	case nSCKindCongra:           return "Congra";
#endif
	case nSCKindStaffroll:        return "Staffroll";
	case nSCKindOption:           return "Option";
	case nSCKindData:             return "Data";
	case nSCKindSoundTest:        return "SoundTest";
	case nSCKindExplain:          return "Explain";
	case nSCKindAutoDemo:         return "AutoDemo";
	default:                      return "?";
	}
}
