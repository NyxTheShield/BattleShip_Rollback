#include "rollback_state.h"

#include "coroutine.h"

#include <stdint.h>
#include <string.h>

#ifndef _Static_assert
#define _Static_assert static_assert
#endif

extern "C" {
#include <ef/effect.h>
#include <ft/fighter.h>
#include <ft/ftdef.h>
#include <ft/ftmanager.h>
#include <gm/gmcamera.h>
#include <gr/ground.h>
#include <it/item.h>
#include <it/itdef.h>
#include <it/itmain.h>
#include <lb/library.h>
#include <sc/scmanager.h>
#include <sc/sctypes.h>
#include <sys/controller.h>
#include <sys/objhelper.h>
#include <sys/objman.h>
#include <sys/utils.h>
#include <wp/weapon.h>
#include <wp/wpdef.h>
#include <wp/wpmain.h>

extern ControllerInfo sSYControllerDescs[MAXCONTROLLERS];
extern OSContPad sSYControllerData[MAXCONTROLLERS];
extern s32 sFTMainHitLogID;
extern FTHitLog sFTMainHitLogs[10];
extern GObjThread *sGCThreadHead;
extern u32 sGCThreadsActive;
extern u32 sGCStacksActiveNum;
extern u32 sGCThreadStackSize;
extern GObjThreadStack *sGCThreadStackHead;
extern void (*sGCProcessFunction)(GObjProcess*);
extern GObjProcess *sGCProcessHead;
extern GObjProcess *sGCProcessQueue[6];
extern u32 sGCProcessesActive;
extern GObj *sGCCommonLinks[GC_COMMON_MAX_LINKS];
extern GObj *sGCCommonHead;
extern GObj *sGCCommonDLLinks[GC_COMMON_MAX_DLLINKS];
extern u32 sGCCommonsActiveNum;
extern XObj *sGCMatrixHead;
extern u32 sGCMatrixesActiveNum;
extern AObj *sGCAnimHead;
extern u32 sGCAnimsActiveNum;
extern MObj *sGCMaterialHead;
extern u32 sGCMaterialsActive;
extern DObj *sGCDrawHead;
extern u32 sGCDrawsActiveNum;
extern SObj *sGCSpriteHead;
extern u32 sGCSpritesActiveNum;
extern CObj *sGCCameraHead;
extern u32 sGCCamerasActiveNum;
extern GObj *gGCCurrentCommon;
extern GObj *gGCCurrentCamera;
extern GObj *gGCCurrentDisplay;
extern GObjProcess *gGCCurrentProcess;
extern u32 sGCRunStatus;
extern GCGfxLink gGCFrameQueueGfxLinks[64];
extern s32 dGCCurrentStatus;
extern ITStruct *gITManagerStructsAllocFree;
extern WPStruct *sWPManagerStructsAllocFree;
extern u32 sWPManagerGroupID;
extern GCSetup gPortRollbackGCSetup;
extern GObjThread *gPortRollbackGObjThreadsPool;
extern u32 gPortRollbackGObjThreadsNum;
extern GObjStack *gPortRollbackGObjThreadStacksPool;
extern u32 gPortRollbackGObjThreadStacksNum;
extern GObjProcess *gPortRollbackGObjProcessesPool;
extern u32 gPortRollbackGObjProcessesNum;
extern GObj *gPortRollbackGObjsPool;
extern u32 gPortRollbackGObjsNum;
extern size_t gPortRollbackGObjSize;
extern XObj *gPortRollbackXObjsPool;
extern u32 gPortRollbackXObjsNum;
extern AObj *gPortRollbackAObjsPool;
extern u32 gPortRollbackAObjsNum;
extern MObj *gPortRollbackMObjsPool;
extern u32 gPortRollbackMObjsNum;
extern DObj *gPortRollbackDObjsPool;
extern u32 gPortRollbackDObjsNum;
extern size_t gPortRollbackDObjSize;
extern SObj *gPortRollbackSObjsPool;
extern u32 gPortRollbackSObjsNum;
extern size_t gPortRollbackSObjSize;
extern CObj *gPortRollbackCObjsPool;
extern u32 gPortRollbackCObjsNum;
extern size_t gPortRollbackCObjSize;
extern OSId dGCProcessThreadID;
extern FTStruct *sFTManagerStructsAllocBuf;
extern FTStruct *sFTManagerStructsAllocFree;
extern FTParts *sFTManagerPartsAllocBuf;
extern FTParts *sFTManagerPartsAllocFree;
extern u32 gPortRollbackFTAllocCount;
extern size_t gFTManagerFigatreeHeapSize;
extern ITStruct *gPortRollbackITStructsAllocBuf;
extern WPStruct *gPortRollbackWPStructsAllocBuf;
extern EFStruct *gPortRollbackEFStructsAllocBuf;
extern EFStruct *sEFManagerStructsAllocFree;
extern s32 sEFManagerStructsFreeNum;
extern LBParticle *sLBParticleStructsAllocFree;
extern LBParticle *sLBParticleStructsAllocLinks[16];
extern LBGenerator *sLBParticleGeneratorsAllocFree;
extern LBGenerator *sLBParticleGeneratorsQueued;
extern LBGenerator *sLBParticleGeneratorsLastProcessed;
extern DObj *sLBParticleAttachDObjs[LBPARTICLE_ATTACH_DOBJ_NUM_MAX];
extern LBTransform *sLBParticleTransformsAllocFree;
extern u16 dLBParticleCurrentGeneratorID;
extern u8 dLBParticleCurrentTransformID;
extern u16 gLBParticleStructsUsedNum;
extern u16 gLBParticleGeneratorsUsedNum;
extern u16 gLBParticleTransformsUsedNum;
extern u16 D_ovl0_800D644E;
extern u16 D_ovl0_800D6450;
extern u16 D_ovl0_800D6452;
extern void lbParticleResetAllForRollback(void);

extern void port_log(const char *fmt, ...);
extern void rollback_crash_log_external(const char* fmt, ...);
extern int rollback_crash_log_is_active(void);
extern int rollback_crash_log_weapon_info_enabled(void);
extern int rollback_crash_log_audio_info_enabled(void);
extern int rollback_crash_log_allocator_info_enabled(void);
extern int rollback_crash_log_sanitize_info_enabled(void);
extern int rollback_crash_log_camera_info_enabled(void);
extern GObj* gGMCameraGObj;
extern f32 gGMCameraPauseCameraEyeY;
extern f32 gGMCameraPauseCameraEyeX;
extern Mtx44f gGMCameraMatrix;
extern GMCamera gGMCameraStruct;
}

namespace {

constexpr std::size_t kRollbackMaxFighters = 4;
constexpr std::size_t kRollbackMaxItems = 16;
constexpr std::size_t kRollbackMaxWeapons = 128;
constexpr std::size_t kRollbackMaxStageGObjs = 4;
constexpr std::size_t kRollbackFighterJointSlots = FTPARTS_JOINT_NUM_MAX;
constexpr std::size_t kRollbackMaxFighterDObjs = 128;
constexpr std::size_t kRollbackMaxObjectDObjs = 32;
constexpr std::size_t kRollbackMaxDObjXObjs = 5;
constexpr std::size_t kRollbackMaxDObjAObjs = 16;
constexpr std::size_t kRollbackMaxGObjProcesses = 4;
constexpr std::size_t kRollbackRawGObjThreadBytes = 1024 * 1024;
constexpr std::size_t kRollbackRawGObjThreadStackBytes = 8 * 1024 * 1024;
constexpr std::size_t kRollbackRawGObjProcessBytes = 256 * 1024;
constexpr std::size_t kRollbackRawGObjBytes = 512 * 1024;
constexpr std::size_t kRollbackRawXObjBytes = 512 * 1024;
constexpr std::size_t kRollbackRawAObjBytes = 512 * 1024;
constexpr std::size_t kRollbackRawMObjBytes = 512 * 1024;
constexpr std::size_t kRollbackRawDObjBytes = 1024 * 1024;
constexpr std::size_t kRollbackRawSObjBytes = 512 * 1024;
constexpr std::size_t kRollbackRawCObjBytes = 64 * 1024;
constexpr std::size_t kRollbackRawFTStructBytes = 128 * 1024;
constexpr std::size_t kRollbackRawFTPartsBytes = 256 * 1024;
constexpr std::size_t kRollbackRawITStructBytes = 512 * 1024;
constexpr std::size_t kRollbackRawWPStructBytes = 512 * 1024;
constexpr std::size_t kRollbackRawEFStructBytes = 128 * 1024;
constexpr std::size_t kRollbackRawFigatreeBytes = 512 * 1024;
constexpr std::uint64_t kRollbackHashOffset = 14695981039346656037ull;
constexpr std::uint64_t kRollbackHashPrime = 1099511628211ull;

const char* rollback_weapon_kind_name(std::int32_t kind)
{
    switch (kind) {
    case nWPKindPKThunderHead: return "PKThunderHead";
    case nWPKindPKThunderTrail: return "PKThunderTrail";
    case nWPKindPKFire: return "PKFire";
    case nWPKindEggThrow: return "EggThrow";
    case nWPKindYoshiStar: return "YoshiStar";
    default: return "Weapon";
    }
}

void rollback_rebuild_process_priority_queues();
bool rollback_is_wpstruct_in_active_gobjs(WPStruct* wp_struct);
bool rollback_is_active_weapon_gobj(GObj* gobj);

} // namespace

struct RollbackDObjExtraState {
    std::uint32_t xobj_count;
    XObj* xobjs[kRollbackMaxDObjXObjs];
    XObj xobj_states[kRollbackMaxDObjXObjs];
    std::uint32_t aobj_count;
    AObj* aobjs[kRollbackMaxDObjAObjs];
    AObj aobj_states[kRollbackMaxDObjAObjs];
    FTParts* fighter_parts;
    FTParts fighter_parts_state;
};

struct RollbackGObjProcessState {
    std::uint32_t process_count;
    GObjProcess* processes[kRollbackMaxGObjProcesses];
    GObjProcess process_states[kRollbackMaxGObjProcesses];
};

template <std::size_t Capacity>
struct RollbackRawBlock {
    void* address;
    std::size_t size;
    unsigned char bytes[Capacity];
};

struct RollbackAllocatorState {
    GObjThread* thread_head;
    std::uint32_t threads_active;
    std::uint32_t stacks_active;
    std::uint32_t thread_stack_size;
    GObjThreadStack* thread_stack_head;
    GObjThreadStack thread_stack_head_state;
    void (*process_function)(GObjProcess*);
    GObjProcess* process_head;
    GObjProcess* process_queue[6];
    std::uint32_t processes_active;
    GObj* common_head;
    GObj* common_links[GC_COMMON_MAX_LINKS];
    GObj* common_links_tail[GC_COMMON_MAX_LINKS];
    GObj* common_dl_links[GC_COMMON_MAX_DLLINKS];
    GObj* common_dl_links_tail[GC_COMMON_MAX_DLLINKS];
    std::uint32_t commons_active;
    XObj* matrix_head;
    std::uint32_t matrixes_active;
    AObj* anim_head;
    std::uint32_t anims_active;
    MObj* material_head;
    std::uint32_t materials_active;
    DObj* draw_head;
    std::uint32_t draws_active;
    SObj* sprite_head;
    std::uint32_t sprites_active;
    CObj* camera_head;
    std::uint32_t cameras_active;
    GObj* current_common;
    GObj* current_camera;
    GObj* current_display;
    GObjProcess* current_process;
    std::uint32_t run_status;
    GCGfxLink frame_queue_gfx_links[64];
    std::int32_t current_status;
    OSId process_thread_id;
    FTStruct* fighter_structs_alloc_free;
    FTParts* fighter_parts_alloc_free;
    ITStruct* item_structs_alloc_free;
    WPStruct* weapon_structs_alloc_free;
    EFStruct* effect_structs_alloc_free;
    std::int32_t effect_structs_free_num;
    LBParticle* particle_structs_alloc_free;
    LBParticle* particle_structs_alloc_links[16];
    LBGenerator* particle_generators_alloc_free;
    LBGenerator* particle_generators_queued;
    LBGenerator* particle_generators_last_processed;
    DObj* particle_attach_dobjs[LBPARTICLE_ATTACH_DOBJ_NUM_MAX];
    LBTransform* particle_transforms_alloc_free;
    std::uint16_t particle_current_generator_id;
    std::uint8_t particle_current_transform_id;
    std::uint16_t particle_structs_used_num;
    std::uint16_t particle_generators_used_num;
    std::uint16_t particle_transforms_used_num;
    std::uint16_t particle_structs_peak_num;
    std::uint16_t particle_generators_peak_num;
    std::uint16_t particle_transforms_peak_num;
    std::uint32_t weapon_group_id;
};

struct RollbackSnapshot {
    std::uint32_t frame_number;
    std::int32_t random_seed;
    RollbackAllocatorState allocators;

    SCBattleState battle_state;
    ControllerInfo controller_descs[MAXCONTROLLERS];
    OSContPad controller_data[MAXCONTROLLERS];
    SYController controller_devices[MAXCONTROLLERS];
    SYController controller_main;
    std::int8_t controller_device_statuses[MAXCONTROLLERS];
    std::uint32_t controller_connected_num;
    sb32 controller_is_update_data;
    std::uint32_t ft_manager_players_num;
    std::uint16_t ft_manager_motion_count;
    std::uint16_t ft_manager_stat_update_count;
    sb32 ft_main_is_damage_detect[GMCOMMON_PLAYERS_MAX];
    sb32 ft_main_is_attack_detect[GMCOMMON_PLAYERS_MAX];
    std::int32_t ft_main_hit_log_id;
    FTHitLog ft_main_hit_logs[10];
    ITRandomWeights item_random_weights;
    ITMonsterData item_monster_data;
    ITAppearActor item_appear_actor;
    std::int32_t item_display_mode;
    std::int32_t item_force_monster_kind;
    GObj* gm_camera_gobj;
    f32 gm_camera_pause_eye_y;
    f32 gm_camera_pause_eye_x;
    Mtx44f gm_camera_matrix;
    GMCamera gm_camera_struct;
    GRStruct ground_common_struct;

    std::uint32_t stage_gobj_count;
    GObj* stage_gobjs[kRollbackMaxStageGObjs];
    GObj stage_gobj_states[kRollbackMaxStageGObjs];
    RollbackGObjProcessState stage_process_states[kRollbackMaxStageGObjs];
    std::uint32_t stage_dobj_counts[kRollbackMaxStageGObjs];
    DObj* stage_dobjs[kRollbackMaxStageGObjs][kRollbackMaxObjectDObjs];
    DObj stage_dobj_states[kRollbackMaxStageGObjs][kRollbackMaxObjectDObjs];
    RollbackDObjExtraState stage_dobj_extra_states[kRollbackMaxStageGObjs][kRollbackMaxObjectDObjs];

    std::uint32_t fighter_count;
    GObj* fighter_gobjs[kRollbackMaxFighters];
    GObj fighter_gobj_states[kRollbackMaxFighters];
    RollbackGObjProcessState fighter_process_states[kRollbackMaxFighters];
    FTStruct fighters[kRollbackMaxFighters];
    std::uint32_t fighter_joint_counts[kRollbackMaxFighters];
    DObj* fighter_joint_dobjs[kRollbackMaxFighters][kRollbackMaxFighterDObjs];
    DObj fighter_joint_states[kRollbackMaxFighters][kRollbackMaxFighterDObjs];
    RollbackDObjExtraState fighter_joint_extra_states[kRollbackMaxFighters][kRollbackMaxFighterDObjs];

    std::uint32_t item_count;
    GObj* item_gobjs[kRollbackMaxItems];
    GObj item_gobj_states[kRollbackMaxItems];
    RollbackGObjProcessState item_process_states[kRollbackMaxItems];
    ITStruct items[kRollbackMaxItems];
    std::uint32_t item_dobj_counts[kRollbackMaxItems];
    DObj* item_dobjs[kRollbackMaxItems][kRollbackMaxObjectDObjs];
    DObj item_dobj_states[kRollbackMaxItems][kRollbackMaxObjectDObjs];
    RollbackDObjExtraState item_dobj_extra_states[kRollbackMaxItems][kRollbackMaxObjectDObjs];

    std::uint32_t weapon_count;
    GObj* weapon_gobjs[kRollbackMaxWeapons];
    GObj weapon_gobj_states[kRollbackMaxWeapons];
    RollbackGObjProcessState weapon_process_states[kRollbackMaxWeapons];
    WPStruct weapons[kRollbackMaxWeapons];
    std::uint32_t weapon_dobj_counts[kRollbackMaxWeapons];
    DObj* weapon_dobjs[kRollbackMaxWeapons][kRollbackMaxObjectDObjs];
    DObj weapon_dobj_states[kRollbackMaxWeapons][kRollbackMaxObjectDObjs];
    RollbackDObjExtraState weapon_dobj_extra_states[kRollbackMaxWeapons][kRollbackMaxObjectDObjs];

    RollbackRawBlock<kRollbackRawGObjThreadBytes> raw_gobj_threads;
    RollbackRawBlock<kRollbackRawGObjThreadStackBytes> raw_gobj_thread_stacks;
    RollbackRawBlock<kRollbackRawGObjProcessBytes> raw_gobj_processes;
    RollbackRawBlock<kRollbackRawGObjBytes> raw_gobjs;
    RollbackRawBlock<kRollbackRawXObjBytes> raw_xobjs;
    RollbackRawBlock<kRollbackRawAObjBytes> raw_aobjs;
    RollbackRawBlock<kRollbackRawMObjBytes> raw_mobjs;
    RollbackRawBlock<kRollbackRawDObjBytes> raw_dobjs;
    RollbackRawBlock<kRollbackRawSObjBytes> raw_sobjs;
    RollbackRawBlock<kRollbackRawCObjBytes> raw_cobjs;
    RollbackRawBlock<kRollbackRawFTStructBytes> raw_ft_structs;
    RollbackRawBlock<kRollbackRawFTPartsBytes> raw_ft_parts;
    RollbackRawBlock<kRollbackRawITStructBytes> raw_it_structs;
    RollbackRawBlock<kRollbackRawWPStructBytes> raw_wp_structs;
    RollbackRawBlock<kRollbackRawEFStructBytes> raw_ef_structs;
    RollbackRawBlock<kRollbackRawFigatreeBytes> raw_figatrees[kRollbackMaxFighters];
};

namespace {

bool rollback_is_gobj_in_free_list(GObj* gobj);

template <std::size_t MaxObjects>
void rollback_log_weapon_snapshot(const char* label, std::uint32_t frame, GObj* const (&gobjs)[MaxObjects], std::uint32_t object_count)
{
    if (!rollback_crash_log_weapon_info_enabled()) {
        return;
    }

    bool has_pkthunder = false;
    for (std::uint32_t object_index = 0; object_index < object_count; object_index++) {
        GObj* gobj = gobjs[object_index];
        WPStruct* wp = (gobj != nullptr) ? static_cast<WPStruct*>(gobj->user_data.p) : nullptr;

        if (wp != nullptr && (wp->kind == nWPKindPKThunderHead || wp->kind == nWPKindPKThunderTrail)) {
            has_pkthunder = true;
            break;
        }
    }

    if (!has_pkthunder) {
        return;
    }

    rollback_crash_log_external("WS tag=%s f=%u n=%u h=%p t=%p\n",
                                label,
                                frame,
                                object_count,
                                gGCCommonLinks[nGCCommonLinkIDWeapon],
                                sGCCommonLinks[nGCCommonLinkIDWeapon]);

    const std::uint32_t log_count = (object_count < 12) ? object_count : 12;
    for (std::uint32_t object_index = 0; object_index < log_count; object_index++) {
        GObj* gobj = gobjs[object_index];
        WPStruct* wp = (gobj != nullptr) ? static_cast<WPStruct*>(gobj->user_data.p) : nullptr;
        DObj* dobj = (gobj != nullptr) ? static_cast<DObj*>(gobj->obj) : nullptr;
        const int kind = (wp != nullptr) ? wp->kind : -1;
        const int status = (wp != nullptr && kind == nWPKindPKThunderHead) ? wp->weapon_vars.pkthunder.status :
                           (wp != nullptr && kind == nWPKindPKThunderTrail) ? wp->weapon_vars.pkthunder_trail.status : -1;
        GObj* parent = (wp != nullptr && kind == nWPKindPKThunderHead) ? wp->weapon_vars.pkthunder.parent_gobj :
                       (wp != nullptr && kind == nWPKindPKThunderTrail) ? wp->weapon_vars.pkthunder_trail.parent_gobj : nullptr;
        GObj* head = (wp != nullptr && kind == nWPKindPKThunderTrail) ? wp->weapon_vars.pkthunder_trail.head_gobj : nullptr;

        rollback_crash_log_external("W tag=%s i=%u g=%p id=%u ok=%u obj=%p wp=%p k=%d/%s own=%p par=%p hd=%p st=%d lf=%d grp=%u nx=%p pv=%p dp=%p p=%.1f,%.1f,%.1f\n",
                                    label,
                                    object_index,
                                    gobj,
                                    gobj != nullptr ? gobj->id : 0,
                                    gobj != nullptr ? static_cast<unsigned>(gobj->obj_kind) : 0,
                                    gobj != nullptr ? gobj->obj : nullptr,
                                    wp,
                                    kind,
                                    rollback_weapon_kind_name(kind),
                                    wp != nullptr ? wp->owner_gobj : nullptr,
                                    parent,
                                    head,
                                    status,
                                    wp != nullptr ? wp->lifetime : -1,
                                    wp != nullptr ? wp->group_id : 0,
                                    gobj != nullptr ? gobj->link_next : nullptr,
                                    gobj != nullptr ? gobj->link_prev : nullptr,
                                    dobj != nullptr ? dobj->parent : nullptr,
                                    dobj != nullptr ? dobj->translate.vec.f.x : 0.0F,
                                    dobj != nullptr ? dobj->translate.vec.f.y : 0.0F,
                                    dobj != nullptr ? dobj->translate.vec.f.z : 0.0F);
    }
}

void rollback_log_weapon_active_chain(const char* label, std::uint32_t frame)
{
    if (!rollback_crash_log_weapon_info_enabled()) {
        return;
    }

    rollback_crash_log_external("WC tag=%s f=%u h=%p t=%p\n",
                                label,
                                frame,
                                gGCCommonLinks[nGCCommonLinkIDWeapon],
                                sGCCommonLinks[nGCCommonLinkIDWeapon]);

    GObj* current_gobj = gGCCommonLinks[nGCCommonLinkIDWeapon];
    for (std::uint32_t index = 0; current_gobj != nullptr && index < 16; index++) {
        WPStruct* wp = wpGetStruct(current_gobj);
        DObj* dobj = (current_gobj->obj_kind == nGCCommonAppendDObj) ? DObjGetStruct(current_gobj) : nullptr;
        const int kind = (wp != nullptr) ? wp->kind : -1;
        const int status = (wp != nullptr && kind == nWPKindPKThunderHead) ? wp->weapon_vars.pkthunder.status :
                           (wp != nullptr && kind == nWPKindPKThunderTrail) ? wp->weapon_vars.pkthunder_trail.status : -1;
        GObj* parent = (wp != nullptr && kind == nWPKindPKThunderHead) ? wp->weapon_vars.pkthunder.parent_gobj :
                       (wp != nullptr && kind == nWPKindPKThunderTrail) ? wp->weapon_vars.pkthunder_trail.parent_gobj : nullptr;
        GObj* head = (wp != nullptr && kind == nWPKindPKThunderTrail) ? wp->weapon_vars.pkthunder_trail.head_gobj : nullptr;

        rollback_crash_log_external("C tag=%s i=%u g=%p id=%u ok=%u obj=%p wp=%p k=%d/%s own=%p par=%p hd=%p st=%d lf=%d grp=%u nx=%p pv=%p self=%d free=%d p=%.1f,%.1f,%.1f\n",
                                    label,
                                    index,
                                    current_gobj,
                                    current_gobj->id,
                                    static_cast<unsigned>(current_gobj->obj_kind),
                                    current_gobj->obj,
                                    wp,
                                    kind,
                                    rollback_weapon_kind_name(kind),
                                    wp != nullptr ? wp->owner_gobj : nullptr,
                                    parent,
                                    head,
                                    status,
                                    wp != nullptr ? wp->lifetime : -1,
                                    wp != nullptr ? wp->group_id : 0,
                                    current_gobj->link_next,
                                    current_gobj->link_prev,
                                    current_gobj->link_next == current_gobj,
                                    rollback_is_gobj_in_free_list(current_gobj),
                                    dobj != nullptr ? dobj->translate.vec.f.x : 0.0F,
                                    dobj != nullptr ? dobj->translate.vec.f.y : 0.0F,
                                    dobj != nullptr ? dobj->translate.vec.f.z : 0.0F);
        if (current_gobj->link_next == current_gobj) {
            break;
        }
        current_gobj = current_gobj->link_next;
    }
}

template <std::size_t MaxObjects, typename State, typename Getter>
std::uint32_t rollback_capture_objects(
    std::int32_t link_id,
    GObj* (&gobjs)[MaxObjects],
    State (&states)[MaxObjects],
    Getter get_state)
{
    std::uint32_t object_count = 0;
    GObj* current_gobj = gGCCommonLinks[link_id];

    while (current_gobj != nullptr && object_count < MaxObjects) {
        State* current_state = get_state(current_gobj);

        if (current_state != nullptr) {
            gobjs[object_count] = current_gobj;
            states[object_count] = *current_state;
            object_count++;
        }
        current_gobj = current_gobj->link_next;
    }
    return object_count;
}

template <std::size_t MaxObjects>
bool rollback_matches_object_list(std::int32_t link_id, GObj* const (&gobjs)[MaxObjects], std::uint32_t object_count)
{
    std::uint32_t object_index = 0;
    GObj* current_gobj = gGCCommonLinks[link_id];

    while (current_gobj != nullptr && object_index < object_count) {
        if (current_gobj != gobjs[object_index]) {
            return false;
        }
        current_gobj = current_gobj->link_next;
        object_index++;
    }
    return current_gobj == nullptr && object_index == object_count;
}

template <std::size_t MaxObjects>
void rollback_log_object_list_mismatch(const char* label, std::int32_t link_id, GObj* const (&gobjs)[MaxObjects], std::uint32_t object_count)
{
    std::uint32_t object_index = 0;
    GObj* current_gobj = gGCCommonLinks[link_id];

    while (current_gobj != nullptr && object_index < object_count) {
        if (current_gobj != gobjs[object_index]) {
            if (rollback_crash_log_sanitize_info_enabled()) {
                rollback_crash_log_external("LM tag=%s i=%u exp=%p act=%p aid=%u aok=%u nx=%p pv=%p eid=%u eok=%u\n",
                                            label,
                                            object_index,
                                            gobjs[object_index],
                                            current_gobj,
                                            current_gobj->id,
                                            static_cast<unsigned>(current_gobj->obj_kind),
                                            current_gobj->link_next,
                                            current_gobj->link_prev,
                                            gobjs[object_index] != nullptr ? gobjs[object_index]->id : 0,
                                            gobjs[object_index] != nullptr ? static_cast<unsigned>(gobjs[object_index]->obj_kind) : 0);
            }
            return;
        }
        current_gobj = current_gobj->link_next;
        object_index++;
    }

    if (rollback_crash_log_sanitize_info_enabled()) {
        rollback_crash_log_external("LL tag=%s expn=%u match=%u next=%p\n",
                                    label,
                                    object_count,
                                    object_index,
                                    current_gobj);
    }
}

template <std::size_t MaxObjects>
bool rollback_contains_object(GObj* const (&gobjs)[MaxObjects], std::uint32_t object_count, GObj* gobj)
{
    for (std::uint32_t object_index = 0; object_index < object_count; object_index++) {
        if (gobjs[object_index] == gobj) {
            return true;
        }
    }
    return false;
}

std::uint32_t rollback_capture_stage_gobjs(GObj** stage_gobjs)
{
    if (stage_gobjs == nullptr ||
        gSCManagerBattleState == nullptr ||
        gSCManagerBattleState->gkind != nGRKindPupupu) {
        return 0;
    }

    std::uint32_t stage_gobj_count = 0;

    for (std::size_t map_index = 0; map_index < kRollbackMaxStageGObjs; map_index++) {
        GObj* map_gobj = gGRCommonStruct.pupupu.map_gobj[map_index];

        if (map_gobj == nullptr) {
            continue;
        }

        bool already_captured = false;

        for (std::uint32_t captured_index = 0; captured_index < stage_gobj_count; captured_index++) {
            if (stage_gobjs[captured_index] == map_gobj) {
                already_captured = true;
                break;
            }
        }

        if (!already_captured && stage_gobj_count < kRollbackMaxStageGObjs) {
            stage_gobjs[stage_gobj_count++] = map_gobj;
        }
    }

    return stage_gobj_count;
}

template <std::size_t MaxObjects>
void rollback_prune_extra_objects(
    std::int32_t link_id,
    GObj* const (&gobjs)[MaxObjects],
    std::uint32_t object_count,
    void (*destroy_object)(GObj*))
{
    GObj* current_gobj = gGCCommonLinks[link_id];

    while (current_gobj != nullptr) {
        GObj* next_gobj = current_gobj->link_next;

        if (!rollback_contains_object(gobjs, object_count, current_gobj)) {
            destroy_object(current_gobj);
        }
        current_gobj = next_gobj;
    }
}

template <std::size_t MaxObjects, typename State, typename Getter>
bool rollback_restore_objects(
    std::int32_t link_id,
    GObj* const (&gobjs)[MaxObjects],
    State const (&states)[MaxObjects],
    std::uint32_t object_count,
    Getter get_state)
{
    if (!rollback_matches_object_list(link_id, gobjs, object_count)) {
        return false;
    }

    for (std::uint32_t object_index = 0; object_index < object_count; object_index++) {
        State* current_state = get_state(gobjs[object_index]);

        if (current_state == nullptr) {
            return false;
        }
        *current_state = states[object_index];
    }
    return true;
}

template <std::size_t MaxObjects>
void rollback_capture_gobjs(GObj* const (&gobjs)[MaxObjects], GObj (&gobj_states)[MaxObjects], std::uint32_t object_count)
{
    for (std::uint32_t object_index = 0; object_index < object_count; object_index++) {
        if (gobjs[object_index] != nullptr) {
            gobj_states[object_index] = *gobjs[object_index];
        }
    }
}

template <std::size_t MaxObjects>
bool rollback_restore_gobjs(GObj* const (&gobjs)[MaxObjects], GObj const (&gobj_states)[MaxObjects], std::uint32_t object_count)
{
    for (std::uint32_t object_index = 0; object_index < object_count; object_index++) {
        if (gobjs[object_index] == nullptr) {
            return false;
        }
        *gobjs[object_index] = gobj_states[object_index];
    }
    return true;
}

template <std::size_t MaxObjects>
bool rollback_relink_common_object_list(std::int32_t link_id, GObj* const (&gobjs)[MaxObjects], std::uint32_t object_count)
{
    if (link_id < 0 || link_id >= GC_COMMON_MAX_LINKS) {
        return false;
    }

    if (object_count == 0) {
        gGCCommonLinks[link_id] = nullptr;
        sGCCommonLinks[link_id] = nullptr;
        return true;
    }

    for (std::uint32_t object_index = 0; object_index < object_count; object_index++) {
        GObj* gobj = gobjs[object_index];

        if (gobj == nullptr) {
            return false;
        }
        gobj->link_id = link_id;
        gobj->link_prev = (object_index > 0) ? gobjs[object_index - 1] : nullptr;
        gobj->link_next = (object_index + 1 < object_count) ? gobjs[object_index + 1] : nullptr;
    }

    gGCCommonLinks[link_id] = gobjs[0];
    sGCCommonLinks[link_id] = gobjs[object_count - 1];
    return true;
}

void rollback_capture_allocator_state(RollbackAllocatorState* state)
{
    state->thread_head = sGCThreadHead;
    state->threads_active = sGCThreadsActive;
    state->stacks_active = sGCStacksActiveNum;
    state->thread_stack_size = sGCThreadStackSize;
    state->thread_stack_head = sGCThreadStackHead;
    if (sGCThreadStackHead != nullptr) {
        state->thread_stack_head_state = *sGCThreadStackHead;
    } else {
        memset(&state->thread_stack_head_state, 0, sizeof(state->thread_stack_head_state));
    }
    state->process_function = sGCProcessFunction;
    state->process_head = sGCProcessHead;
    memcpy(state->process_queue, sGCProcessQueue, sizeof(state->process_queue));
    state->processes_active = sGCProcessesActive;
    state->common_head = sGCCommonHead;
    memcpy(state->common_links, gGCCommonLinks, sizeof(state->common_links));
    memcpy(state->common_links_tail, sGCCommonLinks, sizeof(state->common_links_tail));
    memcpy(state->common_dl_links, gGCCommonDLLinks, sizeof(state->common_dl_links));
    memcpy(state->common_dl_links_tail, sGCCommonDLLinks, sizeof(state->common_dl_links_tail));
    state->commons_active = sGCCommonsActiveNum;
    state->matrix_head = sGCMatrixHead;
    state->matrixes_active = sGCMatrixesActiveNum;
    state->anim_head = sGCAnimHead;
    state->anims_active = sGCAnimsActiveNum;
    state->material_head = sGCMaterialHead;
    state->materials_active = sGCMaterialsActive;
    state->draw_head = sGCDrawHead;
    state->draws_active = sGCDrawsActiveNum;
    state->sprite_head = sGCSpriteHead;
    state->sprites_active = sGCSpritesActiveNum;
    state->camera_head = sGCCameraHead;
    state->cameras_active = sGCCamerasActiveNum;
    state->current_common = gGCCurrentCommon;
    state->current_camera = gGCCurrentCamera;
    state->current_display = gGCCurrentDisplay;
    state->current_process = gGCCurrentProcess;
    state->run_status = sGCRunStatus;
    memcpy(state->frame_queue_gfx_links, gGCFrameQueueGfxLinks, sizeof(state->frame_queue_gfx_links));
    state->current_status = dGCCurrentStatus;
    state->process_thread_id = dGCProcessThreadID;
    state->fighter_structs_alloc_free = sFTManagerStructsAllocFree;
    state->fighter_parts_alloc_free = sFTManagerPartsAllocFree;
    state->item_structs_alloc_free = gITManagerStructsAllocFree;
    state->weapon_structs_alloc_free = sWPManagerStructsAllocFree;
    state->effect_structs_alloc_free = sEFManagerStructsAllocFree;
    state->effect_structs_free_num = sEFManagerStructsFreeNum;
    state->particle_structs_alloc_free = sLBParticleStructsAllocFree;
    memcpy(state->particle_structs_alloc_links, sLBParticleStructsAllocLinks, sizeof(state->particle_structs_alloc_links));
    state->particle_generators_alloc_free = sLBParticleGeneratorsAllocFree;
    state->particle_generators_queued = sLBParticleGeneratorsQueued;
    state->particle_generators_last_processed = sLBParticleGeneratorsLastProcessed;
    memcpy(state->particle_attach_dobjs, sLBParticleAttachDObjs, sizeof(state->particle_attach_dobjs));
    state->particle_transforms_alloc_free = sLBParticleTransformsAllocFree;
    state->particle_current_generator_id = dLBParticleCurrentGeneratorID;
    state->particle_current_transform_id = dLBParticleCurrentTransformID;
    state->particle_structs_used_num = gLBParticleStructsUsedNum;
    state->particle_generators_used_num = gLBParticleGeneratorsUsedNum;
    state->particle_transforms_used_num = gLBParticleTransformsUsedNum;
    state->particle_structs_peak_num = D_ovl0_800D644E;
    state->particle_generators_peak_num = D_ovl0_800D6450;
    state->particle_transforms_peak_num = D_ovl0_800D6452;
    state->weapon_group_id = sWPManagerGroupID;
}

void rollback_restore_allocator_state(const RollbackAllocatorState* state)
{
    sGCThreadHead = state->thread_head;
    sGCThreadsActive = state->threads_active;
    sGCStacksActiveNum = state->stacks_active;
    sGCThreadStackSize = state->thread_stack_size;
    sGCThreadStackHead = state->thread_stack_head;
    if (sGCThreadStackHead != nullptr) {
        *sGCThreadStackHead = state->thread_stack_head_state;
    }
    sGCProcessFunction = state->process_function;
    sGCProcessHead = state->process_head;
    memcpy(sGCProcessQueue, state->process_queue, sizeof(state->process_queue));
    sGCProcessesActive = state->processes_active;
    sGCCommonHead = state->common_head;
    memcpy(gGCCommonLinks, state->common_links, sizeof(state->common_links));
    memcpy(sGCCommonLinks, state->common_links_tail, sizeof(state->common_links_tail));
    memcpy(gGCCommonDLLinks, state->common_dl_links, sizeof(state->common_dl_links));
    memcpy(sGCCommonDLLinks, state->common_dl_links_tail, sizeof(state->common_dl_links_tail));
    sGCCommonsActiveNum = state->commons_active;
    sGCMatrixHead = state->matrix_head;
    sGCMatrixesActiveNum = state->matrixes_active;
    sGCAnimHead = state->anim_head;
    sGCAnimsActiveNum = state->anims_active;
    sGCMaterialHead = state->material_head;
    sGCMaterialsActive = state->materials_active;
    sGCDrawHead = state->draw_head;
    sGCDrawsActiveNum = state->draws_active;
    sGCSpriteHead = state->sprite_head;
    sGCSpritesActiveNum = state->sprites_active;
    sGCCameraHead = state->camera_head;
    sGCCamerasActiveNum = state->cameras_active;
    gGCCurrentCommon = state->current_common;
    gGCCurrentCamera = state->current_camera;
    gGCCurrentDisplay = state->current_display;
    gGCCurrentProcess = state->current_process;
    sGCRunStatus = state->run_status;
    memcpy(gGCFrameQueueGfxLinks, state->frame_queue_gfx_links, sizeof(state->frame_queue_gfx_links));
    dGCCurrentStatus = state->current_status;
    dGCProcessThreadID = state->process_thread_id;
    sFTManagerStructsAllocFree = state->fighter_structs_alloc_free;
    sFTManagerPartsAllocFree = state->fighter_parts_alloc_free;
    gITManagerStructsAllocFree = state->item_structs_alloc_free;
    sWPManagerStructsAllocFree = state->weapon_structs_alloc_free;
    sEFManagerStructsAllocFree = state->effect_structs_alloc_free;
    sEFManagerStructsFreeNum = state->effect_structs_free_num;
    sLBParticleStructsAllocFree = state->particle_structs_alloc_free;
    memcpy(sLBParticleStructsAllocLinks, state->particle_structs_alloc_links, sizeof(state->particle_structs_alloc_links));
    sLBParticleGeneratorsAllocFree = state->particle_generators_alloc_free;
    sLBParticleGeneratorsQueued = state->particle_generators_queued;
    sLBParticleGeneratorsLastProcessed = state->particle_generators_last_processed;
    memcpy(sLBParticleAttachDObjs, state->particle_attach_dobjs, sizeof(state->particle_attach_dobjs));
    sLBParticleTransformsAllocFree = state->particle_transforms_alloc_free;
    dLBParticleCurrentGeneratorID = state->particle_current_generator_id;
    dLBParticleCurrentTransformID = state->particle_current_transform_id;
    gLBParticleStructsUsedNum = state->particle_structs_used_num;
    gLBParticleGeneratorsUsedNum = state->particle_generators_used_num;
    gLBParticleTransformsUsedNum = state->particle_transforms_used_num;
    D_ovl0_800D644E = state->particle_structs_peak_num;
    D_ovl0_800D6450 = state->particle_generators_peak_num;
    D_ovl0_800D6452 = state->particle_transforms_peak_num;
    sWPManagerGroupID = state->weapon_group_id;
}

void rollback_destroy_gobj_thread_coroutines()
{
#ifdef PORT
    if (gPortRollbackGObjThreadsPool == nullptr) {
        return;
    }

    for (std::uint32_t thread_index = 0; thread_index < gPortRollbackGObjThreadsNum; thread_index++) {
        OSThread* thread = &gPortRollbackGObjThreadsPool[thread_index].thread;

        if (thread->port_coroutine != nullptr) {
            port_coroutine_destroy(static_cast<PortCoroutine*>(thread->port_coroutine));
            thread->port_coroutine = nullptr;
        }
    }
#endif
}

void rollback_clear_restored_gobj_thread_coroutines()
{
#ifdef PORT
    if (gPortRollbackGObjThreadsPool == nullptr) {
        return;
    }

    for (std::uint32_t thread_index = 0; thread_index < gPortRollbackGObjThreadsNum; thread_index++) {
        OSThread* thread = &gPortRollbackGObjThreadsPool[thread_index].thread;

        thread->port_coroutine = nullptr;
        if (thread->port_entry != nullptr) {
            thread->state = OS_STATE_STOPPED;
        }
    }
#endif
}

void rollback_capture_gobj_processes(GObj* gobj, RollbackGObjProcessState* process_state)
{
    process_state->process_count = 0;

    if (gobj == nullptr) {
        return;
    }
    for (GObjProcess* process = gobj->gobjproc_head;
         process != nullptr && process_state->process_count < kRollbackMaxGObjProcesses;
         process = process->link_next) {
        process_state->processes[process_state->process_count] = process;
        process_state->process_states[process_state->process_count] = *process;
        process_state->process_count++;
    }
}

bool rollback_restore_gobj_processes(const RollbackGObjProcessState* process_state)
{
    if (process_state->process_count > kRollbackMaxGObjProcesses) {
        return false;
    }

    for (std::uint32_t process_index = 0; process_index < process_state->process_count; process_index++) {
        GObjProcess* process = process_state->processes[process_index];

        if (process == nullptr) {
            return false;
        }
        *process = process_state->process_states[process_index];
    }
    return true;
}

template <std::size_t MaxObjects>
void rollback_capture_gobj_processes_all(
    GObj* const (&gobjs)[MaxObjects],
    RollbackGObjProcessState (&process_states)[MaxObjects],
    std::uint32_t object_count)
{
    for (std::uint32_t object_index = 0; object_index < object_count; object_index++) {
        rollback_capture_gobj_processes(gobjs[object_index], &process_states[object_index]);
    }
}

template <std::size_t MaxObjects>
bool rollback_restore_gobj_processes_all(
    RollbackGObjProcessState const (&process_states)[MaxObjects],
    std::uint32_t object_count)
{
    for (std::uint32_t object_index = 0; object_index < object_count; object_index++) {
        if (!rollback_restore_gobj_processes(&process_states[object_index])) {
            return false;
        }
    }
    return true;
}

bool rollback_is_process_queued(GObjProcess* process)
{
    if (process == nullptr) {
        return false;
    }

    for (std::size_t priority = 0; priority < (sizeof(sGCProcessQueue) / sizeof(sGCProcessQueue[0])); priority++) {
        std::size_t visited = 0;

        for (GObjProcess* queued_process = sGCProcessQueue[priority];
             queued_process != nullptr && visited < 4096;
             queued_process = queued_process->priority_next, visited++) {
            if (queued_process == process) {
                return true;
            }
            if (queued_process->priority_next == queued_process) {
                break;
            }
        }
    }
    return false;
}

bool rollback_is_process_in_free_list(GObjProcess* process)
{
    if (process == nullptr) {
        return false;
    }

    std::size_t visited = 0;
    for (GObjProcess* free_process = sGCProcessHead;
         free_process != nullptr && visited < 4096;
         free_process = free_process->link_next, visited++) {
        if (free_process == process) {
            return true;
        }
        if (free_process->link_next == free_process) {
            break;
        }
    }
    return false;
}

bool rollback_is_process_in_list(GObjProcess* process, GObjProcess* head)
{
    std::size_t visited = 0;

    for (GObjProcess* current_process = head;
         current_process != nullptr && visited < 4096;
         current_process = current_process->link_next, visited++) {
        if (current_process == process) {
            return true;
        }
        if (current_process->link_next == current_process) {
            break;
        }
    }
    return false;
}

void rollback_release_detached_process(GObjProcess* process)
{
    if (process == nullptr || rollback_is_process_in_free_list(process)) {
        return;
    }

    process->parent_gobj = nullptr;
    process->priority_next = nullptr;
    process->priority_prev = nullptr;
    process->link_prev = nullptr;
    process->link_next = sGCProcessHead;
    sGCProcessHead = process;

    if (sGCProcessesActive > 0) {
        sGCProcessesActive--;
    }
}

void rollback_unlink_active_gobj_by_scan(GObj* gobj)
{
    if (gobj == nullptr || gobj->link_id >= GC_COMMON_MAX_LINKS) {
        return;
    }

    GObj* previous_gobj = nullptr;
    GObj* current_gobj = gGCCommonLinks[gobj->link_id];

    for (std::uint32_t visited = 0; current_gobj != nullptr && visited < 4096; visited++) {
        GObj* next_gobj = (current_gobj->link_next == current_gobj) ? nullptr : current_gobj->link_next;

        if (current_gobj == gobj) {
            if (previous_gobj != nullptr) {
                previous_gobj->link_next = next_gobj;
            } else {
                gGCCommonLinks[gobj->link_id] = next_gobj;
            }
            if (next_gobj != nullptr) {
                next_gobj->link_prev = previous_gobj;
            } else {
                sGCCommonLinks[gobj->link_id] = previous_gobj;
            }
            gobj->link_next = nullptr;
            gobj->link_prev = nullptr;
            return;
        }
        previous_gobj = current_gobj;
        current_gobj = next_gobj;
    }
}

void rollback_unlink_dl_gobj_by_scan(GObj* gobj)
{
    if (gobj == nullptr || gobj->dl_link_id >= GC_COMMON_MAX_DLLINKS) {
        return;
    }

    GObj* previous_gobj = nullptr;
    GObj* current_gobj = gGCCommonDLLinks[gobj->dl_link_id];

    for (std::uint32_t visited = 0; current_gobj != nullptr && visited < 4096; visited++) {
        GObj* next_gobj = (current_gobj->dl_link_next == current_gobj) ? nullptr : current_gobj->dl_link_next;

        if (current_gobj == gobj) {
            if (previous_gobj != nullptr) {
                previous_gobj->dl_link_next = next_gobj;
            } else {
                gGCCommonDLLinks[gobj->dl_link_id] = next_gobj;
            }
            if (next_gobj != nullptr) {
                next_gobj->dl_link_prev = previous_gobj;
            } else {
                sGCCommonDLLinks[gobj->dl_link_id] = previous_gobj;
            }
            gobj->dl_link_next = nullptr;
            gobj->dl_link_prev = nullptr;
            gobj->dl_link_id = GC_COMMON_MAX_DLLINKS;
            return;
        }
        previous_gobj = current_gobj;
        current_gobj = next_gobj;
    }

    gobj->dl_link_next = nullptr;
    gobj->dl_link_prev = nullptr;
    gobj->dl_link_id = GC_COMMON_MAX_DLLINKS;
}

void rollback_quarantine_restored_orphan_weapon_gobj(GObj* weapon_gobj)
{
    if (!rollback_is_active_weapon_gobj(weapon_gobj)) {
        return;
    }

    weapon_gobj->gobjproc_head = nullptr;
    weapon_gobj->gobjproc_tail = nullptr;

    rollback_unlink_dl_gobj_by_scan(weapon_gobj);
    rollback_unlink_active_gobj_by_scan(weapon_gobj);

    weapon_gobj->user_data.p = nullptr;
    weapon_gobj->obj = nullptr;
    weapon_gobj->obj_kind = nGCCommonAppendNone;
    weapon_gobj->link_next = nullptr;
    weapon_gobj->link_prev = nullptr;
    weapon_gobj->dl_link_next = nullptr;
    weapon_gobj->dl_link_prev = nullptr;
    weapon_gobj->dl_link_id = GC_COMMON_MAX_DLLINKS;
}

bool rollback_is_gobj_in_free_list(GObj* gobj)
{
    if (gobj == nullptr) {
        return false;
    }

    std::size_t visited = 0;
    for (GObj* free_gobj = sGCCommonHead;
         free_gobj != nullptr && visited < 4096;
         free_gobj = free_gobj->link_next, visited++) {
        if (free_gobj == gobj) {
            return true;
        }
        if (free_gobj->link_next == free_gobj) {
            break;
        }
    }
    return false;
}

bool rollback_is_gobj_in_active_common_lists(GObj* gobj)
{
    if (gobj == nullptr) {
        return false;
    }

    for (std::size_t link_id = 0; link_id < GC_COMMON_MAX_LINKS; link_id++) {
        std::size_t visited = 0;

        for (GObj* active_gobj = gGCCommonLinks[link_id];
             active_gobj != nullptr && visited < 4096;
             active_gobj = active_gobj->link_next, visited++) {
            if (active_gobj == gobj) {
                return true;
            }
            if (active_gobj->link_next == active_gobj) {
                break;
            }
        }
    }
    return false;
}

bool rollback_is_active_weapon_gobj(GObj* gobj)
{
    if (gobj == nullptr ||
        gobj->id != nGCCommonKindWeapon ||
        gobj->user_data.p == nullptr ||
        rollback_is_gobj_in_free_list(gobj)) {
        return false;
    }

    std::size_t visited = 0;
    for (GObj* weapon_gobj = gGCCommonLinks[nGCCommonLinkIDWeapon];
         weapon_gobj != nullptr && visited < 4096;
         weapon_gobj = weapon_gobj->link_next, visited++) {
        if (weapon_gobj == gobj) {
            return true;
        }
        if (weapon_gobj->link_next == weapon_gobj) {
            break;
        }
    }
    return false;
}

void rollback_sanitize_pkthunder_weapon_links()
{
    std::uint32_t repaired_trails = 0;
    std::uint32_t destroyed_trails = 0;

    std::size_t head_visited = 0;
    for (GObj* weapon_gobj = gGCCommonLinks[nGCCommonLinkIDWeapon];
         weapon_gobj != nullptr;
         weapon_gobj = weapon_gobj->link_next, head_visited++) {
        if (head_visited >= 4096) {
            break;
        }
        WPStruct* wp = static_cast<WPStruct*>(weapon_gobj->user_data.p);

        if (wp != nullptr && wp->kind == nWPKindPKThunderHead) {
            for (std::size_t trail_index = 0;
                 trail_index < ARRAY_COUNT(wp->weapon_vars.pkthunder.trail_gobj);
                 trail_index++) {
                wp->weapon_vars.pkthunder.trail_gobj[trail_index] = nullptr;
            }
        }
        if (weapon_gobj->link_next == weapon_gobj) {
            break;
        }
    }

    std::size_t trail_visited = 0;
    for (GObj* weapon_gobj = gGCCommonLinks[nGCCommonLinkIDWeapon];
         weapon_gobj != nullptr;
         weapon_gobj = weapon_gobj->link_next, trail_visited++) {
        if (trail_visited >= 4096) {
            break;
        }
        WPStruct* wp = static_cast<WPStruct*>(weapon_gobj->user_data.p);

        if (wp != nullptr && wp->kind == nWPKindPKThunderTrail) {
            GObj* head_gobj = wp->weapon_vars.pkthunder_trail.head_gobj;
            GObj* parent_gobj = wp->weapon_vars.pkthunder_trail.parent_gobj;
            WPStruct* head_wp = rollback_is_active_weapon_gobj(head_gobj) ? static_cast<WPStruct*>(head_gobj->user_data.p) : nullptr;
            const bool has_valid_head = (head_wp != nullptr && head_wp->kind == nWPKindPKThunderHead);
            const bool has_valid_parent = rollback_is_active_weapon_gobj(parent_gobj);
            const std::size_t trail_index = static_cast<std::size_t>(wp->weapon_vars.pkthunder_trail.trail_id);
            const bool has_valid_index = trail_index < (ARRAY_COUNT(wp->weapon_vars.pkthunder.trail_gobj) - 1);

            if (!has_valid_head || !has_valid_parent || !has_valid_index) {
                wp->weapon_vars.pkthunder_trail.status = nWPNessPKThunderStatusDestroy;
                wp->weapon_vars.pkthunder_trail.head_gobj = nullptr;
                wp->weapon_vars.pkthunder_trail.parent_gobj = nullptr;
                destroyed_trails++;
            } else {
                head_wp->weapon_vars.pkthunder.trail_gobj[trail_index] = weapon_gobj;
                repaired_trails++;
            }
        }
        if (weapon_gobj->link_next == weapon_gobj) {
            break;
        }
    }

    if (rollback_crash_log_weapon_info_enabled() && (repaired_trails != 0 || destroyed_trails != 0)) {
        rollback_crash_log_external("PKT san rep=%u del=%u\n", repaired_trails, destroyed_trails);
    }
}

void rollback_clear_unsnapshotted_audio_handles()
{
    std::uint32_t fighters_cleared = 0;
    std::uint32_t weapons_cleared = 0;

    std::size_t fighter_visited = 0;
    for (GObj* fighter_gobj = gGCCommonLinks[nGCCommonLinkIDFighter];
         fighter_gobj != nullptr && fighter_visited < 4096;
         fighter_gobj = fighter_gobj->link_next, fighter_visited++) {
        FTStruct* fp = (fighter_gobj->user_data.p != nullptr) ? ftGetStruct(fighter_gobj) : nullptr;

        if (fp != nullptr && (fp->p_sfx != nullptr || fp->p_voice != nullptr || fp->p_loop_sfx != nullptr ||
                              fp->sfx_id != 0 || fp->voice_id != 0 || fp->loop_sfx_id != 0)) {
            fp->p_sfx = nullptr;
            fp->sfx_id = 0;
            fp->p_voice = nullptr;
            fp->voice_id = 0;
            fp->p_loop_sfx = nullptr;
            fp->loop_sfx_id = 0;
            fighters_cleared++;
        }
        if (fighter_gobj->link_next == fighter_gobj) {
            break;
        }
    }

    std::size_t weapon_visited = 0;
    for (GObj* weapon_gobj = gGCCommonLinks[nGCCommonLinkIDWeapon];
         weapon_gobj != nullptr && weapon_visited < 4096;
         weapon_gobj = weapon_gobj->link_next, weapon_visited++) {
        WPStruct* wp = (weapon_gobj->user_data.p != nullptr) ? wpGetStruct(weapon_gobj) : nullptr;

        if (wp != nullptr && (wp->p_sfx != nullptr || wp->sfx_id != 0)) {
            wp->p_sfx = nullptr;
            wp->sfx_id = 0;
            weapons_cleared++;
        }
        if (weapon_gobj->link_next == weapon_gobj) {
            break;
        }
    }

    if (rollback_crash_log_audio_info_enabled() && (fighters_cleared != 0 || weapons_cleared != 0)) {
        rollback_crash_log_external("AUD clr f=%u w=%u\n", fighters_cleared, weapons_cleared);
    }
}

void rollback_sanitize_after_frame_impl()
{
    std::uint32_t pkthunder_trails_cleared = 0;
    std::uint32_t pkthunder_trails_ejected = 0;
    GObj* trails_to_eject[kRollbackMaxWeapons]{};

    std::size_t weapon_visited = 0;
    for (GObj* weapon_gobj = gGCCommonLinks[nGCCommonLinkIDWeapon];
         weapon_gobj != nullptr && weapon_visited < 4096;
         weapon_gobj = weapon_gobj->link_next, weapon_visited++) {
        WPStruct* wp = (weapon_gobj->user_data.p != nullptr) ? wpGetStruct(weapon_gobj) : nullptr;

        if (wp != nullptr &&
            wp->kind == nWPKindPKThunderTrail &&
            (wp->weapon_vars.pkthunder_trail.status & nWPNessPKThunderStatusDestroy)) {
            const bool has_active_head = rollback_is_active_weapon_gobj(wp->weapon_vars.pkthunder_trail.head_gobj);
            const bool has_active_parent = rollback_is_active_weapon_gobj(wp->weapon_vars.pkthunder_trail.parent_gobj);

            if (!has_active_head) {
                wp->weapon_vars.pkthunder_trail.head_gobj = nullptr;
                pkthunder_trails_cleared++;
            }
            if (!has_active_parent) {
                wp->weapon_vars.pkthunder_trail.parent_gobj = nullptr;
                pkthunder_trails_cleared++;
            }
            if ((!has_active_head || !has_active_parent) && pkthunder_trails_ejected < kRollbackMaxWeapons) {
                trails_to_eject[pkthunder_trails_ejected++] = weapon_gobj;
            }
        }
        if (weapon_gobj->link_next == weapon_gobj) {
            break;
        }
    }

    if (rollback_crash_log_weapon_info_enabled() && (pkthunder_trails_cleared != 0 || pkthunder_trails_ejected != 0)) {
        rollback_crash_log_external("PKT post pre clr=%u ej=%u\n", pkthunder_trails_cleared, pkthunder_trails_ejected);
    }

    for (std::uint32_t trail_index = 0; trail_index < pkthunder_trails_ejected; trail_index++) {
        GObj* trail_gobj = trails_to_eject[trail_index];
        if (rollback_is_active_weapon_gobj(trail_gobj)) {
            WPStruct* wp = (trail_gobj->user_data.p != nullptr) ? wpGetStruct(trail_gobj) : nullptr;
            if (rollback_crash_log_weapon_info_enabled()) {
                GObjProcess* process = trail_gobj->gobjproc_head;
                rollback_crash_log_external("PKT ej i=%u g=%p wp=%p obj=%p nx=%p pv=%p pr=%p pn=%p pp=%p po=%p\n",
                                            trail_index,
                                            trail_gobj,
                                            wp,
                                            trail_gobj->obj,
                                            trail_gobj->link_next,
                                            trail_gobj->link_prev,
                                            process,
                                            (process != nullptr) ? process->link_next : nullptr,
                                            (process != nullptr) ? process->link_prev : nullptr,
                                            (process != nullptr) ? process->parent_gobj : nullptr);
            }
            rollback_quarantine_restored_orphan_weapon_gobj(trail_gobj);
        }
    }

    if (rollback_crash_log_weapon_info_enabled() && (pkthunder_trails_cleared != 0 || pkthunder_trails_ejected != 0)) {
        rollback_crash_log_external("PKT post done clr=%u ej=%u\n", pkthunder_trails_cleared, pkthunder_trails_ejected);
    }
    if (pkthunder_trails_ejected != 0) {
        rollback_rebuild_process_priority_queues();
    }
}

std::uint32_t rollback_count_active_common_gobjs()
{
    std::uint32_t active_count = 0;

    for (std::size_t link_id = 0; link_id < GC_COMMON_MAX_LINKS; link_id++) {
        std::size_t visited = 0;

        for (GObj* active_gobj = gGCCommonLinks[link_id];
             active_gobj != nullptr && visited < 4096;
             active_gobj = active_gobj->link_next, visited++) {
            active_count++;
            if (active_gobj->link_next == active_gobj) {
                break;
            }
        }
    }
    return active_count;
}

void rollback_force_empty_common_free_list(const char* reason)
{
    sGCCommonHead = nullptr;
    const std::uint32_t active_count = rollback_count_active_common_gobjs();
    sGCCommonsActiveNum = active_count;

    if (rollback_crash_log_allocator_info_enabled()) {
            rollback_crash_log_external("FL obj=G force=0 why=%s act=%u pool=%p n=%u sz=%u\n",
                                    reason,
                                    active_count,
                                    gPortRollbackGObjsPool,
                                    gPortRollbackGObjsNum,
                                    gPortRollbackGObjSize);
    }
}

void rollback_rebuild_common_free_list_excluding_active()
{
    void* gobj_pool = gPortRollbackGObjsPool;
    const std::size_t gobj_stride = gPortRollbackGObjSize;
    const std::size_t gobj_count = gPortRollbackGObjsNum;

    if (gobj_pool == nullptr || gobj_stride < sizeof(GObj) || gobj_count == 0) {
        const std::uint32_t active_count = rollback_count_active_common_gobjs();
        sGCCommonsActiveNum = active_count;

        if (rollback_crash_log_allocator_info_enabled()) {
            rollback_crash_log_external("FL obj=G keep=dyn act=%u h=%p pool=%p n=%u sz=%u\n",
                                        active_count,
                                        sGCCommonHead,
                                        gobj_pool,
                                        static_cast<unsigned>(gobj_count),
                                        static_cast<unsigned>(gobj_stride));
        }
        return;
    }

    GObj* free_head = nullptr;
    std::uint32_t free_count = 0;
    auto* bytes = static_cast<unsigned char*>(gobj_pool);

    for (std::size_t gobj_index = 0; gobj_index < gobj_count; gobj_index++) {
        GObj* gobj = reinterpret_cast<GObj*>(bytes + (gobj_stride * gobj_index));

        if (!rollback_is_gobj_in_active_common_lists(gobj)) {
            gobj->link_prev = nullptr;
            gobj->link_next = free_head;
            free_head = gobj;
            free_count++;
        }
    }

    sGCCommonHead = free_head;
    const std::uint32_t active_count = rollback_count_active_common_gobjs();
    sGCCommonsActiveNum = active_count;

    if (rollback_crash_log_allocator_info_enabled()) {
        rollback_crash_log_external("FL obj=G reb act=%u free=%u n=%zu stride=%zu h=%p\n",
                                    active_count,
                                    free_count,
                                    gobj_count,
                                    gobj_stride,
                                    sGCCommonHead);
    }
}

bool rollback_dobj_tree_contains(DObj* root_dobj, DObj* target_dobj, std::uint32_t* visited_count)
{
    for (DObj* current_dobj = root_dobj;
         current_dobj != nullptr && *visited_count < 4096;
         current_dobj = current_dobj->sib_next) {
        (*visited_count)++;

        if (current_dobj == target_dobj) {
            return true;
        }
        if (current_dobj->child != nullptr &&
            rollback_dobj_tree_contains(current_dobj->child, target_dobj, visited_count)) {
            return true;
        }
        if (current_dobj->sib_next == current_dobj) {
            break;
        }
    }
    return false;
}

bool rollback_is_dobj_in_active_gobj_trees(DObj* dobj)
{
    if (dobj == nullptr) {
        return false;
    }

    for (std::size_t link_id = 0; link_id < GC_COMMON_MAX_LINKS; link_id++) {
        std::size_t visited_gobjs = 0;

        for (GObj* active_gobj = gGCCommonLinks[link_id];
             active_gobj != nullptr && visited_gobjs < 4096;
             active_gobj = active_gobj->link_next, visited_gobjs++) {
            if (active_gobj->obj_kind == nGCCommonAppendDObj && active_gobj->obj != nullptr) {
                std::uint32_t visited_dobjs = 0;

                if (rollback_dobj_tree_contains(DObjGetStruct(active_gobj), dobj, &visited_dobjs)) {
                    return true;
                }
            }
            if (active_gobj->link_next == active_gobj) {
                break;
            }
        }
    }
    return false;
}

void rollback_rebuild_dobj_free_list_excluding_active()
{
    void* dobj_pool = gPortRollbackDObjsPool;
    const std::size_t dobj_stride = gPortRollbackDObjSize;
    const std::size_t dobj_count = gPortRollbackDObjsNum;

    if (dobj_pool == nullptr || dobj_stride < sizeof(DObj) || dobj_count == 0) {
        if (rollback_crash_log_allocator_info_enabled()) {
            rollback_crash_log_external("FL obj=D keep=dyn h=%p act=%u pool=%p n=%zu stride=%zu\n",
                                        sGCDrawHead,
                                        sGCDrawsActiveNum,
                                        dobj_pool,
                                        dobj_count,
                                        dobj_stride);
        }
        return;
    }

    DObj* free_head = nullptr;
    std::uint32_t free_count = 0;
    auto* bytes = static_cast<unsigned char*>(dobj_pool);

    for (std::size_t dobj_index = 0; dobj_index < dobj_count; dobj_index++) {
        DObj* dobj = reinterpret_cast<DObj*>(bytes + (dobj_stride * dobj_index));

        if (!rollback_is_dobj_in_active_gobj_trees(dobj)) {
            dobj->alloc_free = free_head;
            free_head = dobj;
            free_count++;
        }
    }

    sGCDrawHead = free_head;
    sGCDrawsActiveNum = static_cast<u32>(dobj_count - free_count);

    if (rollback_crash_log_allocator_info_enabled()) {
        rollback_crash_log_external("FL obj=D reb act=%u free=%u n=%zu stride=%zu h=%p\n",
                                    sGCDrawsActiveNum,
                                    free_count,
                                    dobj_count,
                                    dobj_stride,
                                    sGCDrawHead);
    }
}

bool rollback_dobj_tree_references_xobj(DObj* root_dobj, XObj* target_xobj, std::uint32_t* visited_count)
{
    for (DObj* current_dobj = root_dobj;
         current_dobj != nullptr && *visited_count < 4096;
         current_dobj = current_dobj->sib_next) {
        (*visited_count)++;

        for (std::size_t xobj_index = 0; xobj_index < ARRAY_COUNT(current_dobj->xobjs); xobj_index++) {
            if (current_dobj->xobjs[xobj_index] == target_xobj) {
                return true;
            }
        }
        if (current_dobj->child != nullptr &&
            rollback_dobj_tree_references_xobj(current_dobj->child, target_xobj, visited_count)) {
            return true;
        }
        if (current_dobj->sib_next == current_dobj) {
            break;
        }
    }
    return false;
}

bool rollback_dobj_tree_references_aobj(DObj* root_dobj, AObj* target_aobj, std::uint32_t* visited_count)
{
    for (DObj* current_dobj = root_dobj;
         current_dobj != nullptr && *visited_count < 4096;
         current_dobj = current_dobj->sib_next) {
        (*visited_count)++;

        for (AObj* current_aobj = current_dobj->aobj; current_aobj != nullptr; current_aobj = current_aobj->next) {
            if (current_aobj == target_aobj) {
                return true;
            }
            if (current_aobj->next == current_aobj) {
                break;
            }
        }
        if (current_dobj->mobj != nullptr) {
            for (AObj* current_aobj = current_dobj->mobj->aobj; current_aobj != nullptr; current_aobj = current_aobj->next) {
                if (current_aobj == target_aobj) {
                    return true;
                }
                if (current_aobj->next == current_aobj) {
                    break;
                }
            }
        }
        if (current_dobj->child != nullptr &&
            rollback_dobj_tree_references_aobj(current_dobj->child, target_aobj, visited_count)) {
            return true;
        }
        if (current_dobj->sib_next == current_dobj) {
            break;
        }
    }
    return false;
}

void rollback_count_active_aobjs_in_tree(DObj* root_dobj, std::uint32_t* active_count)
{
    for (DObj* current_dobj = root_dobj;
         current_dobj != nullptr && *active_count < 4096;
         current_dobj = current_dobj->sib_next) {
        for (AObj* current_aobj = current_dobj->aobj;
             current_aobj != nullptr && *active_count < 4096;
             current_aobj = current_aobj->next) {
            (*active_count)++;
            if (current_aobj->next == current_aobj) {
                break;
            }
        }
        for (MObj* current_mobj = current_dobj->mobj;
             current_mobj != nullptr && *active_count < 4096;
             current_mobj = current_mobj->next) {
            for (AObj* current_aobj = current_mobj->aobj;
                 current_aobj != nullptr && *active_count < 4096;
                 current_aobj = current_aobj->next) {
                (*active_count)++;
                if (current_aobj->next == current_aobj) {
                    break;
                }
            }
            if (current_mobj->next == current_mobj) {
                break;
            }
        }
        if (current_dobj->child != nullptr) {
            rollback_count_active_aobjs_in_tree(current_dobj->child, active_count);
        }
        if (current_dobj->sib_next == current_dobj) {
            break;
        }
    }
}

std::uint32_t rollback_count_active_aobjs()
{
    std::uint32_t active_count = 0;

    for (std::size_t link_id = 0; link_id < GC_COMMON_MAX_LINKS; link_id++) {
        std::size_t visited_gobjs = 0;

        for (GObj* active_gobj = gGCCommonLinks[link_id];
             active_gobj != nullptr && visited_gobjs < 4096;
             active_gobj = active_gobj->link_next, visited_gobjs++) {
            if (active_gobj->obj_kind == nGCCommonAppendDObj && active_gobj->obj != nullptr) {
                rollback_count_active_aobjs_in_tree(DObjGetStruct(active_gobj), &active_count);
            }
            if (active_gobj->link_next == active_gobj) {
                break;
            }
        }
    }
    return active_count;
}

bool rollback_dobj_tree_references_mobj(DObj* root_dobj, MObj* target_mobj, std::uint32_t* visited_count)
{
    for (DObj* current_dobj = root_dobj;
         current_dobj != nullptr && *visited_count < 4096;
         current_dobj = current_dobj->sib_next) {
        (*visited_count)++;

        if (current_dobj->mobj == target_mobj) {
            return true;
        }
        if (current_dobj->child != nullptr &&
            rollback_dobj_tree_references_mobj(current_dobj->child, target_mobj, visited_count)) {
            return true;
        }
        if (current_dobj->sib_next == current_dobj) {
            break;
        }
    }
    return false;
}

template <typename Predicate>
bool rollback_any_active_dobj_tree_matches(Predicate predicate)
{
    for (std::size_t link_id = 0; link_id < GC_COMMON_MAX_LINKS; link_id++) {
        std::size_t visited_gobjs = 0;

        for (GObj* active_gobj = gGCCommonLinks[link_id];
             active_gobj != nullptr && visited_gobjs < 4096;
             active_gobj = active_gobj->link_next, visited_gobjs++) {
            if (active_gobj->obj_kind == nGCCommonAppendDObj && active_gobj->obj != nullptr && predicate(DObjGetStruct(active_gobj))) {
                return true;
            }
            if (active_gobj->link_next == active_gobj) {
                break;
            }
        }
    }
    return false;
}

void rollback_rebuild_xobj_free_list_excluding_active()
{
    if (gPortRollbackXObjsPool == nullptr || gPortRollbackXObjsNum == 0) {
        if (rollback_crash_log_allocator_info_enabled()) {
            rollback_crash_log_external("FL obj=X keep=dyn h=%p act=%u\n",
                                        sGCMatrixHead,
                                        sGCMatrixesActiveNum);
        }
        return;
    }

    XObj* free_head = nullptr;
    std::uint32_t free_count = 0;

    for (std::size_t xobj_index = 0; xobj_index < gPortRollbackXObjsNum; xobj_index++) {
        XObj* xobj = &gPortRollbackXObjsPool[xobj_index];
        bool active = rollback_any_active_dobj_tree_matches([xobj](DObj* root_dobj) {
            std::uint32_t visited_dobjs = 0;
            return rollback_dobj_tree_references_xobj(root_dobj, xobj, &visited_dobjs);
        });

        if (!active) {
            xobj->next = free_head;
            free_head = xobj;
            free_count++;
        }
    }

    sGCMatrixHead = free_head;
    sGCMatrixesActiveNum = gPortRollbackXObjsNum - free_count;

    if (rollback_crash_log_allocator_info_enabled()) {
        rollback_crash_log_external("FL obj=X reb act=%u free=%u n=%u h=%p\n",
                                    sGCMatrixesActiveNum,
                                    free_count,
                                    gPortRollbackXObjsNum,
                                    sGCMatrixHead);
    }
}

void rollback_rebuild_aobj_free_list_excluding_active()
{
    if (gPortRollbackAObjsPool == nullptr || gPortRollbackAObjsNum == 0) {
        const std::uint32_t active_count = rollback_count_active_aobjs();
        AObj* stale_head = sGCAnimHead;

        sGCAnimHead = nullptr;
        sGCAnimsActiveNum = active_count;

        if (rollback_crash_log_allocator_info_enabled()) {
            rollback_crash_log_external("FL obj=A drop=dyn stale_h=%p act=%u\n",
                                        stale_head,
                                        sGCAnimsActiveNum);
        }
        return;
    }

    AObj* free_head = nullptr;
    std::uint32_t free_count = 0;

    for (std::size_t aobj_index = 0; aobj_index < gPortRollbackAObjsNum; aobj_index++) {
        AObj* aobj = &gPortRollbackAObjsPool[aobj_index];
        bool active = rollback_any_active_dobj_tree_matches([aobj](DObj* root_dobj) {
            std::uint32_t visited_dobjs = 0;
            return rollback_dobj_tree_references_aobj(root_dobj, aobj, &visited_dobjs);
        });

        if (!active) {
            aobj->next = free_head;
            free_head = aobj;
            free_count++;
        }
    }

    sGCAnimHead = free_head;
    sGCAnimsActiveNum = gPortRollbackAObjsNum - free_count;

    if (rollback_crash_log_allocator_info_enabled()) {
        rollback_crash_log_external("FL obj=A reb act=%u free=%u n=%u h=%p\n",
                                    sGCAnimsActiveNum,
                                    free_count,
                                    gPortRollbackAObjsNum,
                                    sGCAnimHead);
    }
}

void rollback_rebuild_mobj_free_list_excluding_active()
{
    if (gPortRollbackMObjsPool == nullptr || gPortRollbackMObjsNum == 0) {
        if (rollback_crash_log_allocator_info_enabled()) {
            rollback_crash_log_external("FL obj=M keep=dyn h=%p act=%u\n",
                                        sGCMaterialHead,
                                        sGCMaterialsActive);
        }
        return;
    }

    MObj* free_head = nullptr;
    std::uint32_t free_count = 0;

    for (std::size_t mobj_index = 0; mobj_index < gPortRollbackMObjsNum; mobj_index++) {
        MObj* mobj = &gPortRollbackMObjsPool[mobj_index];
        bool active = rollback_any_active_dobj_tree_matches([mobj](DObj* root_dobj) {
            std::uint32_t visited_dobjs = 0;
            return rollback_dobj_tree_references_mobj(root_dobj, mobj, &visited_dobjs);
        });

        if (!active) {
            mobj->next = free_head;
            free_head = mobj;
            free_count++;
        }
    }

    sGCMaterialHead = free_head;
    sGCMaterialsActive = gPortRollbackMObjsNum - free_count;

    if (rollback_crash_log_allocator_info_enabled()) {
        rollback_crash_log_external("FL obj=M reb act=%u free=%u n=%u h=%p\n",
                                    sGCMaterialsActive,
                                    free_count,
                                    gPortRollbackMObjsNum,
                                    sGCMaterialHead);
    }
}

bool rollback_is_wpstruct_in_active_gobjs(WPStruct* wp_struct)
{
    if (wp_struct == nullptr) {
        return false;
    }

    for (std::size_t link_id = 0; link_id < GC_COMMON_MAX_LINKS; link_id++) {
        std::size_t visited = 0;

        for (GObj* active_gobj = gGCCommonLinks[link_id];
             active_gobj != nullptr && visited < 4096;
             active_gobj = active_gobj->link_next, visited++) {
            if (active_gobj->id == nGCCommonKindWeapon && active_gobj->user_data.p == wp_struct) {
                return true;
            }
            if (active_gobj->link_next == active_gobj) {
                break;
            }
        }
    }
    return false;
}

bool rollback_is_itstruct_in_active_gobjs(ITStruct* it_struct)
{
    if (it_struct == nullptr) {
        return false;
    }

    for (std::size_t link_id = 0; link_id < GC_COMMON_MAX_LINKS; link_id++) {
        std::size_t visited = 0;

        for (GObj* active_gobj = gGCCommonLinks[link_id];
             active_gobj != nullptr && visited < 4096;
             active_gobj = active_gobj->link_next, visited++) {
            if (active_gobj->id == nGCCommonKindItem && active_gobj->user_data.p == it_struct) {
                return true;
            }
            if (active_gobj->link_next == active_gobj) {
                break;
            }
        }
    }
    return false;
}

void rollback_rebuild_itstruct_free_list_excluding_active()
{
    ITStruct* free_head = nullptr;
    ITStruct* free_tail = nullptr;
    std::uint32_t free_count = 0;
    std::uint32_t pruned_count = 0;
    ITStruct* current_it = gITManagerStructsAllocFree;

    for (std::uint32_t visited = 0; current_it != nullptr && visited < ITEM_ALLOC_MAX; visited++) {
        ITStruct* next_it = current_it->next;

        if (!rollback_is_itstruct_in_active_gobjs(current_it)) {
            current_it->next = nullptr;
            if (free_tail != nullptr) {
                free_tail->next = current_it;
            } else {
                free_head = current_it;
            }
            free_tail = current_it;
            free_count++;
        } else {
            pruned_count++;
        }
        if (next_it == current_it) {
            break;
        }
        current_it = next_it;
    }

    gITManagerStructsAllocFree = free_head;

    if (rollback_crash_log_allocator_info_enabled()) {
        rollback_crash_log_external("FL obj=IT prune free=%u act=%u h=%p\n",
                                    free_count,
                                    pruned_count,
                                    gITManagerStructsAllocFree);
    }
}

void rollback_rebuild_wpstruct_free_list_excluding_active()
{
    WPStruct* free_head = nullptr;
    WPStruct* free_tail = nullptr;
    std::uint32_t free_count = 0;
    std::uint32_t pruned_count = 0;
    WPStruct* current_wp = sWPManagerStructsAllocFree;

    for (std::uint32_t visited = 0; current_wp != nullptr && visited < WEAPON_ALLOC_MAX; visited++) {
        WPStruct* next_wp = current_wp->next;

        if (!rollback_is_wpstruct_in_active_gobjs(current_wp)) {
            current_wp->next = nullptr;
            if (free_tail != nullptr) {
                free_tail->next = current_wp;
            } else {
                free_head = current_wp;
            }
            free_tail = current_wp;
            free_count++;
        } else {
            pruned_count++;
        }
        if (next_wp == current_wp) {
            break;
        }
        current_wp = next_wp;
    }

    sWPManagerStructsAllocFree = free_head;

    if (rollback_crash_log_allocator_info_enabled()) {
        rollback_crash_log_external("FL obj=WP prune free=%u act=%u h=%p\n",
                                    free_count,
                                    pruned_count,
                                    sWPManagerStructsAllocFree);
    }
}

bool rollback_is_efstruct_in_active_gobjs(EFStruct* ef_struct)
{
    if (ef_struct == nullptr) {
        return false;
    }

    for (std::size_t link_id = 0; link_id < GC_COMMON_MAX_LINKS; link_id++) {
        std::size_t visited = 0;

        for (GObj* active_gobj = gGCCommonLinks[link_id];
             active_gobj != nullptr && visited < 4096;
             active_gobj = active_gobj->link_next, visited++) {
            if (active_gobj->user_data.p == ef_struct) {
                return true;
            }
            if (active_gobj->link_next == active_gobj) {
                break;
            }
        }
    }
    return false;
}

void rollback_rebuild_efstruct_free_list_excluding_active()
{
    EFStruct* free_head = nullptr;
    EFStruct* free_tail = nullptr;
    std::uint32_t free_count = 0;
    std::uint32_t pruned_count = 0;
    EFStruct* current_ef = sEFManagerStructsAllocFree;

    for (std::uint32_t visited = 0; current_ef != nullptr && visited < EFFECT_ALLOC_NUM; visited++) {
        EFStruct* next_ef = current_ef->next;

        if (!rollback_is_efstruct_in_active_gobjs(current_ef)) {
            current_ef->next = nullptr;
            if (free_tail != nullptr) {
                free_tail->next = current_ef;
            } else {
                free_head = current_ef;
            }
            free_tail = current_ef;
            free_count++;
        } else {
            pruned_count++;
        }
        if (next_ef == current_ef) {
            break;
        }
        current_ef = next_ef;
    }

    sEFManagerStructsAllocFree = free_head;
    sEFManagerStructsFreeNum = static_cast<s32>(free_count);

    if (rollback_crash_log_allocator_info_enabled()) {
        rollback_crash_log_external("FL obj=EF prune free=%u act=%u h=%p\n",
                                    free_count,
                                    pruned_count,
                                    sEFManagerStructsAllocFree);
    }
}

void rollback_sanitize_active_gobj_lists()
{
    for (std::size_t link_id = 0; link_id < GC_COMMON_MAX_LINKS; link_id++) {
        GObj* previous_gobj = nullptr;
        GObj* current_gobj = gGCCommonLinks[link_id];
        std::size_t visited = 0;

        while (current_gobj != nullptr && visited < 4096) {
            const bool is_authoritative_rollback_list =
                (link_id == nGCCommonLinkIDFighter) ||
                (link_id == nGCCommonLinkIDItem) ||
                (link_id == nGCCommonLinkIDWeapon);
            if (current_gobj->link_next == current_gobj ||
                current_gobj->link_id != link_id ||
                (!is_authoritative_rollback_list && rollback_is_gobj_in_free_list(current_gobj))) {
                if (rollback_crash_log_sanitize_info_enabled()) {
                    rollback_crash_log_external("SAN L=%zu g=%p id=%u gl=%u pv=%p nx=%p why=%s\n",
                                                link_id,
                                                current_gobj,
                                                current_gobj->id,
                                                static_cast<unsigned>(current_gobj->link_id),
                                                previous_gobj,
                                                current_gobj->link_next,
                                                (current_gobj->link_next == current_gobj) ? "self-loop" :
                                                (current_gobj->link_id != link_id) ? "link-mismatch" : "free-list-member");
                }
                if (previous_gobj != nullptr) {
                    previous_gobj->link_next = nullptr;
                    sGCCommonLinks[link_id] = previous_gobj;
                } else {
                    gGCCommonLinks[link_id] = nullptr;
                    sGCCommonLinks[link_id] = nullptr;
                }
                current_gobj->link_next = nullptr;
                current_gobj->link_prev = nullptr;
                break;
            }
            previous_gobj = current_gobj;
            current_gobj = current_gobj->link_next;
            visited++;
        }
    }

    for (std::size_t dl_link_id = 0; dl_link_id < GC_COMMON_MAX_DLLINKS; dl_link_id++) {
        GObj* previous_gobj = nullptr;
        GObj* current_gobj = gGCCommonDLLinks[dl_link_id];
        std::size_t visited = 0;

        while (current_gobj != nullptr && visited < 4096) {
            if (current_gobj->dl_link_next == current_gobj ||
                current_gobj->dl_link_id != dl_link_id ||
                rollback_is_gobj_in_free_list(current_gobj)) {
                if (rollback_crash_log_sanitize_info_enabled()) {
                    rollback_crash_log_external("SAN DL=%zu g=%p id=%u gdl=%u pv=%p nx=%p why=%s\n",
                                                dl_link_id,
                                                current_gobj,
                                                current_gobj->id,
                                                static_cast<unsigned>(current_gobj->dl_link_id),
                                                previous_gobj,
                                                current_gobj->dl_link_next,
                                                (current_gobj->dl_link_next == current_gobj) ? "self-loop" :
                                                (current_gobj->dl_link_id != dl_link_id) ? "dl-mismatch" : "free-list-member");
                }
                if (previous_gobj != nullptr) {
                    previous_gobj->dl_link_next = nullptr;
                    sGCCommonDLLinks[dl_link_id] = previous_gobj;
                } else {
                    gGCCommonDLLinks[dl_link_id] = nullptr;
                    sGCCommonDLLinks[dl_link_id] = nullptr;
                }
                current_gobj->dl_link_next = nullptr;
                current_gobj->dl_link_prev = nullptr;
                break;
            }
            previous_gobj = current_gobj;
            current_gobj = current_gobj->dl_link_next;
            visited++;
        }
    }
}

void rollback_rebuild_process_priority_queues()
{
    GObjProcess* priority_tails[sizeof(sGCProcessQueue) / sizeof(sGCProcessQueue[0])] = {};

    memset(sGCProcessQueue, 0, sizeof(sGCProcessQueue));

    for (std::size_t link_id = 0; link_id < GC_COMMON_MAX_LINKS; link_id++) {
        std::size_t gobj_visited = 0;

        for (GObj* gobj = gGCCommonLinks[link_id];
             gobj != nullptr && gobj_visited < 4096;
             gobj = gobj->link_next, gobj_visited++) {
            if (rollback_is_gobj_in_free_list(gobj)) {
                break;
            }
            GObjProcess* previous_process = nullptr;
            std::size_t process_visited = 0;

            for (GObjProcess* process = gobj->gobjproc_head;
                 process != nullptr && process_visited < 256;
                 process_visited++) {
                GObjProcess* next_process = (process->link_next == process) ? nullptr : process->link_next;
                const std::uint32_t priority = process->priority;
                const bool is_weapon_process =
                    process->kind == nGCProcessKindFunc &&
                    (process->exec.func == wpProcessProcWeaponMain ||
                     process->exec.func == wpProcessProcSearchHitWeapon ||
                     process->exec.func == wpProcessProcHitCollisions);

                if (is_weapon_process &&
                    (gobj->id != nGCCommonKindWeapon ||
                     gobj->obj_kind != nGCCommonAppendDObj ||
                     gobj->user_data.p == nullptr)) {
                    if (rollback_crash_log_sanitize_info_enabled()) {
                        rollback_crash_log_external("PROC rm g=%p id=%u l=%u ok=%u p=%p fn=%p pri=%u nx=%p pv=%p why=%s\n",
                                                    gobj,
                                                    gobj->id,
                                                    static_cast<unsigned>(gobj->link_id),
                                                    static_cast<unsigned>(gobj->obj_kind),
                                                    process,
                                                    process->exec.func,
                                                    priority,
                                                    next_process,
                                                    previous_process,
                                                    "weapon-on-non-weapon");
                    }
                    if (previous_process != nullptr) {
                        previous_process->link_next = next_process;
                    } else {
                        gobj->gobjproc_head = next_process;
                    }
                    if (next_process != nullptr) {
                        next_process->link_prev = previous_process;
                    }
                    rollback_release_detached_process(process);
                    process = next_process;
                    continue;
                }

                process->parent_gobj = gobj;
                process->link_prev = previous_process;
                process->priority_next = nullptr;
                process->priority_prev = nullptr;

                if (priority < (sizeof(sGCProcessQueue) / sizeof(sGCProcessQueue[0]))) {
                    process->priority_prev = priority_tails[priority];
                    if (priority_tails[priority] != nullptr) {
                        priority_tails[priority]->priority_next = process;
                    } else {
                        sGCProcessQueue[priority] = process;
                    }
                    priority_tails[priority] = process;
                }

                previous_process = process;
                if (next_process == nullptr) {
                    process->link_next = nullptr;
                    break;
                }
                process = next_process;
            }
            gobj->gobjproc_tail = previous_process;
            if (gobj->link_next == gobj) {
                gobj->link_next = nullptr;
                break;
            }
        }
    }

    std::size_t free_process_visited = 0;
    for (GObjProcess* process = sGCProcessHead;
         process != nullptr && free_process_visited < 4096;
         process = process->link_next, free_process_visited++) {
        process->parent_gobj = nullptr;
        process->link_prev = nullptr;
        process->priority_next = nullptr;
        process->priority_prev = nullptr;
        if (process->link_next == process) {
            process->link_next = nullptr;
            break;
        }
    }
}

void rollback_repair_camera_process()
{
    if (gGMCameraGObj == nullptr) {
        return;
    }

    for (GObjProcess* process = gGMCameraGObj->gobjproc_head;
         process != nullptr;
         process = process->link_next) {
        if (process->parent_gobj == gGMCameraGObj &&
            process->kind == nGCProcessKindFunc &&
            process->exec.func == gmCameraRunFuncCamera &&
            rollback_is_process_queued(process)) {
            return;
        }
        if (process->link_next == process) {
            break;
        }
    }

    port_log("SSB64 rollback: repairing missing battle camera process camera=%p head=%p tail=%p func=%p status=%d\n",
             (void*)gGMCameraGObj,
             (void*)gGMCameraGObj->gobjproc_head,
             (void*)gGMCameraGObj->gobjproc_tail,
             (void*)gGMCameraStruct.func_camera,
             (int)gGMCameraStruct.status_curr);
    if (rollback_crash_log_camera_info_enabled()) {
        rollback_crash_log_external("CAM repair g=%p h=%p t=%p fn=%p st=%d\n",
                                    (void*)gGMCameraGObj,
                                    (void*)gGMCameraGObj->gobjproc_head,
                                    (void*)gGMCameraGObj->gobjproc_tail,
                                    (void*)gGMCameraStruct.func_camera,
                                    (int)gGMCameraStruct.status_curr);
    }

    gGMCameraGObj->gobjproc_head = nullptr;
    gGMCameraGObj->gobjproc_tail = nullptr;
    gcAddGObjProcess(gGMCameraGObj, gmCameraRunFuncCamera, nGCProcessKindFunc, 3);
}

void rollback_capture_dobj_extra_state(DObj* dobj, RollbackDObjExtraState* extra_state, bool include_fighter_parts)
{
    if (dobj == nullptr || extra_state == nullptr) {
        return;
    }

    extra_state->xobj_count = 0;
    const std::uint32_t xobj_count = (dobj->xobjs_num < kRollbackMaxDObjXObjs) ? dobj->xobjs_num : kRollbackMaxDObjXObjs;
    for (std::uint32_t xobj_index = 0; xobj_index < xobj_count; xobj_index++) {
        XObj* xobj = dobj->xobjs[xobj_index];

        if (xobj != nullptr) {
            extra_state->xobjs[extra_state->xobj_count] = xobj;
            extra_state->xobj_states[extra_state->xobj_count] = *xobj;
            extra_state->xobj_count++;
        }
    }

    extra_state->aobj_count = 0;
    for (AObj* aobj = dobj->aobj; aobj != nullptr && extra_state->aobj_count < kRollbackMaxDObjAObjs; aobj = aobj->next) {
        extra_state->aobjs[extra_state->aobj_count] = aobj;
        extra_state->aobj_states[extra_state->aobj_count] = *aobj;
        extra_state->aobj_count++;
    }

    extra_state->fighter_parts = nullptr;
    if (include_fighter_parts && dobj->user_data.p != nullptr) {
        extra_state->fighter_parts = ftGetParts(dobj);
        extra_state->fighter_parts_state = *extra_state->fighter_parts;
    }
}

bool rollback_restore_dobj_extra_state(const RollbackDObjExtraState* extra_state)
{
    if (extra_state == nullptr ||
        extra_state->xobj_count > kRollbackMaxDObjXObjs ||
        extra_state->aobj_count > kRollbackMaxDObjAObjs) {
        return false;
    }

    for (std::uint32_t xobj_index = 0; xobj_index < extra_state->xobj_count; xobj_index++) {
        if (extra_state->xobjs[xobj_index] == nullptr) {
            return false;
        }
        *extra_state->xobjs[xobj_index] = extra_state->xobj_states[xobj_index];
    }

    for (std::uint32_t aobj_index = 0; aobj_index < extra_state->aobj_count; aobj_index++) {
        if (extra_state->aobjs[aobj_index] == nullptr) {
            return false;
        }
        *extra_state->aobjs[aobj_index] = extra_state->aobj_states[aobj_index];
    }
    if (extra_state->fighter_parts != nullptr) {
        *extra_state->fighter_parts = extra_state->fighter_parts_state;
    }
    return true;
}

bool rollback_capture_fighter_dobj_if_new(RollbackSnapshot* snapshot, std::uint32_t fighter_index, DObj* dobj, std::uint32_t* dobj_count)
{
    if (dobj == nullptr) {
        return true;
    }

    for (std::uint32_t joint_index = 0; joint_index < *dobj_count; joint_index++) {
        if (snapshot->fighter_joint_dobjs[fighter_index][joint_index] == dobj) {
            return true;
        }
    }

    if (*dobj_count >= kRollbackMaxFighterDObjs) {
        return false;
    }

    const std::uint32_t current_index = (*dobj_count)++;

    snapshot->fighter_joint_dobjs[fighter_index][current_index] = dobj;
    snapshot->fighter_joint_states[fighter_index][current_index] = *dobj;
    rollback_capture_dobj_extra_state(dobj, &snapshot->fighter_joint_extra_states[fighter_index][current_index], true);

    return true;
}

bool rollback_capture_fighter_dobj_tree(RollbackSnapshot* snapshot, std::uint32_t fighter_index, DObj* dobj, std::uint32_t* dobj_count)
{
    for (DObj* current_dobj = dobj; current_dobj != nullptr; current_dobj = current_dobj->sib_next) {
        if (!rollback_capture_fighter_dobj_if_new(snapshot, fighter_index, current_dobj, dobj_count)) {
            return false;
        }

        if (current_dobj->child != nullptr) {
            if (!rollback_capture_fighter_dobj_tree(snapshot, fighter_index, current_dobj->child, dobj_count)) {
                return false;
            }
        }
    }
    return true;
}

bool rollback_capture_fighter_dobjs(RollbackSnapshot* snapshot)
{
    for (std::uint32_t fighter_index = 0; fighter_index < snapshot->fighter_count; fighter_index++) {
        const FTStruct& fighter = snapshot->fighters[fighter_index];
        std::uint32_t joint_count = 0;

        for (std::uint32_t joint_index = 0; joint_index < kRollbackFighterJointSlots; joint_index++) {
            if (!rollback_capture_fighter_dobj_if_new(snapshot, fighter_index, fighter.joints[joint_index], &joint_count)) {
                return false;
            }
        }

        if (snapshot->fighter_gobjs[fighter_index] != nullptr &&
            snapshot->fighter_gobjs[fighter_index]->obj_kind == nGCCommonAppendDObj &&
            snapshot->fighter_gobjs[fighter_index]->obj != nullptr) {
            if (!rollback_capture_fighter_dobj_tree(
                snapshot,
                fighter_index,
                DObjGetStruct(snapshot->fighter_gobjs[fighter_index]),
                &joint_count)) {
                return false;
            }
        }
        snapshot->fighter_joint_counts[fighter_index] = joint_count;
    }
    return true;
}

bool rollback_restore_fighter_dobjs(const RollbackSnapshot* snapshot)
{
    for (std::uint32_t fighter_index = 0; fighter_index < snapshot->fighter_count; fighter_index++) {
        const std::uint32_t joint_count = snapshot->fighter_joint_counts[fighter_index];

        if (joint_count > kRollbackMaxFighterDObjs) {
            return false;
        }
        for (std::uint32_t joint_index = 0; joint_index < joint_count; joint_index++) {
            DObj* joint = snapshot->fighter_joint_dobjs[fighter_index][joint_index];

            if (joint == nullptr) {
                return false;
            }
            *joint = snapshot->fighter_joint_states[fighter_index][joint_index];
            if (!rollback_restore_dobj_extra_state(&snapshot->fighter_joint_extra_states[fighter_index][joint_index])) {
                return false;
            }
        }
    }
    return true;
}

void rollback_capture_dobj_tree(
    DObj* dobj,
    DObj** dobjs,
    DObj* dobj_states,
    RollbackDObjExtraState* dobj_extra_states,
    std::uint32_t* dobj_count)
{
    for (DObj* current_dobj = dobj; current_dobj != nullptr && *dobj_count < kRollbackMaxObjectDObjs; current_dobj = current_dobj->sib_next) {
        const std::uint32_t current_index = (*dobj_count)++;

        dobjs[current_index] = current_dobj;
        dobj_states[current_index] = *current_dobj;
        rollback_capture_dobj_extra_state(current_dobj, &dobj_extra_states[current_index], false);

        if (current_dobj->child != nullptr) {
            rollback_capture_dobj_tree(current_dobj->child, dobjs, dobj_states, dobj_extra_states, dobj_count);
        }
    }
}

template <std::size_t MaxObjects>
void rollback_capture_object_dobj_trees(
    GObj* const (&gobjs)[MaxObjects],
    std::uint32_t object_count,
    std::uint32_t (&dobj_counts)[MaxObjects],
    DObj* (&dobjs)[MaxObjects][kRollbackMaxObjectDObjs],
    DObj (&dobj_states)[MaxObjects][kRollbackMaxObjectDObjs],
    RollbackDObjExtraState (&dobj_extra_states)[MaxObjects][kRollbackMaxObjectDObjs])
{
    for (std::uint32_t object_index = 0; object_index < object_count; object_index++) {
        dobj_counts[object_index] = 0;

        if (gobjs[object_index] != nullptr && gobjs[object_index]->obj_kind == nGCCommonAppendDObj && gobjs[object_index]->obj != nullptr) {
            rollback_capture_dobj_tree(
                DObjGetStruct(gobjs[object_index]),
                dobjs[object_index],
                dobj_states[object_index],
                dobj_extra_states[object_index],
                &dobj_counts[object_index]);
        }
    }
}

template <std::size_t MaxObjects>
bool rollback_restore_object_dobj_trees(
    std::uint32_t const (&dobj_counts)[MaxObjects],
    DObj* const (&dobjs)[MaxObjects][kRollbackMaxObjectDObjs],
    DObj const (&dobj_states)[MaxObjects][kRollbackMaxObjectDObjs],
    RollbackDObjExtraState const (&dobj_extra_states)[MaxObjects][kRollbackMaxObjectDObjs],
    std::uint32_t object_count)
{
    for (std::uint32_t object_index = 0; object_index < object_count; object_index++) {
        if (dobj_counts[object_index] > kRollbackMaxObjectDObjs) {
            return false;
        }
        for (std::uint32_t dobj_index = 0; dobj_index < dobj_counts[object_index]; dobj_index++) {
            DObj* dobj = dobjs[object_index][dobj_index];

            if (dobj == nullptr) {
                return false;
            }
            *dobj = dobj_states[object_index][dobj_index];
            if (!rollback_restore_dobj_extra_state(&dobj_extra_states[object_index][dobj_index])) {
                return false;
            }
        }
    }
    return true;
}

bool rollback_word_looks_like_pointer(std::uintptr_t word)
{
    return word >= 0x10000u;
}

void rollback_scrub_pointer_like_words(void* data, std::size_t size)
{
    auto* bytes = static_cast<unsigned char*>(data);
    const std::size_t word_size = sizeof(std::uintptr_t);

    for (std::size_t offset = 0; offset + word_size <= size; offset += word_size) {
        std::uintptr_t word = 0;
        memcpy(&word, bytes + offset, word_size);

        if (rollback_word_looks_like_pointer(word)) {
            memset(bytes + offset, 0, word_size);
        }
    }
}

std::uint64_t rollback_fnv1a(const void* data, std::size_t size, std::uint64_t hash)
{
    const auto* bytes = static_cast<const unsigned char*>(data);

    for (std::size_t i = 0; i < size; i++) {
        hash ^= bytes[i];
        hash *= kRollbackHashPrime;
    }
    return hash;
}

template <std::size_t Capacity>
bool rollback_capture_raw_block(RollbackRawBlock<Capacity>* block, void* address, std::size_t size)
{
    block->address = nullptr;
    block->size = 0;

    if (address == nullptr || size == 0) {
        return true;
    }
    if (size > Capacity) {
        return false;
    }

    block->address = address;
    block->size = size;
    memcpy(block->bytes, address, size);
    return true;
}

template <std::size_t Capacity>
bool rollback_restore_raw_block(const RollbackRawBlock<Capacity>* block)
{
    if (block->size > Capacity) {
        return false;
    }
    if (block->address == nullptr || block->size == 0) {
        return true;
    }

    memcpy(block->address, block->bytes, block->size);
    return true;
}

bool rollback_capture_raw_pools(RollbackSnapshot* snapshot)
{
    const std::size_t thread_stack_stride = sGCThreadStackSize + offsetof(GObjStack, stack);

    if (!rollback_capture_raw_block(&snapshot->raw_gobj_threads, gPortRollbackGObjThreadsPool, sizeof(GObjThread) * gPortRollbackGObjThreadsNum) ||
        !rollback_capture_raw_block(&snapshot->raw_gobj_thread_stacks, gPortRollbackGObjThreadStacksPool, thread_stack_stride * gPortRollbackGObjThreadStacksNum) ||
        !rollback_capture_raw_block(&snapshot->raw_gobj_processes, gPortRollbackGObjProcessesPool, sizeof(GObjProcess) * gPortRollbackGObjProcessesNum) ||
        !rollback_capture_raw_block(&snapshot->raw_gobjs, gPortRollbackGObjsPool, gPortRollbackGObjSize * gPortRollbackGObjsNum) ||
        !rollback_capture_raw_block(&snapshot->raw_xobjs, gPortRollbackXObjsPool, sizeof(XObj) * gPortRollbackXObjsNum) ||
        !rollback_capture_raw_block(&snapshot->raw_aobjs, gPortRollbackAObjsPool, sizeof(AObj) * gPortRollbackAObjsNum) ||
        !rollback_capture_raw_block(&snapshot->raw_mobjs, gPortRollbackMObjsPool, sizeof(MObj) * gPortRollbackMObjsNum) ||
        !rollback_capture_raw_block(&snapshot->raw_dobjs, gPortRollbackDObjsPool, gPortRollbackDObjSize * gPortRollbackDObjsNum) ||
        !rollback_capture_raw_block(&snapshot->raw_sobjs, gPortRollbackSObjsPool, gPortRollbackSObjSize * gPortRollbackSObjsNum) ||
        !rollback_capture_raw_block(&snapshot->raw_cobjs, gPortRollbackCObjsPool, gPortRollbackCObjSize * gPortRollbackCObjsNum) ||
        !rollback_capture_raw_block(&snapshot->raw_ft_structs, sFTManagerStructsAllocBuf, sizeof(FTStruct) * gPortRollbackFTAllocCount) ||
        !rollback_capture_raw_block(&snapshot->raw_ft_parts, sFTManagerPartsAllocBuf, sizeof(FTParts) * gPortRollbackFTAllocCount * FTPARTS_JOINT_NUM_MAX) ||
        !rollback_capture_raw_block(&snapshot->raw_it_structs, gPortRollbackITStructsAllocBuf, sizeof(ITStruct) * ITEM_ALLOC_MAX) ||
        !rollback_capture_raw_block(&snapshot->raw_wp_structs, gPortRollbackWPStructsAllocBuf, sizeof(WPStruct) * WEAPON_ALLOC_MAX) ||
        !rollback_capture_raw_block(&snapshot->raw_ef_structs, gPortRollbackEFStructsAllocBuf, sizeof(EFStruct) * EFFECT_ALLOC_NUM)) {
        return false;
    }

    for (std::uint32_t fighter_index = 0; fighter_index < snapshot->fighter_count && fighter_index < kRollbackMaxFighters; fighter_index++) {
        FTStruct* fighter = snapshot->fighter_gobjs[fighter_index] != nullptr ? ftGetStruct(snapshot->fighter_gobjs[fighter_index]) : nullptr;
        if (!rollback_capture_raw_block(
                &snapshot->raw_figatrees[fighter_index],
                (fighter != nullptr) ? fighter->figatree_heap : nullptr,
                (fighter != nullptr && fighter->figatree_heap != nullptr) ? gFTManagerFigatreeHeapSize : 0)) {
            return false;
        }
    }

    return true;
}

bool rollback_restore_raw_pools(const RollbackSnapshot* snapshot)
{
    rollback_destroy_gobj_thread_coroutines();

    if (!rollback_restore_raw_block(&snapshot->raw_gobj_threads) ||
        !rollback_restore_raw_block(&snapshot->raw_gobj_thread_stacks) ||
        !rollback_restore_raw_block(&snapshot->raw_gobj_processes) ||
        !rollback_restore_raw_block(&snapshot->raw_gobjs) ||
        !rollback_restore_raw_block(&snapshot->raw_xobjs) ||
        !rollback_restore_raw_block(&snapshot->raw_aobjs) ||
        !rollback_restore_raw_block(&snapshot->raw_mobjs) ||
        !rollback_restore_raw_block(&snapshot->raw_dobjs) ||
        !rollback_restore_raw_block(&snapshot->raw_sobjs) ||
        !rollback_restore_raw_block(&snapshot->raw_cobjs) ||
        !rollback_restore_raw_block(&snapshot->raw_ft_structs) ||
        !rollback_restore_raw_block(&snapshot->raw_ft_parts) ||
        !rollback_restore_raw_block(&snapshot->raw_it_structs) ||
        !rollback_restore_raw_block(&snapshot->raw_wp_structs) ||
        !rollback_restore_raw_block(&snapshot->raw_ef_structs)) {
        return false;
    }

    rollback_clear_restored_gobj_thread_coroutines();

    for (std::uint32_t fighter_index = 0; fighter_index < kRollbackMaxFighters; fighter_index++) {
        if (!rollback_restore_raw_block(&snapshot->raw_figatrees[fighter_index])) {
            return false;
        }
    }

    return true;
}

} // namespace

void rollback_sanitize_after_frame()
{
    rollback_sanitize_after_frame_impl();
}

void rollback_init()
{
}

void rollback_shutdown()
{
}

RollbackSnapshot* rollback_create_snapshot()
{
    return new RollbackSnapshot{};
}

void rollback_destroy_snapshot(RollbackSnapshot* snapshot)
{
    delete snapshot;
}

bool rollback_save_state(std::uint32_t frame, RollbackSnapshot* snapshot)
{
    if (snapshot == nullptr || gSCManagerBattleState == nullptr) {
        return false;
    }

    memset(snapshot, 0, sizeof(*snapshot));

    snapshot->frame_number = frame;
    snapshot->random_seed = syUtilsRandSeed();
    rollback_capture_allocator_state(&snapshot->allocators);
    snapshot->battle_state = *gSCManagerBattleState;
    memcpy(snapshot->controller_descs, sSYControllerDescs, sizeof(snapshot->controller_descs));
    memcpy(snapshot->controller_data, sSYControllerData, sizeof(snapshot->controller_data));
    memcpy(snapshot->controller_devices, gSYControllerDevices, sizeof(snapshot->controller_devices));
    memcpy(snapshot->controller_device_statuses, gSYControllerDeviceStatuses, sizeof(snapshot->controller_device_statuses));
    snapshot->controller_main = gSYControllerMain;
    snapshot->controller_connected_num = gSYControllerConnectedNum;
    snapshot->controller_is_update_data = sSYControllerIsUpdateData;
    snapshot->ft_manager_players_num = gFTManagerPlayersNum;
    snapshot->ft_manager_motion_count = gFTManagerMotionCount;
    snapshot->ft_manager_stat_update_count = gFTManagerStatUpdateCount;
    memcpy(snapshot->ft_main_is_damage_detect, gFTMainIsDamageDetect, sizeof(snapshot->ft_main_is_damage_detect));
    memcpy(snapshot->ft_main_is_attack_detect, gFTMainIsAttackDetect, sizeof(snapshot->ft_main_is_attack_detect));
    snapshot->ft_main_hit_log_id = sFTMainHitLogID;
    memcpy(snapshot->ft_main_hit_logs, sFTMainHitLogs, sizeof(snapshot->ft_main_hit_logs));
    snapshot->item_random_weights = gITManagerRandomWeights;
    snapshot->item_monster_data = gITManagerMonsterData;
    snapshot->item_appear_actor = gITManagerAppearActor;
    snapshot->item_display_mode = gITManagerDisplayMode;
    snapshot->item_force_monster_kind = dITManagerForceMonsterKind;
    snapshot->gm_camera_gobj = gGMCameraGObj;
    snapshot->gm_camera_pause_eye_y = gGMCameraPauseCameraEyeY;
    snapshot->gm_camera_pause_eye_x = gGMCameraPauseCameraEyeX;
    memcpy(snapshot->gm_camera_matrix, gGMCameraMatrix, sizeof(snapshot->gm_camera_matrix));
    snapshot->gm_camera_struct = gGMCameraStruct;
    snapshot->ground_common_struct = gGRCommonStruct;
    snapshot->stage_gobj_count = rollback_capture_stage_gobjs(snapshot->stage_gobjs);

    snapshot->fighter_count = rollback_capture_objects(
        nGCCommonLinkIDFighter,
        snapshot->fighter_gobjs,
        snapshot->fighters,
        [](GObj* fighter_gobj) { return ftGetStruct(fighter_gobj); });

    snapshot->item_count = rollback_capture_objects(
        nGCCommonLinkIDItem,
        snapshot->item_gobjs,
        snapshot->items,
        [](GObj* item_gobj) { return itGetStruct(item_gobj); });

    snapshot->weapon_count = rollback_capture_objects(
        nGCCommonLinkIDWeapon,
        snapshot->weapon_gobjs,
        snapshot->weapons,
        [](GObj* weapon_gobj) { return wpGetStruct(weapon_gobj); });
    rollback_log_weapon_active_chain("save-active-chain", frame);
    rollback_log_weapon_snapshot("save-captured", frame, snapshot->weapon_gobjs, snapshot->weapon_count);

    rollback_capture_gobjs(snapshot->fighter_gobjs, snapshot->fighter_gobj_states, snapshot->fighter_count);
    rollback_capture_gobjs(snapshot->item_gobjs, snapshot->item_gobj_states, snapshot->item_count);
    rollback_capture_gobjs(snapshot->weapon_gobjs, snapshot->weapon_gobj_states, snapshot->weapon_count);
    rollback_capture_gobjs(snapshot->stage_gobjs, snapshot->stage_gobj_states, snapshot->stage_gobj_count);
    rollback_capture_gobj_processes_all(snapshot->fighter_gobjs, snapshot->fighter_process_states, snapshot->fighter_count);
    rollback_capture_gobj_processes_all(snapshot->item_gobjs, snapshot->item_process_states, snapshot->item_count);
    rollback_capture_gobj_processes_all(snapshot->weapon_gobjs, snapshot->weapon_process_states, snapshot->weapon_count);
    rollback_capture_gobj_processes_all(snapshot->stage_gobjs, snapshot->stage_process_states, snapshot->stage_gobj_count);

    if (!rollback_capture_fighter_dobjs(snapshot)) {
        return false;
    }
    rollback_capture_object_dobj_trees(snapshot->stage_gobjs, snapshot->stage_gobj_count, snapshot->stage_dobj_counts, snapshot->stage_dobjs, snapshot->stage_dobj_states, snapshot->stage_dobj_extra_states);
    rollback_capture_object_dobj_trees(snapshot->item_gobjs, snapshot->item_count, snapshot->item_dobj_counts, snapshot->item_dobjs, snapshot->item_dobj_states, snapshot->item_dobj_extra_states);
    rollback_capture_object_dobj_trees(snapshot->weapon_gobjs, snapshot->weapon_count, snapshot->weapon_dobj_counts, snapshot->weapon_dobjs, snapshot->weapon_dobj_states, snapshot->weapon_dobj_extra_states);
    if (!rollback_capture_raw_pools(snapshot)) {
        return false;
    }

    return rollback_validate_snapshot(snapshot);
}

bool rollback_load_state(const RollbackSnapshot* snapshot)
{
    if (!rollback_validate_snapshot(snapshot) || gSCManagerBattleState == nullptr) {
        return false;
    }

    if (!rollback_restore_raw_pools(snapshot)) {
        return false;
    }
    rollback_restore_allocator_state(&snapshot->allocators);
    lbParticleResetAllForRollback();

    if (!rollback_matches_object_list(nGCCommonLinkIDFighter, snapshot->fighter_gobjs, snapshot->fighter_count)) {
        rollback_log_object_list_mismatch("fighter pre-restore", nGCCommonLinkIDFighter, snapshot->fighter_gobjs, snapshot->fighter_count);
    }
    if (!rollback_matches_object_list(nGCCommonLinkIDItem, snapshot->item_gobjs, snapshot->item_count)) {
        rollback_log_object_list_mismatch("item pre-restore", nGCCommonLinkIDItem, snapshot->item_gobjs, snapshot->item_count);
    }
    if (!rollback_matches_object_list(nGCCommonLinkIDWeapon, snapshot->weapon_gobjs, snapshot->weapon_count)) {
        rollback_log_object_list_mismatch("weapon pre-restore", nGCCommonLinkIDWeapon, snapshot->weapon_gobjs, snapshot->weapon_count);
    }
    rollback_log_weapon_snapshot("load-snapshot-before", snapshot->frame_number, snapshot->weapon_gobjs, snapshot->weapon_count);

    syUtilsSetRandomSeed(snapshot->random_seed);
    *gSCManagerBattleState = snapshot->battle_state;
    memcpy(sSYControllerDescs, snapshot->controller_descs, sizeof(snapshot->controller_descs));
    memcpy(sSYControllerData, snapshot->controller_data, sizeof(snapshot->controller_data));
    memcpy(gSYControllerDevices, snapshot->controller_devices, sizeof(snapshot->controller_devices));
    memcpy(gSYControllerDeviceStatuses, snapshot->controller_device_statuses, sizeof(snapshot->controller_device_statuses));
    gSYControllerMain = snapshot->controller_main;
    gSYControllerConnectedNum = snapshot->controller_connected_num;
    sSYControllerIsUpdateData = snapshot->controller_is_update_data;
    gFTManagerPlayersNum = snapshot->ft_manager_players_num;
    gFTManagerMotionCount = snapshot->ft_manager_motion_count;
    gFTManagerStatUpdateCount = snapshot->ft_manager_stat_update_count;
    memcpy(gFTMainIsDamageDetect, snapshot->ft_main_is_damage_detect, sizeof(snapshot->ft_main_is_damage_detect));
    memcpy(gFTMainIsAttackDetect, snapshot->ft_main_is_attack_detect, sizeof(snapshot->ft_main_is_attack_detect));
    sFTMainHitLogID = snapshot->ft_main_hit_log_id;
    memcpy(sFTMainHitLogs, snapshot->ft_main_hit_logs, sizeof(snapshot->ft_main_hit_logs));
    gITManagerRandomWeights = snapshot->item_random_weights;
    gITManagerMonsterData = snapshot->item_monster_data;
    gITManagerAppearActor = snapshot->item_appear_actor;
    gITManagerDisplayMode = snapshot->item_display_mode;
    dITManagerForceMonsterKind = snapshot->item_force_monster_kind;
    gGMCameraGObj = snapshot->gm_camera_gobj;
    gGMCameraPauseCameraEyeY = snapshot->gm_camera_pause_eye_y;
    gGMCameraPauseCameraEyeX = snapshot->gm_camera_pause_eye_x;
    memcpy(gGMCameraMatrix, snapshot->gm_camera_matrix, sizeof(snapshot->gm_camera_matrix));
    gGMCameraStruct = snapshot->gm_camera_struct;
    gGRCommonStruct = snapshot->ground_common_struct;

    bool restored = true;

    restored = restored && rollback_restore_gobjs(snapshot->stage_gobjs, snapshot->stage_gobj_states, snapshot->stage_gobj_count);
    restored = restored && rollback_restore_gobjs(snapshot->fighter_gobjs, snapshot->fighter_gobj_states, snapshot->fighter_count);
    restored = restored && rollback_restore_gobjs(snapshot->item_gobjs, snapshot->item_gobj_states, snapshot->item_count);
    restored = restored && rollback_restore_gobjs(snapshot->weapon_gobjs, snapshot->weapon_gobj_states, snapshot->weapon_count);
    restored = restored && rollback_relink_common_object_list(nGCCommonLinkIDFighter, snapshot->fighter_gobjs, snapshot->fighter_count);
    restored = restored && rollback_relink_common_object_list(nGCCommonLinkIDItem, snapshot->item_gobjs, snapshot->item_count);
    restored = restored && rollback_relink_common_object_list(nGCCommonLinkIDWeapon, snapshot->weapon_gobjs, snapshot->weapon_count);
    rollback_log_weapon_snapshot("load-after-relink", snapshot->frame_number, snapshot->weapon_gobjs, snapshot->weapon_count);
    restored = restored && rollback_restore_gobj_processes_all(snapshot->stage_process_states, snapshot->stage_gobj_count);
    restored = restored && rollback_restore_gobj_processes_all(snapshot->fighter_process_states, snapshot->fighter_count);
    restored = restored && rollback_restore_gobj_processes_all(snapshot->item_process_states, snapshot->item_count);
    restored = restored && rollback_restore_gobj_processes_all(snapshot->weapon_process_states, snapshot->weapon_count);
    restored = restored && rollback_restore_objects(
        nGCCommonLinkIDFighter,
        snapshot->fighter_gobjs,
        snapshot->fighters,
        snapshot->fighter_count,
        [](GObj* fighter_gobj) { return ftGetStruct(fighter_gobj); });
    restored = restored && rollback_restore_objects(
        nGCCommonLinkIDItem,
        snapshot->item_gobjs,
        snapshot->items,
        snapshot->item_count,
        [](GObj* item_gobj) { return itGetStruct(item_gobj); });
    restored = restored && rollback_restore_objects(
        nGCCommonLinkIDWeapon,
        snapshot->weapon_gobjs,
        snapshot->weapons,
        snapshot->weapon_count,
        [](GObj* weapon_gobj) { return wpGetStruct(weapon_gobj); });
    restored = restored && rollback_restore_object_dobj_trees(snapshot->stage_dobj_counts, snapshot->stage_dobjs, snapshot->stage_dobj_states, snapshot->stage_dobj_extra_states, snapshot->stage_gobj_count);
    restored = restored && rollback_restore_fighter_dobjs(snapshot);
    restored = restored && rollback_restore_object_dobj_trees(snapshot->item_dobj_counts, snapshot->item_dobjs, snapshot->item_dobj_states, snapshot->item_dobj_extra_states, snapshot->item_count);
    restored = restored && rollback_restore_object_dobj_trees(snapshot->weapon_dobj_counts, snapshot->weapon_dobjs, snapshot->weapon_dobj_states, snapshot->weapon_dobj_extra_states, snapshot->weapon_count);

    if (restored) {
        rollback_log_weapon_active_chain("load-before-final-relink", snapshot->frame_number);
        restored = restored && rollback_relink_common_object_list(nGCCommonLinkIDFighter, snapshot->fighter_gobjs, snapshot->fighter_count);
        restored = restored && rollback_relink_common_object_list(nGCCommonLinkIDItem, snapshot->item_gobjs, snapshot->item_count);
        restored = restored && rollback_relink_common_object_list(nGCCommonLinkIDWeapon, snapshot->weapon_gobjs, snapshot->weapon_count);
        rollback_log_weapon_snapshot("load-after-final-relink", snapshot->frame_number, snapshot->weapon_gobjs, snapshot->weapon_count);
        rollback_log_weapon_active_chain("load-after-final-relink", snapshot->frame_number);
        rollback_sanitize_active_gobj_lists();
        rollback_rebuild_common_free_list_excluding_active();
        rollback_rebuild_xobj_free_list_excluding_active();
        rollback_rebuild_aobj_free_list_excluding_active();
        rollback_rebuild_mobj_free_list_excluding_active();
        rollback_rebuild_dobj_free_list_excluding_active();
        rollback_rebuild_itstruct_free_list_excluding_active();
        rollback_rebuild_wpstruct_free_list_excluding_active();
        rollback_rebuild_efstruct_free_list_excluding_active();
        rollback_sanitize_pkthunder_weapon_links();
        rollback_clear_unsnapshotted_audio_handles();
        rollback_log_weapon_snapshot("load-after-sanitize", snapshot->frame_number, snapshot->weapon_gobjs, snapshot->weapon_count);
        rollback_log_weapon_active_chain("load-after-sanitize", snapshot->frame_number);
        rollback_rebuild_process_priority_queues();
        rollback_repair_camera_process();
    } else {
        rollback_crash_log_external("LOAD fail f=%u ft=%u it=%u wp=%u\n",
                                    snapshot->frame_number,
                                    snapshot->fighter_count,
                                    snapshot->item_count,
                                    snapshot->weapon_count);
    }
    return restored;
}

bool rollback_validate_snapshot(const RollbackSnapshot* snapshot)
{
    if (snapshot == nullptr) {
        return false;
    }
    if (snapshot->fighter_count > kRollbackMaxFighters ||
        snapshot->item_count > kRollbackMaxItems ||
        snapshot->weapon_count > kRollbackMaxWeapons ||
        snapshot->stage_gobj_count > kRollbackMaxStageGObjs) {
        return false;
    }
    if (snapshot->fighter_count == 0) {
        return false;
    }

    for (std::uint32_t object_index = 0; object_index < snapshot->fighter_count; object_index++) {
        if (snapshot->fighter_gobjs[object_index] == nullptr) {
            return false;
        }
        if (snapshot->fighter_joint_counts[object_index] > kRollbackMaxFighterDObjs) {
            return false;
        }
    }
    for (std::uint32_t object_index = 0; object_index < snapshot->item_count; object_index++) {
        if (snapshot->item_gobjs[object_index] == nullptr) {
            return false;
        }
    }
    for (std::uint32_t object_index = 0; object_index < snapshot->weapon_count; object_index++) {
        if (snapshot->weapon_gobjs[object_index] == nullptr) {
            return false;
        }
    }
    return true;
}

bool rollback_hash_state_parts(std::uint32_t frame, RollbackStateHashParts* out_parts)
{
    if (out_parts == nullptr) {
        return false;
    }

    memset(out_parts, 0, sizeof(*out_parts));

    static RollbackSnapshot snapshot;
    memset(&snapshot, 0, sizeof(snapshot));
    if (!rollback_save_state(frame, &snapshot)) {
        return false;
    }

    struct HashBattlePlayer {
        std::uint8_t pkind;
        std::uint8_t fkind;
        std::uint8_t player;
        std::int8_t stock_count;
        std::int32_t falls;
        std::int32_t score;
        std::int32_t total_damage_all;
        std::int32_t stock_damage_all;
    };

    struct HashBattleState {
        std::uint32_t frame_number;
        std::int32_t random_seed;
        std::uint8_t game_type;
        std::uint8_t gkind;
        std::uint8_t game_rules;
        std::uint8_t game_status;
        std::uint32_t time_remain;
        std::uint32_t time_passed;
        std::uint32_t fighter_count;
        std::uint32_t item_count;
        std::uint32_t weapon_count;
        std::uint32_t item_spawn_wait;
        std::int32_t item_force_monster_kind;
        HashBattlePlayer players[GMCOMMON_PLAYERS_MAX];
    };

    struct HashStageHazardState {
        std::uint8_t pupupu_whispy_status;
        std::uint16_t pupupu_whispy_wind_wait;
        std::uint16_t pupupu_whispy_wind_duration;
        std::int8_t pupupu_lr_players;
        std::uint8_t pupupu_flowers_back_status;
        std::uint8_t pupupu_flowers_back_wait;
        std::uint8_t pupupu_flowers_front_status;
        std::uint8_t pupupu_flowers_front_wait;
        std::int8_t pupupu_whispy_eyes_status;
        std::int8_t pupupu_whispy_mouth_status;
        std::int8_t pupupu_whispy_eyes_texture;
        std::int8_t pupupu_whispy_mouth_texture;
    };

    struct HashAttackRecordState {
        std::int32_t victim_object;
        std::uint32_t is_interact_hurt;
        std::uint32_t is_interact_shield;
        std::uint32_t is_interact_reflect;
        std::uint32_t is_interact_absorb;
        std::uint32_t group_id;
        std::uint32_t timer_rehit;
    };

    struct HashFighterAttackCollState {
        std::int32_t attack_state;
        std::uint32_t group_id;
        std::int32_t joint_id;
        std::int32_t damage;
        std::int32_t element;
        Vec3f offset;
        float size;
        std::int32_t angle;
        std::int32_t knockback_scale;
        std::int32_t knockback_weight;
        std::int32_t knockback_base;
        std::int32_t shield_damage;
        std::uint32_t fgm_level;
        std::uint32_t fgm_kind;
        std::uint32_t is_hit_air;
        std::uint32_t is_hit_ground;
        std::uint32_t can_rebound;
        std::uint32_t is_scale_pos;
        std::uint32_t motion_attack_id;
        std::uint16_t motion_count;
        std::uint16_t stat_count;
        Vec3f pos_curr;
        Vec3f pos_prev;
        HashAttackRecordState attack_records[GMATTACKREC_NUM_MAX];
        FTAttackMatrix attack_matrix;
    };

    struct HashFighterDamageCollState {
        std::int32_t hitstatus;
        std::int32_t joint_id;
        std::int32_t placement;
        std::int32_t is_grabbable;
        Vec3f offset;
        Vec3f size;
    };

    struct HashFighterState {
        std::int32_t fkind;
        std::int32_t pkind;
        std::uint8_t player;
        std::uint8_t team;
        std::int8_t stock_count;
        std::uint8_t jumps_used;
        std::int32_t status_id;
        std::int32_t motion_id;
        std::uint32_t status_total_tics;
        std::int32_t percent_damage;
        std::int32_t shield_health;
        std::uint32_t hitlag_tics;
        std::int32_t lr;
        std::int32_t ga;
        Vec3f translate;
        Vec3f vel_air;
        Vec3f vel_damage_air;
        Vec3f vel_ground;
        float vel_damage_ground;
        FTPlayerInput player_input;
        std::uint16_t motion_count;
        std::uint32_t motion_attack_id;
        std::uint32_t is_damage_coll_modify;
        std::int32_t invincible_tics;
        std::int32_t intangible_tics;
        std::int32_t special_hitstatus;
        std::int32_t star_invincible_tics;
        std::int32_t star_hitstatus;
        std::int32_t hitstatus;
        HashFighterAttackCollState attack_colls[ARRAY_COUNT(FTStruct::attack_colls)];
        HashFighterDamageCollState damage_colls[ARRAY_COUNT(FTStruct::damage_colls)];
    };

    struct HashItemState {
        std::int32_t kind;
        std::int32_t type;
        std::uint8_t team;
        std::uint8_t player;
        std::int32_t player_num;
        std::int32_t percent_damage;
        std::uint32_t hitlag_tics;
        std::int32_t lr;
        std::int32_t ga;
        std::int32_t lifetime;
        std::uint16_t multi;
        std::uint32_t event_id;
        std::uint32_t is_hold;
        std::uint32_t is_damage_all;
        std::uint32_t is_thrown;
        std::int32_t damage_queue;
        std::int32_t attack_state;
        std::int32_t attack_damage;
        std::int32_t attack_size;
        std::int32_t attack_angle;
        std::int32_t damage_hitstatus;
        Vec3f translate;
        Vec3f vel_air;
        float vel_ground;
        std::uint16_t linkbomb_scale_int;
        std::uint16_t linkbomb_scale_id;
        std::uint16_t linkbomb_drop_update_wait;
    };

    struct HashWeaponState {
        std::int32_t kind;
        std::uint8_t team;
        std::uint8_t player;
        std::int32_t player_num;
        std::int32_t lr;
        std::int32_t ga;
        std::int32_t lifetime;
        std::uint32_t group_id;
        std::uint32_t is_hitlag_victim;
        std::uint32_t is_hitlag_weapon;
        std::int32_t attack_state;
        std::int32_t attack_damage;
        std::int32_t attack_size;
        std::int32_t attack_angle;
        Vec3f translate;
        Vec3f vel_air;
        float vel_ground;
    };

    HashBattleState battle_hash{};

    battle_hash.frame_number = snapshot.frame_number;
    battle_hash.random_seed = snapshot.random_seed;
    battle_hash.game_type = snapshot.battle_state.game_type;
    battle_hash.gkind = snapshot.battle_state.gkind;
    battle_hash.game_rules = snapshot.battle_state.game_rules;
    battle_hash.game_status = snapshot.battle_state.game_status;
    battle_hash.time_remain = snapshot.battle_state.time_remain;
    battle_hash.time_passed = snapshot.battle_state.time_passed;
    battle_hash.fighter_count = snapshot.fighter_count;
    battle_hash.item_count = snapshot.item_count;
    battle_hash.weapon_count = snapshot.weapon_count;
    battle_hash.item_spawn_wait = snapshot.item_appear_actor.spawn_wait;
    battle_hash.item_force_monster_kind = snapshot.item_force_monster_kind;

    for (std::uint32_t player = 0; player < GMCOMMON_PLAYERS_MAX; player++) {
        battle_hash.players[player].pkind = snapshot.battle_state.players[player].pkind;
        battle_hash.players[player].fkind = snapshot.battle_state.players[player].fkind;
        battle_hash.players[player].player = snapshot.battle_state.players[player].player;
        battle_hash.players[player].stock_count = snapshot.battle_state.players[player].stock_count;
        battle_hash.players[player].falls = snapshot.battle_state.players[player].falls;
        battle_hash.players[player].score = snapshot.battle_state.players[player].score;
        battle_hash.players[player].total_damage_all = snapshot.battle_state.players[player].total_damage_all;
        battle_hash.players[player].stock_damage_all = snapshot.battle_state.players[player].stock_damage_all;
    }

    out_parts->battle = rollback_fnv1a(&battle_hash, sizeof(battle_hash), kRollbackHashOffset);
    battle_hash.random_seed = 0;
    out_parts->battle_no_rng = rollback_fnv1a(&battle_hash, sizeof(battle_hash), kRollbackHashOffset);
    HashStageHazardState stage_hash{};
    stage_hash.pupupu_whispy_status = snapshot.ground_common_struct.pupupu.whispy_status;
    stage_hash.pupupu_whispy_wind_wait = snapshot.ground_common_struct.pupupu.whispy_wind_wait;
    stage_hash.pupupu_whispy_wind_duration = snapshot.ground_common_struct.pupupu.whispy_wind_duration;
    stage_hash.pupupu_lr_players = snapshot.ground_common_struct.pupupu.lr_players;
    stage_hash.pupupu_flowers_back_status = snapshot.ground_common_struct.pupupu.flowers_back_status;
    stage_hash.pupupu_flowers_back_wait = snapshot.ground_common_struct.pupupu.flowers_back_wait;
    stage_hash.pupupu_flowers_front_status = snapshot.ground_common_struct.pupupu.flowers_front_status;
    stage_hash.pupupu_flowers_front_wait = snapshot.ground_common_struct.pupupu.flowers_front_wait;
    stage_hash.pupupu_whispy_eyes_status = snapshot.ground_common_struct.pupupu.whispy_eyes_status;
    stage_hash.pupupu_whispy_mouth_status = snapshot.ground_common_struct.pupupu.whispy_mouth_status;
    stage_hash.pupupu_whispy_eyes_texture = snapshot.ground_common_struct.pupupu.whispy_eyes_texture;
    stage_hash.pupupu_whispy_mouth_texture = snapshot.ground_common_struct.pupupu.whispy_mouth_texture;
    out_parts->stage = rollback_fnv1a(&stage_hash, sizeof(stage_hash), kRollbackHashOffset);
    out_parts->fighter_count = snapshot.fighter_count;
    out_parts->item_count = snapshot.item_count;
    out_parts->weapon_count = snapshot.weapon_count;

    std::uint64_t hash = rollback_fnv1a(&out_parts->battle, sizeof(out_parts->battle), kRollbackHashOffset);
    hash = rollback_fnv1a(&out_parts->stage, sizeof(out_parts->stage), hash);

    const auto encode_gobj_reference = [](const GObj* gobj) -> std::int32_t {
        if (gobj == nullptr) {
            return 0;
        }
        for (std::uint32_t fighter_index = 0; fighter_index < snapshot.fighter_count; fighter_index++) {
            if (snapshot.fighter_gobjs[fighter_index] == gobj) {
                return static_cast<std::int32_t>(0x100 + fighter_index);
            }
        }
        for (std::uint32_t item_index = 0; item_index < snapshot.item_count; item_index++) {
            if (snapshot.item_gobjs[item_index] == gobj) {
                return static_cast<std::int32_t>(0x200 + item_index);
            }
        }
        for (std::uint32_t weapon_index = 0; weapon_index < snapshot.weapon_count; weapon_index++) {
            if (snapshot.weapon_gobjs[weapon_index] == gobj) {
                return static_cast<std::int32_t>(0x300 + weapon_index);
            }
        }
        for (std::uint32_t stage_index = 0; stage_index < snapshot.stage_gobj_count; stage_index++) {
            if (snapshot.stage_gobjs[stage_index] == gobj) {
                return static_cast<std::int32_t>(0x400 + stage_index);
            }
        }
        return -1;
    };

    for (std::uint32_t object_index = 0; object_index < snapshot.fighter_count; object_index++) {
        const FTStruct& fighter = snapshot.fighters[object_index];
        HashFighterState fighter_hash{};

        fighter_hash.fkind = fighter.fkind;
        fighter_hash.pkind = fighter.pkind;
        fighter_hash.player = fighter.player;
        fighter_hash.team = fighter.team;
        fighter_hash.stock_count = fighter.stock_count;
        fighter_hash.jumps_used = fighter.jumps_used;
        fighter_hash.status_id = fighter.status_id;
        fighter_hash.motion_id = fighter.motion_id;
        fighter_hash.status_total_tics = fighter.status_total_tics;
        fighter_hash.percent_damage = fighter.percent_damage;
        fighter_hash.shield_health = fighter.shield_health;
        fighter_hash.hitlag_tics = fighter.hitlag_tics;
        fighter_hash.lr = fighter.lr;
        fighter_hash.ga = fighter.ga;
        fighter_hash.vel_air = fighter.physics.vel_air;
        fighter_hash.vel_damage_air = fighter.physics.vel_damage_air;
        fighter_hash.vel_ground = fighter.physics.vel_ground;
        fighter_hash.vel_damage_ground = fighter.physics.vel_damage_ground;
        fighter_hash.player_input = fighter.input.pl;
        fighter_hash.motion_count = fighter.motion_count;
        fighter_hash.motion_attack_id = fighter.motion_attack_id;
        fighter_hash.is_damage_coll_modify = fighter.is_damage_coll_modify;
        fighter_hash.invincible_tics = fighter.invincible_tics;
        fighter_hash.intangible_tics = fighter.intangible_tics;
        fighter_hash.special_hitstatus = fighter.special_hitstatus;
        fighter_hash.star_invincible_tics = fighter.star_invincible_tics;
        fighter_hash.star_hitstatus = fighter.star_hitstatus;
        fighter_hash.hitstatus = fighter.hitstatus;

        if (fighter.coll_data.p_translate != nullptr) {
            fighter_hash.translate = *fighter.coll_data.p_translate;
        }

        for (std::uint32_t attack_index = 0; attack_index < ARRAY_COUNT(fighter.attack_colls); attack_index++) {
            const FTAttackColl& attack_coll = fighter.attack_colls[attack_index];
            HashFighterAttackCollState& attack_hash = fighter_hash.attack_colls[attack_index];

            attack_hash.attack_state = attack_coll.attack_state;
            attack_hash.group_id = attack_coll.group_id;
            attack_hash.joint_id = attack_coll.joint_id;
            attack_hash.damage = attack_coll.damage;
            attack_hash.element = attack_coll.element;
            attack_hash.offset = attack_coll.offset;
            attack_hash.size = attack_coll.size;
            attack_hash.angle = attack_coll.angle;
            attack_hash.knockback_scale = attack_coll.knockback_scale;
            attack_hash.knockback_weight = attack_coll.knockback_weight;
            attack_hash.knockback_base = attack_coll.knockback_base;
            attack_hash.shield_damage = attack_coll.shield_damage;
            attack_hash.fgm_level = attack_coll.fgm_level;
            attack_hash.fgm_kind = attack_coll.fgm_kind;
            attack_hash.is_hit_air = attack_coll.is_hit_air;
            attack_hash.is_hit_ground = attack_coll.is_hit_ground;
            attack_hash.can_rebound = attack_coll.can_rebound;
            attack_hash.is_scale_pos = attack_coll.is_scale_pos;
            attack_hash.motion_attack_id = attack_coll.motion_attack_id;
            attack_hash.motion_count = attack_coll.motion_count;
            attack_hash.stat_count = attack_coll.stat_count;
            attack_hash.pos_curr = attack_coll.pos_curr;
            attack_hash.pos_prev = attack_coll.pos_prev;
            attack_hash.attack_matrix = attack_coll.attack_matrix;

            for (std::uint32_t record_index = 0; record_index < ARRAY_COUNT(attack_coll.attack_records); record_index++) {
                const GMAttackRecord& attack_record = attack_coll.attack_records[record_index];
                HashAttackRecordState& record_hash = attack_hash.attack_records[record_index];

                record_hash.victim_object = encode_gobj_reference(attack_record.victim_gobj);
                record_hash.is_interact_hurt = attack_record.victim_flags.is_interact_hurt;
                record_hash.is_interact_shield = attack_record.victim_flags.is_interact_shield;
                record_hash.is_interact_reflect = attack_record.victim_flags.is_interact_reflect;
                record_hash.is_interact_absorb = attack_record.victim_flags.is_interact_absorb;
                record_hash.group_id = attack_record.victim_flags.group_id;
                record_hash.timer_rehit = attack_record.victim_flags.timer_rehit;
            }
        }

        for (std::uint32_t damage_index = 0; damage_index < ARRAY_COUNT(fighter.damage_colls); damage_index++) {
            const FTDamageColl& damage_coll = fighter.damage_colls[damage_index];
            HashFighterDamageCollState& damage_hash = fighter_hash.damage_colls[damage_index];

            damage_hash.hitstatus = damage_coll.hitstatus;
            damage_hash.joint_id = damage_coll.joint_id;
            damage_hash.placement = damage_coll.placement;
            damage_hash.is_grabbable = damage_coll.is_grabbable;
            damage_hash.offset = damage_coll.offset;
            damage_hash.size = damage_coll.size;
        }

        out_parts->fighters[object_index] = rollback_fnv1a(&fighter_hash, sizeof(fighter_hash), kRollbackHashOffset);
        hash = rollback_fnv1a(&out_parts->fighters[object_index], sizeof(out_parts->fighters[object_index]), hash);
    }

    for (std::uint32_t object_index = 0; object_index < snapshot.item_count; object_index++) {
        const ITStruct& item = snapshot.items[object_index];
        HashItemState item_hash{};

        item_hash.kind = item.kind;
        item_hash.type = item.type;
        item_hash.team = item.team;
        item_hash.player = item.player;
        item_hash.player_num = item.player_num;
        item_hash.percent_damage = item.percent_damage;
        item_hash.hitlag_tics = item.hitlag_tics;
        item_hash.lr = item.lr;
        item_hash.ga = item.ga;
        item_hash.lifetime = item.lifetime;
        item_hash.multi = item.multi;
        item_hash.event_id = item.event_id;
        item_hash.is_hold = item.is_hold;
        item_hash.is_damage_all = item.is_damage_all;
        item_hash.is_thrown = item.is_thrown;
        item_hash.damage_queue = item.damage_queue;
        item_hash.attack_state = item.attack_coll.attack_state;
        item_hash.attack_damage = item.attack_coll.damage;
        item_hash.attack_size = item.attack_coll.size;
        item_hash.attack_angle = item.attack_coll.angle;
        item_hash.damage_hitstatus = item.damage_coll.hitstatus;
        item_hash.vel_air = item.physics.vel_air;
        item_hash.vel_ground = item.physics.vel_ground;
        item_hash.linkbomb_scale_int = item.item_vars.linkbomb.scale_int;
        item_hash.linkbomb_scale_id = item.item_vars.linkbomb.scale_id;
        item_hash.linkbomb_drop_update_wait = item.item_vars.linkbomb.drop_update_wait;

        if (snapshot.item_gobj_states[object_index].obj_kind == nGCCommonAppendDObj &&
            snapshot.item_gobj_states[object_index].obj != nullptr) {
            DObj* item_dobj = DObjGetStruct(&snapshot.item_gobj_states[object_index]);
            item_hash.translate = item_dobj->translate.vec.f;
        }

        out_parts->items[object_index] = rollback_fnv1a(&item_hash, sizeof(item_hash), kRollbackHashOffset);
        hash = rollback_fnv1a(&out_parts->items[object_index], sizeof(out_parts->items[object_index]), hash);
    }

    for (std::uint32_t object_index = 0; object_index < snapshot.weapon_count; object_index++) {
        const WPStruct& weapon = snapshot.weapons[object_index];
        HashWeaponState weapon_hash{};

        weapon_hash.kind = weapon.kind;
        weapon_hash.team = weapon.team;
        weapon_hash.player = weapon.player;
        weapon_hash.player_num = weapon.player_num;
        weapon_hash.lr = weapon.lr;
        weapon_hash.ga = weapon.ga;
        weapon_hash.lifetime = weapon.lifetime;
        weapon_hash.group_id = weapon.group_id;
        weapon_hash.is_hitlag_victim = weapon.is_hitlag_victim;
        weapon_hash.is_hitlag_weapon = weapon.is_hitlag_weapon;
        weapon_hash.attack_state = weapon.attack_coll.attack_state;
        weapon_hash.attack_damage = weapon.attack_coll.damage;
        weapon_hash.attack_size = weapon.attack_coll.size;
        weapon_hash.attack_angle = weapon.attack_coll.angle;
        weapon_hash.vel_air = weapon.physics.vel_air;
        weapon_hash.vel_ground = weapon.physics.vel_ground;

        if (snapshot.weapon_gobj_states[object_index].obj_kind == nGCCommonAppendDObj &&
            snapshot.weapon_gobj_states[object_index].obj != nullptr) {
            DObj* weapon_dobj = DObjGetStruct(&snapshot.weapon_gobj_states[object_index]);
            weapon_hash.translate = weapon_dobj->translate.vec.f;
        }

        out_parts->weapons[object_index] = rollback_fnv1a(&weapon_hash, sizeof(weapon_hash), kRollbackHashOffset);
        hash = rollback_fnv1a(&out_parts->weapons[object_index], sizeof(out_parts->weapons[object_index]), hash);
    }

    out_parts->state = hash;
    return true;
}

bool rollback_hash_state(std::uint32_t frame, std::uint64_t* out_hash)
{
    if (out_hash == nullptr) {
        return false;
    }

    RollbackStateHashParts parts{};
    if (!rollback_hash_state_parts(frame, &parts)) {
        return false;
    }

    *out_hash = parts.state;
    return true;
}

bool rollback_trace_state(std::uint32_t frame, RollbackStateTrace* out_trace)
{
    if (out_trace == nullptr) {
        return false;
    }

    memset(out_trace, 0, sizeof(*out_trace));

    static RollbackSnapshot snapshot;
    memset(&snapshot, 0, sizeof(snapshot));
    if (!rollback_save_state(frame, &snapshot)) {
        return false;
    }

    out_trace->frame_number = snapshot.frame_number;
    out_trace->random_seed = snapshot.random_seed;
    out_trace->item_spawn_wait = snapshot.item_appear_actor.spawn_wait;
    out_trace->item_force_monster_kind = snapshot.item_force_monster_kind;
    out_trace->game_status = snapshot.battle_state.game_status;
    out_trace->time_remain = snapshot.battle_state.time_remain;
    out_trace->time_passed = snapshot.battle_state.time_passed;
    out_trace->fighter_count = snapshot.fighter_count;

    for (std::uint32_t object_index = 0; object_index < snapshot.fighter_count && object_index < kRollbackMaxFighters; object_index++) {
        const FTStruct& fighter = snapshot.fighters[object_index];
        RollbackFighterTrace& trace = out_trace->fighters[object_index];

        trace.fkind = fighter.fkind;
        trace.pkind = fighter.pkind;
        trace.player = fighter.player;
        trace.stock_count = fighter.stock_count;
        trace.status_id = fighter.status_id;
        trace.motion_id = fighter.motion_id;
        trace.status_total_tics = fighter.status_total_tics;
        trace.percent_damage = fighter.percent_damage;
        trace.hitlag_tics = fighter.hitlag_tics;
        trace.lr = fighter.lr;
        trace.ga = fighter.ga;
        trace.vel_air[0] = fighter.physics.vel_air.x;
        trace.vel_air[1] = fighter.physics.vel_air.y;
        trace.vel_air[2] = fighter.physics.vel_air.z;
        trace.vel_ground[0] = fighter.physics.vel_ground.x;
        trace.vel_ground[1] = fighter.physics.vel_ground.y;
        trace.vel_ground[2] = fighter.physics.vel_ground.z;
        trace.vel_damage_ground = fighter.physics.vel_damage_ground;
        trace.button_hold = fighter.input.pl.button_hold;
        trace.button_tap = fighter.input.pl.button_tap;
        trace.button_release = fighter.input.pl.button_release;
        trace.stick_x = fighter.input.pl.stick_range.x;
        trace.stick_y = fighter.input.pl.stick_range.y;
        trace.stick_prev_x = fighter.input.pl.stick_prev.x;
        trace.stick_prev_y = fighter.input.pl.stick_prev.y;

        if (fighter.coll_data.p_translate != nullptr) {
            trace.translate[0] = fighter.coll_data.p_translate->x;
            trace.translate[1] = fighter.coll_data.p_translate->y;
            trace.translate[2] = fighter.coll_data.p_translate->z;
        }
        if (object_index < snapshot.fighter_count && snapshot.fighter_gobjs[object_index] != nullptr) {
            GObj* fighter_gobj = snapshot.fighter_gobjs[object_index];
            trace.gobj_anim_frame = fighter_gobj->anim_frame;

            if (fighter_gobj->obj_kind == nGCCommonAppendDObj && fighter_gobj->obj != nullptr) {
                DObj* root_dobj = DObjGetStruct(fighter_gobj);
                trace.root_anim_wait = root_dobj->anim_wait;
                trace.root_anim_speed = root_dobj->anim_speed;
                trace.root_anim_frame = root_dobj->anim_frame;
            }
        }
    }

    return true;
}

bool rollback_trace_stage_hazards(RollbackStageHazardTrace* out_trace)
{
    if (out_trace == nullptr) {
        return false;
    }

    memset(out_trace, 0, sizeof(*out_trace));
    out_trace->pupupu_whispy_status = gGRCommonStruct.pupupu.whispy_status;
    out_trace->pupupu_whispy_wind_wait = gGRCommonStruct.pupupu.whispy_wind_wait;
    out_trace->pupupu_whispy_wind_duration = gGRCommonStruct.pupupu.whispy_wind_duration;
    out_trace->pupupu_lr_players = gGRCommonStruct.pupupu.lr_players;
    out_trace->pupupu_flowers_back_status = gGRCommonStruct.pupupu.flowers_back_status;
    out_trace->pupupu_flowers_back_wait = gGRCommonStruct.pupupu.flowers_back_wait;
    out_trace->pupupu_flowers_front_status = gGRCommonStruct.pupupu.flowers_front_status;
    out_trace->pupupu_flowers_front_wait = gGRCommonStruct.pupupu.flowers_front_wait;
    out_trace->pupupu_whispy_eyes_status = gGRCommonStruct.pupupu.whispy_eyes_status;
    out_trace->pupupu_whispy_mouth_status = gGRCommonStruct.pupupu.whispy_mouth_status;
    out_trace->pupupu_whispy_eyes_texture = gGRCommonStruct.pupupu.whispy_eyes_texture;
    out_trace->pupupu_whispy_mouth_texture = gGRCommonStruct.pupupu.whispy_mouth_texture;
    out_trace->random_seed = syUtilsRandSeed();
    return true;
}

std::size_t rollback_get_snapshot_size()
{
    return sizeof(RollbackSnapshot);
}


