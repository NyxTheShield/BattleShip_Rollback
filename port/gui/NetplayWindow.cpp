#include "NetplayWindow.h"

#include "../netplay_session.h"
#include "../rollback_netplay.h"

#include <imgui.h>
#include <SDL2/SDL.h>
#include <ship/Context.h>
#include <ship/config/ConsoleVariable.h>
#include <ship/window/Window.h>
#include <ship/window/gui/Gui.h>

#include <algorithm>
#include <cstring>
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
constexpr const char* kHostWindowOpenCvar = "gOpenWindows.NetplayHost";
constexpr const char* kJoinWindowOpenCvar = "gOpenWindows.NetplayJoin";
constexpr const char* kConnectionModes[] = {"Direct", "Traversal code"};

std::shared_ptr<Ship::ConsoleVariable> Cvars()
{
    return Ship::Context::GetInstance()->GetConsoleVariables();
}

void RequestConfigSave()
{
    Ship::Context::GetInstance()->GetWindow()->GetGui()->SaveConsoleVariablesNextFrame();
}

int LoadInt(const char* key, int default_value)
{
    return Cvars()->GetInteger(key, default_value);
}

void SaveInt(const char* key, int value)
{
    if (Cvars()->GetInteger(key, value) != value) {
        Cvars()->SetInteger(key, value);
        RequestConfigSave();
    }
}

void SaveString(const char* key, const char* value)
{
    if (std::strcmp(Cvars()->GetString(key, ""), value) != 0) {
        Cvars()->SetString(key, value);
        RequestConfigSave();
    }
}

int PortIndexFromPort(std::uint32_t port)
{
    for (std::size_t index = 0; index < std::size(kPortChoices); index++) {
        if (kPortChoices[index] == port) {
            return static_cast<int>(index);
        }
    }
    return 0;
}

bool DrawCharacterCombo(const char* label, int* character_index)
{
    *character_index = std::clamp(*character_index, 0, static_cast<int>(std::size(kCharacterNames)) - 1);
    return ImGui::Combo(label, character_index, kCharacterNames, static_cast<int>(std::size(kCharacterNames)));
}

bool DrawDelaySlider(int* frame_delay)
{
    *frame_delay = std::clamp(*frame_delay, 0, 30);
    return ImGui::SliderInt("Frame delay", frame_delay, 0, 30);
}

void DrawStatus()
{
    ImGui::Separator();
    ImGui::Text("Status: %s", NetplayGetStatus());
    ImGui::Text("Port: %u", NetplayGetBoundPort());
    std::uint32_t ping_ms = 0;
    if (NetplayGetLastPingMs(&ping_ms)) {
        ImGui::Text("Ping: %u ms", ping_ms);
    } else {
        ImGui::TextUnformatted("Ping: --");
    }
    if (ImGui::Button("Cancel")) {
        NetplayStopSession();
    }
}

} // namespace

NetplayHostWindow::NetplayHostWindow()
    : Ship::GuiWindow(kHostWindowOpenCvar, false, "Netplay Host", ImVec2{460, 360}) {
    mCharacterIndex = LoadInt("gNetplay.Host.Character", 0);
    mStocks = LoadInt("gNetplay.Host.Stocks", 4);
    mPortIndex = PortIndexFromPort(static_cast<std::uint32_t>(LoadInt("gNetplay.Host.Port", kPortChoices[0])));
    mFrameDelay = LoadInt("gNetplay.Host.FrameDelay", 2);
}

void NetplayHostWindow::Draw()
{
    if (!IsVisible()) {
        return;
    }

    ImGui::SetNextWindowSize(ImVec2{460, 360}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Netplay Host", &mIsVisible)) {
        ImGui::TextWrapped("Host a rollback netplay room. You will be Player 1.");
        if (DrawCharacterCombo("Character", &mCharacterIndex)) {
            SaveInt("gNetplay.Host.Character", mCharacterIndex);
        }
        mStocks = std::clamp(mStocks, 1, 99);
        if (ImGui::InputInt("Stocks", &mStocks)) {
            mStocks = std::clamp(mStocks, 1, 99);
            SaveInt("gNetplay.Host.Stocks", mStocks);
        }
        mPortIndex = std::clamp(mPortIndex, 0, static_cast<int>(std::size(kPortChoices)) - 1);
        char port_labels[std::size(kPortChoices)][16]{};
        const char* port_label_ptrs[std::size(kPortChoices)]{};
        for (std::size_t index = 0; index < std::size(kPortChoices); index++) {
            std::snprintf(port_labels[index], sizeof(port_labels[index]), "%u", kPortChoices[index]);
            port_label_ptrs[index] = port_labels[index];
        }
        if (ImGui::BeginCombo("Port", port_label_ptrs[mPortIndex])) {
            for (int index = 0; index < static_cast<int>(std::size(kPortChoices)); index++) {
                const bool selected = index == mPortIndex;
                if (ImGui::Selectable(port_label_ptrs[index], selected)) {
                    mPortIndex = index;
                    SaveInt("gNetplay.Host.Port", static_cast<int>(kPortChoices[mPortIndex]));
                }
                if (selected) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        if (DrawDelaySlider(&mFrameDelay)) {
            SaveInt("gNetplay.Host.FrameDelay", mFrameDelay);
        }

        if (ImGui::Button("Start hosting")) {
            mCopyTraversalCodePending = true;
            mLastTraversalCode[0] = '\0';
            NetplayStartHostTraversal(static_cast<std::uint32_t>(mCharacterIndex + 1),
                                      static_cast<std::uint32_t>(mStocks),
                                      kPortChoices[mPortIndex],
                                      static_cast<std::uint32_t>(mFrameDelay));
        }

        const char* traversalCode = NetplayGetTraversalCode();
        if (traversalCode != nullptr && traversalCode[0] != '\0') {
            if (std::strcmp(mLastTraversalCode, traversalCode) != 0) {
                std::snprintf(mLastTraversalCode, sizeof(mLastTraversalCode), "%s", traversalCode);
                if (mCopyTraversalCodePending) {
                    SDL_SetClipboardText(mLastTraversalCode);
                    mCopyTraversalCodePending = false;
                }
            }
            ImGui::TextUnformatted("Connect code");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(180.0f);
            ImGui::InputText("##TraversalCode", mLastTraversalCode, sizeof(mLastTraversalCode), ImGuiInputTextFlags_ReadOnly);
        }

        DrawStatus();
    }
    ImGui::End();
    SyncVisibilityConsoleVariable();
}

NetplayJoinWindow::NetplayJoinWindow()
    : Ship::GuiWindow(kJoinWindowOpenCvar, false, "Netplay Join", ImVec2{480, 420}) {
    std::snprintf(mIpAddress, sizeof(mIpAddress), "%s", Cvars()->GetString("gNetplay.Join.IpAddress", "127.0.0.1"));
    std::snprintf(mTraversalCode, sizeof(mTraversalCode), "%s", Cvars()->GetString("gNetplay.Join.TraversalCode", ""));
    mConnectionMode = LoadInt("gNetplay.Join.ConnectionMode", 0);
    mPortIndex = PortIndexFromPort(static_cast<std::uint32_t>(LoadInt("gNetplay.Join.Port", kPortChoices[0])));
    mCharacterIndex = LoadInt("gNetplay.Join.Character", 0);
    mFrameDelay = LoadInt("gNetplay.Join.FrameDelay", 2);
}

void NetplayJoinWindow::Draw()
{
    if (!IsVisible()) {
        return;
    }

    ImGui::SetNextWindowSize(ImVec2{480, 420}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Netplay Join", &mIsVisible)) {
        ImGui::TextWrapped("Join a rollback netplay room. You will be Player 2.");
        mConnectionMode = std::clamp(mConnectionMode, 0, static_cast<int>(std::size(kConnectionModes)) - 1);
        if (ImGui::Combo("Connection", &mConnectionMode, kConnectionModes, static_cast<int>(std::size(kConnectionModes)))) {
            SaveInt("gNetplay.Join.ConnectionMode", mConnectionMode);
        }
        if (mConnectionMode == 0 && ImGui::InputText("IP", mIpAddress, sizeof(mIpAddress))) {
            SaveString("gNetplay.Join.IpAddress", mIpAddress);
        }
        if (mConnectionMode == 1 && ImGui::InputText("Code", mTraversalCode, sizeof(mTraversalCode))) {
            SaveString("gNetplay.Join.TraversalCode", mTraversalCode);
        }
        mPortIndex = std::clamp(mPortIndex, 0, static_cast<int>(std::size(kPortChoices)) - 1);
        const char* port_preview = nullptr;
        char port_labels[std::size(kPortChoices)][16]{};
        const char* port_label_ptrs[std::size(kPortChoices)]{};
        for (std::size_t index = 0; index < std::size(kPortChoices); index++) {
            std::snprintf(port_labels[index], sizeof(port_labels[index]), "%u", kPortChoices[index]);
            port_label_ptrs[index] = port_labels[index];
        }
        port_preview = port_label_ptrs[mPortIndex];
        if (ImGui::BeginCombo("Port", port_preview)) {
            for (int index = 0; index < static_cast<int>(std::size(kPortChoices)); index++) {
                const bool selected = index == mPortIndex;
                if (ImGui::Selectable(port_label_ptrs[index], selected)) {
                    mPortIndex = index;
                    SaveInt("gNetplay.Join.Port", static_cast<int>(kPortChoices[mPortIndex]));
                }
                if (selected) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        if (DrawCharacterCombo("Character", &mCharacterIndex)) {
            SaveInt("gNetplay.Join.Character", mCharacterIndex);
        }
        if (DrawDelaySlider(&mFrameDelay)) {
            SaveInt("gNetplay.Join.FrameDelay", mFrameDelay);
        }

        if (ImGui::Button("Connect")) {
            if (mConnectionMode == 1) {
                NetplayStartJoinTraversal(mTraversalCode,
                                          kPortChoices[mPortIndex],
                                          static_cast<std::uint32_t>(mCharacterIndex + 1),
                                          static_cast<std::uint32_t>(mFrameDelay));
            } else {
                NetplayStartJoin(mIpAddress,
                                 kPortChoices[mPortIndex],
                                 static_cast<std::uint32_t>(mCharacterIndex + 1),
                                 static_cast<std::uint32_t>(mFrameDelay));
            }
        }

        DrawStatus();
    }
    ImGui::End();
    SyncVisibilityConsoleVariable();
}

} // namespace ssb64
