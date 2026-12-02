// Renders the test scenarios as PBM images, one per scenario, so the layout
// can be looked at:   dnt_ui_snapshots <dir>
#include <cstdio>
#include <string>

#include "dnt/ui.hpp"
#include "scenarios.hpp"

int main(int argc, char** argv) {
  const std::string dir = argc > 1 ? argv[1] : ".";
  for (const auto& sc : scenario::all()) {
    dnt::ui::Framebuffer fb;
    dnt::ui::render(sc.view, fb);
    const std::string path = dir + "/" + sc.name + ".pbm";
    std::FILE* f = std::fopen(path.c_str(), "w");
    if (f == nullptr) return 1;
    std::fprintf(f, "P1\n%d %d\n", dnt::ui::kWidth, dnt::ui::kHeight);
    for (int y = 0; y < dnt::ui::kHeight; ++y) {
      for (int x = 0; x < dnt::ui::kWidth; ++x) std::fputc(fb.get(x, y) ? '1' : '0', f);
      std::fputc('\n', f);
    }
    std::fclose(f);
    std::printf("%s\n", path.c_str());
  }
  return 0;
}
