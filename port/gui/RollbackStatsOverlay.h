#pragma once

#include <ship/window/gui/GuiWindow.h>

namespace ssb64 {

class RollbackStatsOverlay : public Ship::GuiWindow {
  public:
    RollbackStatsOverlay();
    ~RollbackStatsOverlay() override = default;
    void Draw() override;

  protected:
    void InitElement() override {}
    void DrawElement() override {}
    void UpdateElement() override {}
};

} // namespace ssb64
