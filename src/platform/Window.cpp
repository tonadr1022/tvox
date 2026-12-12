#include "Window.hpp"

#include "core/Logger.hpp"

#include <SDL3/SDL.h>

void Window::init() {
  SDL_WindowFlags window_flags{SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_RESIZABLE};

#ifdef __APPLE__
  window_flags |= SDL_WINDOW_METAL;
#endif

  window_ = SDL_CreateWindow("TVOX", 800, 800, window_flags);
  FATAL_IF(!window_, "SDL_CreateWindow failed: {}", SDL_GetError());
}

void Window::shutdown() {
  SDL_DestroyWindow(window_);
}
