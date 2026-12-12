#include "MetalHud.hpp"

#import <QuartzCore/CAMetalLayer.h>
#include <cstdlib>
#include <imgui.h>
#include <string_view>

namespace gfx {
void draw_metal_hud_toggle(SDL_MetalView view) {
  // Metal loads the HUD runtime at launch. The layer controls visibility after that.
  static const bool HUD_ENABLED = [] {
    const char* value = std::getenv("MTL_HUD_ENABLED");
    return value && std::string_view(value) == "1";
  }();
  if (!HUD_ENABLED) {
    return;
  }

  @autoreleasepool {
    CAMetalLayer* layer = (__bridge CAMetalLayer*)SDL_Metal_GetLayer(view);
    NSDictionary* properties = layer.developerHUDProperties;
    bool visible = ![properties[@"mode"] isEqualToString:@"disabled"];
    if (ImGui::Checkbox("Metal HUD", &visible)) {
      NSMutableDictionary* updated = [NSMutableDictionary dictionaryWithDictionary:properties];
      updated[@"mode"] = visible ? @"default" : @"disabled";
      layer.developerHUDProperties = updated;
    }
  }
}
} // namespace gfx
