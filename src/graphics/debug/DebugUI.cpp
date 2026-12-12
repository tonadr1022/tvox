#include "DebugUI.hpp"

#include "core/Assert.hpp"
#include <backends/imgui_impl_sdl3.h>
#include <imgui.h>

namespace gfx {

DebugUI::~DebugUI() {
  shutdown();
}

void DebugUI::shutdown() {
  if (initialized_) {
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    initialized_ = false;
  }
}

void DebugUI::init(SDL_Window* window) {
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGui::StyleColorsDark();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  FATAL_IF(!ImGui_ImplSDL3_InitForMetal(window), "Failed to initialize ImGui SDL3 backend");
  initialized_ = true;
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  io.BackendRendererName = "tvox_NoGraphicsAPI";
  io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
}

void DebugUI::process_event(const SDL_Event& event) {
  if (initialized_) {
    ImGui_ImplSDL3_ProcessEvent(&event);
  }
}

void DebugUI::begin_frame() {
  if (!initialized_) {
    return;
  }
  ImGui_ImplSDL3_NewFrame();
  ImGui::NewFrame();
}

void DebugUI::end_frame() {
  if (initialized_) {
    ImGui::Render();
  }
}

bool DebugUI::wants_mouse() const {
  return initialized_ && ImGui::GetIO().WantCaptureMouse;
}

bool DebugUI::wants_keyboard() const {
  return initialized_ && ImGui::GetIO().WantCaptureKeyboard;
}

} // namespace gfx
