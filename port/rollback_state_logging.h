#pragma once

class RollbackStateLogger {
public:
#ifndef NDEBUG
    template <typename... Args>
    static void CrashLog(const char* fmt, Args... args)
    {
        rollback_crash_log_external(fmt, args...);
    }

    template <typename... Args>
    static void PortLog(const char* fmt, Args... args)
    {
        port_log(fmt, args...);
    }

    template <std::size_t MaxObjects>
    static void WeaponSnapshot(const char* label, std::uint32_t frame, GObj* const (&gobjs)[MaxObjects], std::uint32_t object_count)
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

    static void WeaponActiveChain(const char* label, std::uint32_t frame)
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

    template <std::size_t MaxObjects>
    static void ObjectListMismatch(const char* label, std::int32_t link_id, GObj* const (&gobjs)[MaxObjects], std::uint32_t object_count)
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
#else
    template <typename... Args>
    static void CrashLog(const char*, Args...) {}

    template <typename... Args>
    static void PortLog(const char*, Args...) {}

    template <std::size_t MaxObjects>
    static void WeaponSnapshot(const char*, std::uint32_t, GObj* const (&)[MaxObjects], std::uint32_t) {}

    static void WeaponActiveChain(const char*, std::uint32_t) {}

    template <std::size_t MaxObjects>
    static void ObjectListMismatch(const char*, std::int32_t, GObj* const (&)[MaxObjects], std::uint32_t) {}
#endif

};

