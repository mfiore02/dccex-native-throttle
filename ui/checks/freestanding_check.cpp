// Compiled freestanding, with no exceptions or RTTI, and checked for
// allocation: proves the ui library can go on the Pico as it is.
#include "dnt/ui.hpp"

void dnt_ui_freestanding_check(const dnt::View& view, dnt::ui::Framebuffer& fb) { dnt::ui::render(view, fb); }
