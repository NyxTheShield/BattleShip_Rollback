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
};

} // namespace ssb64
