#pragma once

#include "graphics/ModelLoad.hpp"

#include <SDL3/SDL.h>

namespace gfx {

class DebugUI {
public:
  DebugUI() = default;
  ~DebugUI();

  DebugUI(const DebugUI&) = delete;
  DebugUI& operator=(const DebugUI&) = delete;

  void init(SDL_Window* window);
  void shutdown();
  void process_event(const SDL_Event& event);
  void begin_frame();
  void draw_scene_hierarchy(Scene& scene);
  void end_frame();
  bool wants_mouse() const;
  bool wants_keyboard() const;

private:
  void draw_node_tree(Scene& scene, uint32_t node_idx);
  void draw_transform_inspector(Scene& scene);

  bool initialized_{};
  int selected_node_{-1};
};

} // namespace gfx
