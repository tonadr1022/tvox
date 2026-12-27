#include "App.hpp"

#include "NoGraphicsAPI/NoGraphicsAPI.hpp"
#include "NoGraphicsAPIUtility/math.hpp"
#include "SDL3/SDL_error.h"
#include "SDL3/SDL_events.h"
#include "SDL3/SDL_keyboard.h"
#include "SDL3/SDL_mouse.h"
#include "SDL3/SDL_scancode.h"
#include "SDL3/SDL_timer.h"
#include "core/Logger.hpp"

#include "graphics/Renderer.hpp"
#include "scene/Scene.hpp"
#include "systems/Systems.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <fstream>
#include <numbers>
#include <optional>

namespace {

bool capture_scene(gfx::Renderer& renderer, gfx::Renderer::SceneAttachment attachment,
                   const std::filesystem::path& path) {
  auto image = renderer.readback_scene(attachment);
  if (!image) {
    LERROR("{}", image.error());
    return false;
  }

  // Portable float maps store rows bottom-up. Color files omit the alpha channel.
  const uint32 output_channels = image->channels == 4 ? 3 : 1;
  std::ofstream output(path, std::ios::binary);
  output << (output_channels == 3 ? "PF\n" : "Pf\n") << image->extent.x << ' ' << image->extent.y
         << '\n'
         << (std::endian::native == std::endian::little ? "-1.0\n" : "1.0\n");
  for (uint32 y = image->extent.y; y > 0; --y) {
    const auto* row = image->pixels.data() + size_t{y - 1} * image->extent.x * image->channels;
    for (uint32 x = 0; x < image->extent.x; ++x) {
      output.write(reinterpret_cast<const char*>(row + x * image->channels),
                   output_channels * sizeof(float));
    }
  }
  output.close();
  if (!output) {
    LERROR("Cannot write scene attachment to {}", path.string());
  }
  return static_cast<bool>(output);
}

} // namespace

scoped_ptr<App> App::instance;

// TODO: camera position is for sponza. make this config/persist
App::App(const InitInfo& info)
    : window_(info.window), benchmark_(info.benchmark), position_(info.position),
      max_frames_(info.max_frames), capture_color_path_(info.capture_color_path),
      capture_depth_path_(info.capture_depth_path) {

  asset_mgr_ = make_scoped<AssetManager>(
      AssetManager::InitInfo{.asset_dir = std::filesystem::current_path() / "resources/test"});
  scene_mgr_ = make_scoped<scene::SceneManager>();

  if (window_) {
    imgui_ui_.init(window_);

    view_ = SDL_Metal_CreateView(window_);
    FATAL_IF(!view_, "Cannot create SDL Metal view: {}", SDL_GetError());
    const auto device_init_result = gpu::create_device(
        // TODO: 1 spot for swapchain format.
        {.window = SDL_Metal_GetLayer(view_), .swapchain_format = gpu::Format::bgra8_unorm});
    FATAL_IF(!device_init_result.device, "NoGraphicsAPI device creation failed ({})",
             static_cast<int>(device_init_result.error));
    device_ = device_init_result.device;
  } else {
    const auto device_init_result = gpu::create_device({});
    FATAL_IF(!device_init_result.device, "NoGraphicsAPI headless device creation failed ({})",
             static_cast<int>(device_init_result.error));
    device_ = device_init_result.device;
  }
  const std::optional<gpu::uint32x2> renderer_headless_extent =
      info.headless_extent ? std::optional<gpu::uint32x2>{gpu::uint32x2{
                                 .x = info.headless_extent->x, .y = info.headless_extent->y}}
                           : std::nullopt;
  renderer_ = make_scoped<gfx::Renderer>(device_, gfx::Renderer::Options{
                                                      .hiz_max_extent = info.hiz_max_extent,
                                                      .occlusion_culling = info.occlusion_culling,
                                                      .benchmark = info.benchmark,
                                                      .headless_extent = renderer_headless_extent,
                                                  });
}

void App::init(const InitInfo& info) {
  ASSERT(!instance, "App instance already initialized");
  instance = make_scoped<App>(info);
}

void App::shutdown() {
  ASSERT(instance, "App instance not initialized");
  instance.reset();
}

std::expected<void, std::string> App::load_scene(const std::filesystem::path& path) {
  const auto* scene = scene_mgr_->load_scene(path);
  if (!scene) {
    return std::unexpected{"Cannot load scene " + path.string()};
  }
  if (scene->camera) {
    position_ = scene->camera->position;
    const auto direction = scene->camera->target - position_;
    if (!(math::length(direction) > 0.f)) {
      return std::unexpected{"Scene camera position and target must differ"};
    }
    const auto forward = math::normalize(direction);
    constexpr float degrees = 180.f / std::numbers::pi_v<float>;
    yaw_ = degrees * std::atan2(forward.z, forward.x);
    pitch_ = std::clamp(degrees * std::asin(std::clamp(forward.y, -1.f, 1.f)), -89.f, 89.f);
  }
  return {};
}

SDL_AppResult App::process_event(SDL_Event& event) {
  if (!window_ || benchmark_) {
    return SDL_APP_CONTINUE;
  }
  imgui_ui_.process_event(event);
  switch (event.type) {
  case SDL_EVENT_MOUSE_BUTTON_DOWN:
    if (!imgui_ui_.wants_mouse() &&
        (event.button.button == SDL_BUTTON_RIGHT ||
         (event.button.button == SDL_BUTTON_LEFT && (SDL_GetModState() & SDL_KMOD_CTRL)))) {
      if (SDL_SetWindowRelativeMouseMode(window_, true)) {
        mouse_look_ = true;
        mouse_look_button_ = event.button.button;
      }
    }
    break;

  case SDL_EVENT_MOUSE_BUTTON_UP:
    if (mouse_look_ && event.button.button == mouse_look_button_) {
      mouse_look_ = false;
      SDL_SetWindowRelativeMouseMode(window_, false);
    }
    break;
  case SDL_EVENT_MOUSE_MOTION:
    if (mouse_look_) {
      yaw_ += event.motion.xrel * 0.12f;
      pitch_ = std::clamp(pitch_ - event.motion.yrel * 0.12f, -89.f, 89.f);
    }
    break;
  default:
    break;
  }
  return SDL_APP_CONTINUE;
}

SDL_AppResult App::process_frame() {
  const auto now = std::chrono::steady_clock::now();
  const float delta_time = std::chrono::duration<float>(now - previous_frame_).count();
  previous_frame_ = now;

  if (window_ && (SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED) != 0) {
    SDL_Delay(10);
    return SDL_APP_CONTINUE;
  }

  sync_render_instances(scene_mgr_->active_scene()->registry(), *renderer_);
  if (window_) {
    imgui_ui_.begin_frame();
  }

  auto radians = [](float degrees) { return degrees * std::numbers::pi_v<float> / 180.f; };
  const float yaw_radians = radians(yaw_);
  const float pitch_radians = radians(pitch_);
  const float3 forward{std::cos(yaw_radians) * std::cos(pitch_radians), std::sin(pitch_radians),
                       std::sin(yaw_radians) * std::cos(pitch_radians)};
  const float3 right = math::normalize(math::cross(forward, float3{0, 1, 0}));
  float3 offset{};
  if (window_ && !benchmark_ && !imgui_ui_.wants_keyboard()) {
    const bool* keys = SDL_GetKeyboardState(nullptr);
    if (keys[SDL_SCANCODE_W]) {
      offset += forward;
    }
    if (keys[SDL_SCANCODE_S]) {
      offset -= forward;
    }
    if (keys[SDL_SCANCODE_A]) {
      offset -= right;
    }
    if (keys[SDL_SCANCODE_D]) {
      offset += right;
    }
    if (keys[SDL_SCANCODE_R]) {
      offset += {0, 1, 0};
    }
    if (keys[SDL_SCANCODE_F]) {
      offset += {0, -1, 0};
    }
  }

  if (math::length(offset) > 0.f) {
    position_ += math::normalize(offset) * (5.f * delta_time);
  }

  if (window_ && !benchmark_) {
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

    Logger::get_imgui_sink().draw("Console");

    ImGui::SetNextWindowPos({12, 12}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin("TVox", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
      renderer_->on_imgui();
      on_imgui();
    }
    ImGui::End();
  }

  if (window_) {
    imgui_ui_.end_frame();
  }

  if (renderer_->render_frame({.position = position_, .forward = forward})) {
    ++rendered_frames_;
  } else {
    SDL_Delay(10);
  }

  if (!max_frames_ || rendered_frames_ < *max_frames_) {
    return SDL_APP_CONTINUE;
  }
  if (!capture_color_path_.empty() &&
      !capture_scene(*renderer_, gfx::Renderer::SceneAttachment::Color, capture_color_path_)) {
    return SDL_APP_FAILURE;
  }
  if (!capture_depth_path_.empty() &&
      !capture_scene(*renderer_, gfx::Renderer::SceneAttachment::Depth, capture_depth_path_)) {
    return SDL_APP_FAILURE;
  }
  return SDL_APP_SUCCESS;
}

void App::on_imgui() const {
  ImGui::Text("Position: (%.2f, %.2f, %.2f)", position_.x, position_.y, position_.z);
}

void App::shutdown_impl() {
  LINFO("Presented {} frames", rendered_frames_);
  renderer_.reset();

  if (window_) {
    imgui_ui_.shutdown();
  }

  gpu::destroy_device(device_);

  if (view_) {
    SDL_Metal_DestroyView(view_);
    view_ = nullptr;
  }
}
