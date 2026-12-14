#include "Window.hpp"

#include "SDL3/SDL_error.h"
#include "SDL3/SDL_video.h"
#include "core/Assert.hpp"

void Window::init() {
  SDL_WindowFlags window_flags{SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_MAXIMIZED |
                               SDL_WINDOW_RESIZABLE};

#ifdef __APPLE__
  window_flags |= SDL_WINDOW_METAL;
#endif

  window_ = SDL_CreateWindow("TVOX", 1280, 720, window_flags);
  FATAL_IF(!window_, "SDL_CreateWindow failed: {}", SDL_GetError());
  SDL_RaiseWindow(window_);
}

void Window::shutdown() {
  SDL_DestroyWindow(window_);
}
