#include "App.hpp"

#include "SDL3/SDL_error.h"
#include "SDL3/SDL_events.h"
#include "SDL3/SDL_init.h"
#include "SDL3/SDL_keyboard.h"
#include "SDL3/SDL_mouse.h"
#include "SDL3/SDL_scancode.h"
#include "SDL3/SDL_timer.h"
#include "core/Logger.hpp"

#include "glm/ext/vector_float3.hpp"
#include "graphics/Renderer.hpp"
#include "platform/Window.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <optional>

App::App(const std::filesystem::path& model_path) {
  use_default_cube_ = model_path.empty();
  FATAL_IF(!SDL_Init(SDL_INIT_VIDEO), "SDL_Init failed: {}", SDL_GetError());

  window_.init();

  view_ = SDL_Metal_CreateView(window_.get_window());
  FATAL_IF(!view_, "Cannot create SDL Metal view: {}", SDL_GetError());
  const auto device_init_result = gpu::create_device(
      // TODO: 1 spot for swapchain format.
      {.window = SDL_Metal_GetLayer(view_), .swapchain_format = gpu::Format::bgra8_unorm});
  FATAL_IF(!device_init_result.device, "NoGraphicsAPI device creation failed ({})",
           static_cast<int>(device_init_result.error));
  device_ = device_init_result.device;

  renderer_ = make_scoped<gfx::Renderer>(
      gfx::Renderer::InitInfo{.window = window_.get_window(), .device = device_});

  renderer_->load_model(model_path);
}

void App::run(std::optional<uint64_t> max_frames) {
  bool shutdown_requested{};
  uint64_t rendered_frames{};

  glm::vec3 position = use_default_cube_ ? glm::vec3{0, 0.6f, 4} : glm::vec3{0, 2, 0};
  float yaw = -90.f;
  float pitch = -8.f;
  bool mouse_look{};
  auto previous_frame = std::chrono::steady_clock::now();

  while (!shutdown_requested && (!max_frames || rendered_frames < *max_frames)) {
    SDL_Event event{};
    while (SDL_PollEvent(&event)) {
      renderer_->process_imgui_event(event);
      switch (event.type) {
      case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
      case SDL_EVENT_QUIT: {
        shutdown_requested = true;
        continue;
      }
      case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (event.button.button == SDL_BUTTON_RIGHT && !renderer_->imgui_wants_mouse()) {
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
    if (!renderer_->imgui_wants_keyboard() && keys[SDL_SCANCODE_W]) {
      offset += forward;
    }
    if (!renderer_->imgui_wants_keyboard() && keys[SDL_SCANCODE_S]) {
      offset -= forward;
    }
    if (!renderer_->imgui_wants_keyboard() && keys[SDL_SCANCODE_A]) {
      offset -= right;
    }
    if (!renderer_->imgui_wants_keyboard() && keys[SDL_SCANCODE_D]) {
      offset += right;
    }

    if (glm::length(offset) > 0.f) {
      position += glm::normalize(offset) * (5.f * delta_time);
    }

    if (renderer_->render_frame({.position = position, .forward = forward})) {
      ++rendered_frames;
    } else {
      SDL_Delay(10);
    }
  }

  LINFO("Presented {} frames", rendered_frames);
}

App::~App() {
  renderer_.reset();

  gpu::destroy_device(device_);

  SDL_Metal_DestroyView(view_);

  window_.shutdown();

  SDL_Quit();
}
