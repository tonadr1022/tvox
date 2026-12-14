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
#include "graphics/ShaderPackage.hpp"
#include "platform/Window.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <optional>

#ifdef TVOX_SOURCE_DIR
#include "SDL3/SDL_process.h"
#endif

App::App(const std::filesystem::path& shader_root) {
#ifdef __APPLE__
  SDL_SetHint(SDL_HINT_MAC_SCROLL_MOMENTUM, "1");
#endif

  FATAL_IF(!SDL_Init(SDL_INIT_VIDEO), "SDL_Init failed: {}", SDL_GetError());

  Logger::init();
  window_.init();

  imgui_ui_.init(window_.get_window());

  view_ = SDL_Metal_CreateView(window_.get_window());
  FATAL_IF(!view_, "Cannot create SDL Metal view: {}", SDL_GetError());
  const auto device_init_result = gpu::create_device(
      // TODO: 1 spot for swapchain format.
      {.window = SDL_Metal_GetLayer(view_), .swapchain_format = gpu::Format::bgra8_unorm});
  FATAL_IF(!device_init_result.device, "NoGraphicsAPI device creation failed ({})",
           static_cast<int>(device_init_result.error));
  device_ = device_init_result.device;

  renderer_ = make_scoped<gfx::Renderer>(gfx::Renderer::InitInfo{
      .window = window_.get_window(), .device = device_, .shader_root = shader_root});
}

std::expected<void, std::string> App::load_scene(std::span<const scene::Instance> instances) {
  return renderer_->load_scene(instances);
}

void App::run(glm::vec3 position, std::optional<uint64_t> max_frames) {
  bool shutdown_requested{};
  uint64_t rendered_frames{};

  float yaw = -90.f;
  float pitch = -8.f;
  bool mouse_look{};
  auto previous_frame = std::chrono::steady_clock::now();
  uint8_t mouse_look_button{};

#ifdef TVOX_SOURCE_DIR
  const auto shader_cache = gfx::shader_cache_directory();
  const auto cache_arg = shader_cache.string();
  const char* cook_args[] = {TVOX_SOURCE_DIR "/scripts/compile-shaders.sh", "--output",
                             cache_arg.c_str(), nullptr};
  scoped_ptr<SDL_Process, decltype(&SDL_DestroyProcess)> shader_cook{nullptr, SDL_DestroyProcess};
#endif

  while (!shutdown_requested && (!max_frames || rendered_frames < *max_frames)) {
    SDL_Event event{};
    while (SDL_PollEvent(&event)) {
      imgui_ui_.process_event(event);
      switch (event.type) {
      case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
      case SDL_EVENT_QUIT: {
        shutdown_requested = true;
        continue;
      }
#ifdef TVOX_SOURCE_DIR
      case SDL_EVENT_KEY_DOWN:
        if (event.key.scancode == SDL_SCANCODE_F5 && !event.key.repeat && !shader_cook) {
          shader_cook.reset(SDL_CreateProcess(cook_args, false));
          if (shader_cook) {
            LINFO("Cooking changed shaders");
          } else {
            LERROR("Cannot start the shader cooker: {}", SDL_GetError());
          }
        }
        break;
#endif
      case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (!imgui_ui_.wants_mouse() &&
            (event.button.button == SDL_BUTTON_RIGHT ||
             (event.button.button == SDL_BUTTON_LEFT && (SDL_GetModState() & SDL_KMOD_CTRL)))) {
          mouse_look = true;
          mouse_look_button = event.button.button;
          SDL_SetWindowRelativeMouseMode(window_.get_window(), true);
        }
        break;

      case SDL_EVENT_MOUSE_BUTTON_UP:
        if (mouse_look && event.button.button == mouse_look_button) {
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

#ifdef TVOX_SOURCE_DIR
    int cook_status{};
    if (shader_cook && SDL_WaitProcess(shader_cook.get(), false, &cook_status)) {
      shader_cook.reset();
      if (cook_status == 0) {
        renderer_->reload_graphics_pipelines(shader_cache / "active");
      } else {
        LERROR("Shader cook failed (status {}). Keeping the current shaders", cook_status);
      }
    }
#endif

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
    if (!imgui_ui_.wants_keyboard() && keys[SDL_SCANCODE_W]) {
      offset += forward;
    }
    if (!imgui_ui_.wants_keyboard() && keys[SDL_SCANCODE_S]) {
      offset -= forward;
    }
    if (!imgui_ui_.wants_keyboard() && keys[SDL_SCANCODE_A]) {
      offset -= right;
    }
    if (!imgui_ui_.wants_keyboard() && keys[SDL_SCANCODE_D]) {
      offset += right;
    }

    if (glm::length(offset) > 0.f) {
      position += glm::normalize(offset) * (5.f * delta_time);
    }

    if ((SDL_GetWindowFlags(window_.get_window()) & SDL_WINDOW_MINIMIZED) != 0) {
      SDL_Delay(10);
      continue;
    }

    ImGuiStyle& style = ImGui::GetStyle();
    const bool cmd_or_ctrl = ImGui::GetIO().KeySuper || ImGui::GetIO().KeyCtrl;

    if (cmd_or_ctrl && ImGui::IsKeyPressed(ImGuiKey_Equal)) {
      style.FontSizeBase = std::min(style.FontSizeBase + 2.0f, 48.0f);
    }
    if (cmd_or_ctrl && ImGui::IsKeyPressed(ImGuiKey_Minus)) {
      style.FontSizeBase = std::max(style.FontSizeBase - 2.0f, 10.0f);
    }
    if (cmd_or_ctrl && ImGui::IsKeyPressed(ImGuiKey_0)) {
      style.FontSizeBase = 16.0f;
    }

    imgui_ui_.begin_frame();
    Logger::get_imgui_sink().draw("Console");
    renderer_->on_imgui();
    imgui_ui_.end_frame();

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

  imgui_ui_.shutdown();

  gpu::destroy_device(device_);

  SDL_Metal_DestroyView(view_);

  window_.shutdown();

  SDL_Quit();
}
