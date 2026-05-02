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
    char mLastTraversalCode[64] = "";
    bool mCopyTraversalCodePending = false;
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
    char mTraversalCode[64] = "";
    int mConnectionMode = 0;
    int mPortIndex = 0;
    int mCharacterIndex = 0;
    int mFrameDelay = 2;
};

} // namespace ssb64
