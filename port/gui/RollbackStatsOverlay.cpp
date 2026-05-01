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
    const ImVec2 position(
        viewport->WorkPos.x + 12.0f,
        viewport->WorkPos.y + viewport->WorkSize.y - 12.0f);

    ImGui::SetNextWindowPos(position, ImGuiCond_Always, ImVec2(0.0f, 1.0f));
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
    }
    ImGui::End();
}

} // namespace ssb64
