#include "RollbackStatsOverlay.h"

#include "../rollback_netplay.h"

#include <imgui.h>

namespace ssb64 {

RollbackStatsOverlay::RollbackStatsOverlay()
    : Ship::GuiWindow("", true, "Rollback Stats Overlay", ImVec2{-1, -1},
                      ImGuiWindowFlags_NoDecoration |
                          ImGuiWindowFlags_AlwaysAutoResize |
                          ImGuiWindowFlags_NoSavedSettings |
                          ImGuiWindowFlags_NoFocusOnAppearing |
                          ImGuiWindowFlags_NoNav |
                          ImGuiWindowFlags_NoInputs) {
}

void RollbackStatsOverlay::Draw() {
    if (!IsVisible() || !rollback_netplay_is_enabled()) {
        return;
    }

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const std::uint32_t battle_frame = rollback_netplay_get_battle_frame();
    const std::uint32_t host_frame = rollback_netplay_get_host_frame();
    const bool is_resim = rollback_netplay_is_resim_active() != 0;

    const ImVec2 frame_position(
        viewport->WorkPos.x + viewport->WorkSize.x - 12.0f,
        viewport->WorkPos.y + 12.0f);

    ImGui::SetNextWindowPos(frame_position, ImGuiCond_Always, ImVec2(1.0f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.45f);

    if (ImGui::Begin("Rollback Frame Overlay",
                     nullptr,
                     ImGuiWindowFlags_NoDecoration |
                         ImGuiWindowFlags_AlwaysAutoResize |
                         ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoFocusOnAppearing |
                         ImGuiWindowFlags_NoNav |
                         ImGuiWindowFlags_NoInputs)) {
        ImGui::Text("BF %u", battle_frame);
        ImGui::Text("HF %u", host_frame);
        if (is_resim) {
            ImGui::Text("RESIM %u->%u",
                        rollback_netplay_get_resim_start_frame(),
                        rollback_netplay_get_resim_target_frame());
        }
    }
    ImGui::End();

    const ImVec2 stats_position(
        viewport->WorkPos.x + 12.0f,
        viewport->WorkPos.y + viewport->WorkSize.y - 12.0f);

    ImGui::SetNextWindowPos(stats_position, ImGuiCond_Always, ImVec2(0.0f, 1.0f));
    ImGui::SetNextWindowBgAlpha(0.35f);

    const RollbackNetplayStats stats = rollback_netplay_get_stats();
    if (ImGui::Begin("Rollback Stats Overlay",
                     nullptr,
                     ImGuiWindowFlags_NoDecoration |
                         ImGuiWindowFlags_AlwaysAutoResize |
                         ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoFocusOnAppearing |
                         ImGuiWindowFlags_NoNav |
                         ImGuiWindowFlags_NoInputs)) {
        ImGui::Text("RB pass %u  fail %u  hash %u",
                    stats.resim_passes,
                    stats.resim_failures,
                    stats.hash_mismatches);
        ImGui::Text("STALL %u  streak %u  max %u",
                    stats.pace_stalls,
                    stats.pace_stall_streak,
                    stats.pace_stall_max_streak);
    }
    ImGui::End();
}

} // namespace ssb64
