#pragma once

#include <ship/window/gui/GuiWindow.h>

namespace ssb64 {

class NetplayHostWindow : public Ship::GuiWindow {
  public:
    NetplayHostWindow();
    ~NetplayHostWindow() override = default;
    void Draw() override;

  protected:
    void InitElement() override {}
    void DrawElement() override {}
    void UpdateElement() override {}

  private:
    int mCharacterIndex = 0;
    int mStocks = 4;
    int mPortIndex = 0;
    int mFrameDelay = 2;
    int mPingMs = 50;
    int mJitterMs = 5;
    int mLossPercent = 5;
};

class NetplayJoinWindow : public Ship::GuiWindow {
  public:
    NetplayJoinWindow();
    ~NetplayJoinWindow() override = default;
    void Draw() override;

  protected:
    void InitElement() override {}
    void DrawElement() override {}
    void UpdateElement() override {}

  private:
    char mIpAddress[64] = "127.0.0.1";
    int mPortIndex = 0;
    int mCharacterIndex = 0;
    int mFrameDelay = 2;
    int mPingMs = 50;
    int mJitterMs = 5;
    int mLossPercent = 5;
};

} // namespace ssb64
