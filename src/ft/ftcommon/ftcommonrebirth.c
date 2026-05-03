#include <ft/fighter.h>
#include <sc/scene.h>
#include <ft/ftmanager.h>
#include <if/ifcommon.h>

#ifdef PORT
extern void rollback_crash_log_external(const char *fmt, ...);
extern int rollback_crash_log_anim_info_enabled(void);
extern int rollback_crash_log_state_info_enabled(void);
extern unsigned int rollback_netplay_get_battle_frame(void);
extern int rollback_netplay_is_resim_active(void);

static void ftCommonRebirthLogState(const char *tag, GObj *fighter_gobj, FTStruct *fp, s32 halo_number)
{
    DObj *root = (fighter_gobj != NULL) ? DObjGetStruct(fighter_gobj) : NULL;
    DObj *topn = (fp != NULL) ? fp->joints[nFTPartsJointTopN] : NULL;
    DObj *transn = (fp != NULL) ? fp->joints[nFTPartsJointTransN] : NULL;

    if (rollback_crash_log_state_info_enabled() == 0)
    {
        return;
    }
    rollback_crash_log_external(
        "REBIRTH tag=%s bf=%u resim=%d g=%p fp=%p status=0x%x motion=%d halo=%d is_rebirth=%d ghost=%d root=%p topn=%p transn=%p proc=(%p,%p,%p,%p) pos=%f,%f,%f halo_wait=%d despawn=%d halo_off=%f,%f,%f\n",
        tag,
        rollback_netplay_get_battle_frame(),
        rollback_netplay_is_resim_active(),
        fighter_gobj,
        fp,
        fp ? fp->status_id : -1,
        fp ? fp->motion_id : -1,
        halo_number,
        fp ? fp->is_rebirth : -1,
        fp ? fp->is_ghost : -1,
        root,
        topn,
        transn,
        fp ? (void*)fp->proc_update : NULL,
        fp ? (void*)fp->proc_interrupt : NULL,
        fp ? (void*)fp->proc_physics : NULL,
        fp ? (void*)fp->proc_map : NULL,
        root ? root->translate.vec.f.x : 0.0F,
        root ? root->translate.vec.f.y : 0.0F,
        root ? root->translate.vec.f.z : 0.0F,
        fp ? fp->status_vars.common.rebirth.halo_lower_wait : -1,
        fp ? fp->status_vars.common.rebirth.halo_despawn_wait : -1,
        fp ? fp->status_vars.common.rebirth.halo_offset.x : 0.0F,
        fp ? fp->status_vars.common.rebirth.halo_offset.y : 0.0F,
        fp ? fp->status_vars.common.rebirth.halo_offset.z : 0.0F);
}
#endif

// // // // // // // // // // // //
//                               //
//       INITIALIZED DATA        //
//                               //
// // // // // // // // // // // //

// 0x80188490
f32 dFTCommonRebirthOffsetsX[/* */] = { 0.0F, -1000.0F, 1000.0F, -2000.0F };

// // // // // // // // // // // //
//                               //
//           FUNCTIONS           //
//                               //
// // // // // // // // // // // //

// 0x8013CF60
void ftCommonRebirthDownSetStatus(GObj *this_gobj)
{
    FTStruct *this_fp = ftGetStruct(this_gobj);
    FTDesc rebirth_vars = dFTManagerDefaultFighterDesc;
    GObj *other_gobj;
    FTStruct *other_fp;
    s32 halo_number;
    s32 halo_mapobj;
    Vec3f halo_spawn_pos;

#ifdef PORT
    ftCommonRebirthLogState("enter", this_gobj, this_fp, -1);
#endif
    rebirth_vars.lr = this_fp->lr;
    rebirth_vars.damage = 0;

    mpCollisionGetMapObjIDsKind(nMPMapObjKindRebirth, &halo_mapobj);
    mpCollisionGetMapObjPositionID(halo_mapobj, &halo_spawn_pos);
#ifdef PORT
    if (rollback_crash_log_state_info_enabled() != 0)
    {
        rollback_crash_log_external("REBIRTH map bf=%u resim=%d mapobj=%d spawn=%f,%f,%f bound_top=%d\n",
            rollback_netplay_get_battle_frame(),
            rollback_netplay_is_resim_active(),
            halo_mapobj,
            halo_spawn_pos.x,
            halo_spawn_pos.y,
            halo_spawn_pos.z,
            gMPCollisionGroundData->map_bound_top);
    }
#endif

    halo_number = 0;

loop: // This makes no sense
    other_gobj = gGCCommonLinks[nGCCommonLinkIDFighter];

    while (other_gobj != NULL)
    {
        if (other_gobj != this_gobj)
        {
            other_fp = ftGetStruct(other_gobj);

            if
            (
                (other_fp->status_id >= nFTCommonStatusRebirthDown) && 
                (other_fp->status_id <= nFTCommonStatusRebirthWait)
            )
            {
                if (halo_number == other_fp->status_vars.common.rebirth.halo_number)
                {
#ifdef PORT
                    if (rollback_crash_log_state_info_enabled() != 0)
                    {
                        rollback_crash_log_external("REBIRTH halo-collision self=%p other=%p other_fp=%p other_status=0x%x other_halo=%d try_halo=%d\n",
                            this_gobj,
                            other_gobj,
                            other_fp,
                            other_fp->status_id,
                            other_fp->status_vars.common.rebirth.halo_number,
                            halo_number);
                    }
#endif
                    halo_number++;

                    goto loop;
                }
            }
            else goto next_gobj;
        }
    next_gobj:
        other_gobj = other_gobj->link_next;
    }
    rebirth_vars.pos.x = dFTCommonRebirthOffsetsX[halo_number] + halo_spawn_pos.x;
    rebirth_vars.pos.y = gMPCollisionGroundData->map_bound_top;
    rebirth_vars.pos.z = 0.0F;

#ifdef PORT
    if (rollback_crash_log_state_info_enabled() != 0)
    {
        rollback_crash_log_external("REBIRTH before-init g=%p fp=%p halo=%d vars_pos=%f,%f,%f lr=%d damage=%d\n",
            this_gobj,
            this_fp,
            halo_number,
            rebirth_vars.pos.x,
            rebirth_vars.pos.y,
            rebirth_vars.pos.z,
            rebirth_vars.lr,
            rebirth_vars.damage);
    }
#endif
    ftManagerInitFighter(this_gobj, &rebirth_vars);
#ifdef PORT
    ftCommonRebirthLogState("after-init", this_gobj, this_fp, halo_number);
#endif
    ifCommonPlayerDamageStopBreakAnim(this_fp);
    mpCommonSetFighterGround(this_fp);

    this_fp->coll_data.floor_line_id = -2;
    this_fp->coll_data.floor_flags = MAP_VERTEX_COLL_PASS;
    this_fp->coll_data.floor_angle.y = 1.0F;
    this_fp->coll_data.floor_angle.x = 0.0F;
    this_fp->coll_data.floor_angle.z = 0.0F;

    ftMainSetStatus(this_gobj, nFTCommonStatusRebirthDown, 100.0F, 1.0F, FTSTATUS_PRESERVE_NONE);
#ifdef PORT
    ftCommonRebirthLogState("after-setstatus", this_gobj, this_fp, halo_number);
#endif
    ftMainPlayAnimEventsAll(this_gobj);
#ifdef PORT
    ftCommonRebirthLogState("after-playall", this_gobj, this_fp, halo_number);
#endif
    ftPhysicsStopVelAll(this_gobj);

    this_fp->status_vars.common.rebirth.halo_lower_wait = FTCOMMON_REBIRTH_HALO_LOWER_WAIT;
    this_fp->status_vars.common.rebirth.halo_despawn_wait = FTCOMMON_REBIRTH_HALO_DESPAWN_WAIT;
    this_fp->status_vars.common.rebirth.pos = DObjGetStruct(this_gobj)->translate.vec.f;
    this_fp->status_vars.common.rebirth.halo_offset.x = dFTCommonRebirthOffsetsX[halo_number] + halo_spawn_pos.x;
    this_fp->status_vars.common.rebirth.halo_offset.y = halo_spawn_pos.y;
    this_fp->status_vars.common.rebirth.halo_offset.z = 0.0F;

    this_fp->is_menu_ignore = TRUE;
    this_fp->is_ghost = TRUE;
    this_fp->is_shadow_hide = TRUE;
    this_fp->is_rebirth = TRUE;
    this_fp->camera_mode = nFTCameraModeGhost;

    this_fp->status_vars.common.rebirth.halo_number = halo_number;

    this_fp->camera_zoom_range = 0.6F;

    if (efManagerRebirthHaloMakeEffect(this_gobj, this_fp->attr->halo_size) != NULL)
    {
        this_fp->is_effect_attach = TRUE;
    }
    ftParamCheckSetFighterColAnimID(this_gobj, nGMColAnimFighterRebirth, 0);
    ftParamSetPlayerTagWait(this_gobj, 1);
}

// 0x8013D1D4
void ftCommonRebirthCommonUpdateHaloWait(GObj *fighter_gobj)
{
    FTStruct *fp = ftGetStruct(fighter_gobj);

    if (fp->status_vars.common.rebirth.halo_despawn_wait != 0)
    {
        fp->status_vars.common.rebirth.halo_despawn_wait--;
    }
    if (fp->status_vars.common.rebirth.halo_lower_wait != 0)
    {
        fp->status_vars.common.rebirth.halo_lower_wait--;
    }
}

// 0x8013D200
void ftCommonRebirthDownProcUpdate(GObj *fighter_gobj)
{
    FTStruct *fp = ftGetStruct(fighter_gobj);

    ftCommonRebirthCommonUpdateHaloWait(fighter_gobj);

    if (fp->status_vars.common.rebirth.halo_despawn_wait == (FTCOMMON_REBIRTH_HALO_DESPAWN_WAIT - FTCOMMON_REBIRTH_HALO_UNK_WAIT))
    {
        fp->camera_mode = nFTCameraModeDefault;
    }
    if (fp->status_vars.common.rebirth.halo_despawn_wait == (FTCOMMON_REBIRTH_HALO_DESPAWN_WAIT - FTCOMMON_REBIRTH_HALO_STAND_WAIT))
    {
        ftCommonRebirthStandSetStatus(fighter_gobj);
    }
}

// 0x8013D264
void ftCommonRebirthCommonProcMap(GObj *fighter_gobj)
{
    FTStruct *fp = ftGetStruct(fighter_gobj);

    DObjGetStruct(fighter_gobj)->translate.vec.f.y = (((fp->status_vars.common.rebirth.pos.y - fp->status_vars.common.rebirth.halo_offset.y) / 8100.0F) *
                                               SQUARE(fp->status_vars.common.rebirth.halo_lower_wait)) + fp->status_vars.common.rebirth.halo_offset.y;
}

// 0x8013D2AC
void ftCommonRebirthStandProcUpdate(GObj *fighter_gobj)
{
    ftCommonRebirthCommonUpdateHaloWait(fighter_gobj);
    ftAnimEndCheckSetStatus(fighter_gobj, ftCommonRebirthWaitSetStatus);
}

// 0x8013D2DC
void ftCommonRebirthStandSetStatus(GObj *fighter_gobj)
{
    FTStruct *fp = ftGetStruct(fighter_gobj);

    ftMainSetStatus(fighter_gobj, nFTCommonStatusRebirthStand, 0.0F, 1.0F, (FTSTATUS_PRESERVE_PLAYERTAG | FTSTATUS_PRESERVE_EFFECT | FTSTATUS_PRESERVE_COLANIM));
    ftMainPlayAnimEventsAll(fighter_gobj);

    fp->is_menu_ignore = TRUE;
    fp->is_ghost = TRUE;
    fp->is_shadow_hide = TRUE;
    fp->is_rebirth = TRUE;

    fp->camera_zoom_range = 0.6F;
}

// 0x8013D358
void ftCommonRebirthWaitProcUpdate(GObj *fighter_gobj)
{
    FTStruct *fp = ftGetStruct(fighter_gobj);

    ftCommonRebirthCommonUpdateHaloWait(fighter_gobj);

    if (fp->status_vars.common.rebirth.halo_despawn_wait == 0)
    {
        ftParamSetTimedHitStatusInvincible(fp, FTCOMMON_REBIRTH_INVINCIBLE_FRAMES);
        ftCommonFallSetStatus(fighter_gobj);
    }
}

// 0x8013D3A4
void ftCommonRebirthWaitProcInterrupt(GObj *fighter_gobj)
{
    FTStruct *fp = ftGetStruct(fighter_gobj);

    if (ftCommonGroundCheckInterrupt(fighter_gobj))
    {
        ftParamSetTimedHitStatusInvincible(fp, FTCOMMON_REBIRTH_INVINCIBLE_FRAMES);
    }
}

// 0x8013D518
void ftCommonRebirthWaitSetStatus(GObj *fighter_gobj)
{
    FTStruct *fp = ftGetStruct(fighter_gobj);

    ftMainSetStatus(fighter_gobj, nFTCommonStatusRebirthWait, 0.0F, 1.0F, (FTSTATUS_PRESERVE_PLAYERTAG | FTSTATUS_PRESERVE_EFFECT | FTSTATUS_PRESERVE_COLANIM));

    fp->is_ghost = TRUE;
    fp->is_shadow_hide = TRUE;
    fp->is_rebirth = TRUE;

    fp->camera_zoom_range = 0.6F;
}
