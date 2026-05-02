#include "NetplayWindow.h"

#include "../netplay_session.h"
#include "../rollback_netplay.h"

#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <iterator>

namespace ssb64 {
namespace {

constexpr const char* kCharacterNames[] = {
    "Mario",
    "Fox",
    "Donkey Kong",
    "Samus",
    "Luigi",
    "Link",
    "Yoshi",
    "Captain Falcon",
    "Kirby",
    "Pikachu",
    "Jigglypuff",
    "Ness",
};

constexpr std::uint32_t kPortChoices[] = {7777, 7778, 7779, 7780};

void PollNetplayStart()
{
    NetplayStartInfo start{};
    if (!NetplayConsumeStart(&start)) {
        return;
    }

    if (!rollback_netplay_start_synced_match(start.p1_character,
                                             start.p2_character,
                                             start.stocks,
                                             start.frame_delay,
                                             start.local_player_index)) {
        NetplayStopSession();
    }
}

void DrawCharacterCombo(const char* label, int* character_index)
{
    *character_index = std::clamp(*character_index, 0, static_cast<int>(std::size(kCharacterNames)) - 1);
    ImGui::Combo(label, character_index, kCharacterNames, static_cast<int>(std::size(kCharacterNames)));
}

void DrawDelaySlider(int* frame_delay)
{
    *frame_delay = std::clamp(*frame_delay, 0, 30);
    ImGui::SliderInt("Frame delay", frame_delay, 0, 30);
}

void DrawStatus()
{
    ImGui::Separator();
    ImGui::Text("Status: %s", NetplayGetStatus());
    ImGui::Text("Port: %u", NetplayGetBoundPort());
    if (ImGui::Button("Cancel")) {
        NetplayStopSession();
    }
}

} // namespace

NetplayHostWindow::NetplayHostWindow()
    : Ship::GuiWindow("", false, "Netplay Host", ImVec2{420, 260}) {
}

void NetplayHostWindow::Draw()
{
    PollNetplayStart();
    if (!IsVisible()) {
        return;
    }

    static int character_index = 0;
    static int stocks = 4;
    static int frame_delay = 2;

    if (ImGui::Begin("Netplay Host")) {
        ImGui::TextWrapped("Host a rollback netplay room. You will be Player 1.");
        DrawCharacterCombo("Character", &character_index);
        stocks = std::clamp(stocks, 1, 99);
        ImGui::InputInt("Stocks", &stocks);
        DrawDelaySlider(&frame_delay);

        if (ImGui::Button("Start hosting")) {
            NetplayStartHost(static_cast<std::uint32_t>(character_index + 1),
                             static_cast<std::uint32_t>(stocks),
                             static_cast<std::uint32_t>(frame_delay));
        }

        DrawStatus();
    }
    ImGui::End();
}

NetplayJoinWindow::NetplayJoinWindow()
    : Ship::GuiWindow("", false, "Netplay Join", ImVec2{460, 300}) {
}

void NetplayJoinWindow::Draw()
{
    PollNetplayStart();
    if (!IsVisible()) {
        return;
    }

    static char ip_address[64] = "127.0.0.1";
    static int port_index = 0;
    static int character_index = 0;
    static int frame_delay = 2;
    static bool jitter_50ms = false;

    if (ImGui::Begin("Netplay Join")) {
        ImGui::TextWrapped("Join a rollback netplay room. You will be Player 2.");
        ImGui::InputText("IP", ip_address, sizeof(ip_address));
        port_index = std::clamp(port_index, 0, static_cast<int>(std::size(kPortChoices)) - 1);
        const char* port_preview = nullptr;
        char port_labels[std::size(kPortChoices)][16]{};
        const char* port_label_ptrs[std::size(kPortChoices)]{};
        for (std::size_t index = 0; index < std::size(kPortChoices); index++) {
            std::snprintf(port_labels[index], sizeof(port_labels[index]), "%u", kPortChoices[index]);
            port_label_ptrs[index] = port_labels[index];
        }
        port_preview = port_label_ptrs[port_index];
        if (ImGui::BeginCombo("Port", port_preview)) {
            for (int index = 0; index < static_cast<int>(std::size(kPortChoices)); index++) {
                const bool selected = index == port_index;
                if (ImGui::Selectable(port_label_ptrs[index], selected)) {
                    port_index = index;
                }
                if (selected) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        DrawCharacterCombo("Character", &character_index);
        DrawDelaySlider(&frame_delay);
        ImGui::Checkbox("50 ms jitter", &jitter_50ms);

        if (ImGui::Button("Connect")) {
            NetplayStartJoin(ip_address,
                             kPortChoices[port_index],
                             static_cast<std::uint32_t>(character_index + 1),
                             static_cast<std::uint32_t>(frame_delay),
                             jitter_50ms ? 50u : 0u);
        }

        DrawStatus();
    }
    ImGui::End();
}

} // namespace ssb64
