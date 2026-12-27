#include "App.hpp"
#include "LaunchOptions.hpp"

#include "SDL3/SDL_init.h"
#include "core/Logger.hpp"

#include <iostream>

#define SDL_MAIN_USE_CALLBACKS
#include <SDL3/SDL_main.h>

namespace {

SDL_Window* g_window;

} // namespace

SDL_AppResult SDL_AppInit([[maybe_unused]] void** appstate, int argc, char** argv) {
  Logger::init();

  const auto options = parse_launch_options(argc, argv);
  if (!options) {
    std::cerr << options.error() << '\n';
    return SDL_APP_FAILURE;
  }

  std::optional<uint2> headless_extent;
  if (options->headless) {
    const auto ext = options->extent.value_or(LaunchOptions::Extent{});
    headless_extent = uint2{ext.width, ext.height};
  } else {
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
  }

  const auto camera_position =
      options->model_path.empty() ? float3{7.5f, 1.5f, -0.25f} : float3{0, 2, 0};
  App::init(App::InitInfo{
      .position = camera_position,
      .max_frames = options->frame_limit,
      .hiz_max_extent = options->hiz_max_extent,
      .occlusion_culling = options->occlusion_culling,
      .benchmark = options->benchmark,
      .headless_extent = headless_extent,
      .capture_color_path = options->capture_color_path,
      .capture_depth_path = options->capture_depth_path,
      .window = g_window,
  });
  const auto scene_path = options->scene_path.empty()
                              ? std::filesystem::path{"resources/test/scene.yaml"}
                              : options->project_path / options->scene_path;
  if (const auto result = App::get().load_scene(scene_path); !result) {
    std::cerr << result.error() << '\n';
    return SDL_APP_FAILURE;
  }
  return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppIterate([[maybe_unused]] void* appstate) {
  return App::get().process_frame();
}

SDL_AppResult SDL_AppEvent([[maybe_unused]] void* appstate, SDL_Event* event) {
  switch (event->type) {
  case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
  case SDL_EVENT_QUIT:
    return SDL_APP_SUCCESS;
  default:
    return App::get().process_event(*event);
  }
}

void SDL_AppQuit([[maybe_unused]] void* appstate, [[maybe_unused]] SDL_AppResult result) {
  if (g_window) {
    SDL_DestroyWindow(g_window);
    g_window = nullptr;
  }
  App::shutdown();
}
