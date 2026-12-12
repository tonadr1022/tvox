#pragma once

struct SDL_Window;

class Window {
public:
  void init();

  void shutdown();
  SDL_Window* get_window() {
    return window_;
  }

private:
  SDL_Window* window_{};
};
