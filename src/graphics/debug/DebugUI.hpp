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
  void end_frame();
  bool wants_mouse() const;
  bool wants_keyboard() const;

private:
  bool initialized_{};
  int selected_node_{-1};
};

} // namespace gfx
