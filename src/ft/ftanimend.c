#include <ft/fighter.h>

#ifdef PORT
extern void port_log(const char *fmt, ...);
#endif

// 0x800D9480
sb32 ftAnimEndCheckSetStatus(GObj *fighter_gobj, void (*proc_status)(GObj*))
{
    if (fighter_gobj->anim_frame <= 0.0F)
    {
#ifdef PORT
        FTStruct *fp = ftGetStruct(fighter_gobj);

        if ((fp != NULL) && (fp->status_id == nFTCommonStatusLandingAirNull))
        {
            static s32 sLandingAirNullEndLogCount = 0;

            if (sLandingAirNullEndLogCount < 16)
            {
                DObj *root = ((fighter_gobj->obj_kind == nGCCommonAppendDObj) && (fighter_gobj->obj != NULL)) ? DObjGetStruct(fighter_gobj) : NULL;
                DObj *topn = fp->joints[nFTPartsJointTopN];
                DObj *transn = fp->joints[nFTPartsJointTransN];
                FTParts *root_parts = (root != NULL) ? ftGetParts(root) : NULL;
                FTParts *topn_parts = (topn != NULL) ? ftGetParts(topn) : NULL;
                FTParts *transn_parts = (transn != NULL) ? ftGetParts(transn) : NULL;

                port_log(
                    "SSB64 rollback debug: LandingAirNull ended early player=%d status=%d motion=%d tics=%u g_anim=%.3f "
                    "root=%p rw/rs/rf=%.3f/%.3f/%.3f rparts=%p/%d "
                    "topn=%p tw/ts/tf=%.3f/%.3f/%.3f tparts=%p/%d "
                    "transn=%p nw/ns/nf=%.3f/%.3f/%.3f nparts=%p/%d stick=%d,%d\n",
                    fp->player,
                    fp->status_id,
                    fp->motion_id,
                    fp->status_total_tics,
                    fighter_gobj->anim_frame,
                    root,
                    (root != NULL) ? root->anim_wait : 0.0F,
                    (root != NULL) ? root->anim_speed : 0.0F,
                    (root != NULL) ? root->anim_frame : 0.0F,
                    root_parts,
                    (root_parts != NULL) ? root_parts->is_have_anim : -1,
                    topn,
                    (topn != NULL) ? topn->anim_wait : 0.0F,
                    (topn != NULL) ? topn->anim_speed : 0.0F,
                    (topn != NULL) ? topn->anim_frame : 0.0F,
                    topn_parts,
                    (topn_parts != NULL) ? topn_parts->is_have_anim : -1,
                    transn,
                    (transn != NULL) ? transn->anim_wait : 0.0F,
                    (transn != NULL) ? transn->anim_speed : 0.0F,
                    (transn != NULL) ? transn->anim_frame : 0.0F,
                    transn_parts,
                    (transn_parts != NULL) ? transn_parts->is_have_anim : -1,
                    fp->input.pl.stick_range.x,
                    fp->input.pl.stick_range.y);

                sLandingAirNullEndLogCount++;
            }
        }
#endif
        proc_status(fighter_gobj);

        return TRUE;
    }
    else return FALSE;
}

// 0x800D94C4
void ftAnimEndSetWait(GObj *fighter_gobj)
{
    ftAnimEndCheckSetStatus(fighter_gobj, ftCommonWaitSetStatus);
}

// 0x800D94E8
void ftAnimEndSetFall(GObj *fighter_gobj)
{
    ftAnimEndCheckSetStatus(fighter_gobj, ftCommonFallSetStatus);
}
