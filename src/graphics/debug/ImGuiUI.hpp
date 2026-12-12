#pragma once

#include <SDL3/SDL.h>

namespace gfx {

class ImGuiUI {
public:
  ImGuiUI() = default;
  ~ImGuiUI();

  ImGuiUI(const ImGuiUI&) = delete;
  ImGuiUI& operator=(const ImGuiUI&) = delete;

  void init(SDL_Window* window);
  void shutdown();
  void process_event(const SDL_Event& event) const;
  void begin_frame() const;
  void end_frame() const;
  bool wants_mouse() const;
  bool wants_keyboard() const;

private:
  bool initialized_{};
};

} // namespace gfx
