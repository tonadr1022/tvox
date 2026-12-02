#include "App.hpp"

#include "core/Logger.hpp"
#include "core/Paths.hpp"
#include "graphics/Renderer.hpp"
#include "platform/Window.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>

App::App(bool mesh_shaders_enabled)
    : window_(create_window()), mesh_shaders_enabled_(mesh_shaders_enabled) {
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    LINFO("failed to initialize SDL: {}", SDL_GetError());
    std::exit(1);
  }

  window_.init();

  const std::filesystem::path project_root = core::resolve_project_root();
  FATAL_IF(project_root.empty(),
           "could not locate project root (resources/shaders); shaders will not cook");
  LINFO("project root: {}", project_root.string());

  auto resources_root = project_root / "resources";

  renderer_.init(gfx::Renderer::InitInfo{
      .window = window_.get_window(),
      .shader_root = resources_root / "shaders",
      .cache_root = resources_root / "shader_cache",
      .enable_mesh_shaders = mesh_shaders_enabled_,
  });
}

void App::run(std::optional<uint64_t> max_frames) {
  bool shutdown_requested{};
  uint64_t rendered_frames{};

  glm::vec3 position{0, 2, 0};
  float yaw = -90.f;
  float pitch = -8.f;
  bool mouse_look{};
  auto previous_frame = std::chrono::steady_clock::now();

  while (!shutdown_requested && (!max_frames || rendered_frames < *max_frames)) {
    SDL_Event event{};
    while (SDL_PollEvent(&event)) {
      renderer_.process_debug_ui_event(event);
      switch (event.type) {
      case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
      case SDL_EVENT_QUIT: {
        shutdown_requested = true;
        continue;
      }
      case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (event.button.button == SDL_BUTTON_RIGHT && !renderer_.debug_ui_wants_mouse()) {
          mouse_look = true;
          SDL_SetWindowRelativeMouseMode(window_.get_window(), true);
        }
        break;
      case SDL_EVENT_MOUSE_BUTTON_UP:
        if (event.button.button == SDL_BUTTON_RIGHT) {
          mouse_look = false;
          SDL_SetWindowRelativeMouseMode(window_.get_window(), false);
        }
        break;
      case SDL_EVENT_MOUSE_MOTION:
        if (mouse_look) {
          yaw += event.motion.xrel * 0.12f;
          pitch = std::clamp(pitch - event.motion.yrel * 0.12f, -89.f, 89.f);
        }
        break;
      default:
        continue;
      }
    }

    const bool* keys = SDL_GetKeyboardState(nullptr);
    const auto now = std::chrono::steady_clock::now();
    const float delta_time = std::chrono::duration<float>(now - previous_frame).count();
    previous_frame = now;
    const float yaw_radians = glm::radians(yaw);
    const float pitch_radians = glm::radians(pitch);
    const glm::vec3 forward{std::cos(yaw_radians) * std::cos(pitch_radians),
                            std::sin(pitch_radians),
                            std::sin(yaw_radians) * std::cos(pitch_radians)};
    const glm::vec3 right = glm::normalize(glm::cross(forward, glm::vec3{0, 1, 0}));
    glm::vec3 offset{};
    if (!renderer_.debug_ui_wants_keyboard() && keys[SDL_SCANCODE_W]) {
      offset += forward;
    }
    if (!renderer_.debug_ui_wants_keyboard() && keys[SDL_SCANCODE_S]) {
      offset -= forward;
    }
    if (!renderer_.debug_ui_wants_keyboard() && keys[SDL_SCANCODE_A]) {
      offset -= right;
    }
    if (!renderer_.debug_ui_wants_keyboard() && keys[SDL_SCANCODE_D]) {
      offset += right;
    }

    if (glm::length(offset) > 0.f) {
      position += glm::normalize(offset) * (5.f * delta_time);
    }

    renderer_.render({.position = position, .forward = forward});
    ++rendered_frames;
  }

  shutdown();
}

void App::shutdown() {
  renderer_.shutdown_debug_ui();
  window_.shutdown();
  SDL_Quit();
}
