#include "ImGuiUI.hpp"

#include "SDL3/SDL_video.h"
#include "core/Assert.hpp"
#include "core/FileIo.hpp"
#include <backends/imgui_impl_sdl3.h>
#include <imgui.h>

namespace gfx {

ImGuiUI::~ImGuiUI() {
  shutdown();
}

void ImGuiUI::shutdown() {
  if (initialized_) {
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    initialized_ = false;
  }
}

void ImGuiUI::init(SDL_Window* window) {
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGui::StyleColorsDark();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  const auto font_path = core::resource_path("project/fonts/ComicMono.ttf");
  ImGui::GetStyle().FontSizeBase = 16.0f;
  io.FontDefault = io.Fonts->AddFontFromFileTTF(font_path.string().c_str());
  FATAL_IF(!io.FontDefault, "Failed to load ImGui font: {}", font_path.string());
  FATAL_IF(!ImGui_ImplSDL3_InitForMetal(window), "Failed to initialize ImGui SDL3 backend");
  initialized_ = true;
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_DockingEnable;
  io.ConfigNavCaptureKeyboard = false;
  io.BackendRendererName = "tvox_NoGraphicsAPI";
  io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_RendererHasTextures;
}

void ImGuiUI::process_event(const SDL_Event& event) const {
  if (initialized_) {
    ImGui_ImplSDL3_ProcessEvent(&event);
  }
}

void ImGuiUI::begin_frame() const {
  if (!initialized_) {
    return;
  }
  ImGui_ImplSDL3_NewFrame();
  ImGui::NewFrame();
  ImGui::DockSpaceOverViewport(0, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode);
}

void ImGuiUI::end_frame() const {
  if (initialized_) {
    ImGui::Render();
  }
}

bool ImGuiUI::wants_mouse() const {
  return initialized_ && ImGui::GetIO().WantCaptureMouse;
}

bool ImGuiUI::wants_keyboard() const {
  return initialized_ && ImGui::GetIO().WantCaptureKeyboard;
}

} // namespace gfx
