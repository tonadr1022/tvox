#include "App.hpp"
#include "LaunchOptions.hpp"

#include "SDL3/SDL_init.h"
#include "core/Logger.hpp"

#include <iostream>

#define SDL_MAIN_USE_CALLBACKS
#include <SDL3/SDL_main.h>

namespace {

SDL_Window* g_window;

std::expected<std::vector<scene::Instance>, std::string> g_scene;
std::optional<App> g_app;

} // namespace

SDL_AppResult SDL_AppInit([[maybe_unused]] void** appstate, int argc, char** argv) {
  Logger::init();

#ifdef __APPLE__
  SDL_SetHint(SDL_HINT_MAC_SCROLL_MOMENTUM, "1");
#endif

  if (!SDL_Init(SDL_INIT_VIDEO)) {
    return SDL_APP_FAILURE;
  }

  SDL_WindowFlags window_flags{SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_MAXIMIZED |
                               SDL_WINDOW_RESIZABLE};

#ifdef __APPLE__
  window_flags |= SDL_WINDOW_METAL;
#endif

  g_window = SDL_CreateWindow("TVOX", 1280, 720, window_flags);
  if (!g_window) {
    return SDL_APP_FAILURE;
  }
  SDL_RaiseWindow(g_window);

  const auto options = parse_launch_options(argc, argv);
  if (!options) {
    std::cerr << options.error() << '\n';
    return SDL_APP_FAILURE;
  }

  g_scene = load_scene_for_launch(*options);
  if (!g_scene) {
    std::cerr << g_scene.error() << '\n';
    return SDL_APP_FAILURE;
  }

  const auto camera_position =
      options->model_path.empty() ? glm::vec3{0, 0.6f, 4} : glm::vec3{0, 2, 0};
  g_app.emplace(camera_position, options->frame_limit, g_window);
  if (const auto result = g_app->load_scene(*g_scene); !result) {
    std::cerr << result.error() << '\n';
    return SDL_APP_FAILURE;
  }
  return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppIterate([[maybe_unused]] void* appstate) {
  return g_app->process_frame();
}

SDL_AppResult SDL_AppEvent([[maybe_unused]] void* appstate, SDL_Event* event) {
  switch (event->type) {
  case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
  case SDL_EVENT_QUIT:
    return SDL_APP_SUCCESS;
  default:
    return g_app->process_event(*event);
  }
}

void SDL_AppQuit([[maybe_unused]] void* appstate, [[maybe_unused]] SDL_AppResult result) {
  SDL_DestroyWindow(g_window);
  g_app->shutdown();
}
