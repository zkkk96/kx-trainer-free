#pragma once

namespace kx::Gui {

void applyStyle();
void loadFont(float size = 16.f);

/// Returns the height to reserve below a scrollable content region for the Unload footer.
float unloadFooterHeight();

/// Draws the bottom-right Unload button and returns true when clicked.
bool drawUnloadFooter();

} // namespace kx::Gui
