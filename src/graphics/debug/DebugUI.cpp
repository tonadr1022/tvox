#include "DebugUI.hpp"

#include <backends/imgui_impl_sdl3.h>
#include <imgui.h>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/quaternion.hpp>
#include <glm/trigonometric.hpp>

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
  io.BackendRendererName = "tvox_metal4";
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

void DebugUI::draw_scene_hierarchy(Scene& scene) {
  if (!initialized_) {
    return;
  }

  ImGui::Begin("Scene");
  ImGui::BeginChild("Hierarchy", ImVec2(250.0f, 0.0f), ImGuiChildFlags_Borders);
  for (const uint32_t root_node : scene.root_nodes) {
    draw_node_tree(scene, root_node);
  }
  ImGui::EndChild();

  ImGui::SameLine();
  ImGui::BeginChild("Inspector", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);
  draw_transform_inspector(scene);
  ImGui::EndChild();
  ImGui::End();
}

void DebugUI::draw_node_tree(Scene& scene, uint32_t node_idx) {
  SceneNode& node = scene.nodes[node_idx];
  const bool has_children = node.first_child != SceneNode::k_invalid_index;
  const ImGuiTreeNodeFlags flags =
      (has_children ? 0 : ImGuiTreeNodeFlags_Leaf) |
      (selected_node_ == static_cast<int>(node_idx) ? ImGuiTreeNodeFlags_Selected : 0) |
      ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;

  ImGui::PushID(static_cast<int>(node_idx));
  const bool open = ImGui::TreeNodeEx(scene.node_names[node_idx].c_str(), flags);
  if (ImGui::IsItemClicked()) {
    selected_node_ = static_cast<int>(node_idx);
  }
  if (open) {
    for (uint32_t child_idx = node.first_child; child_idx != SceneNode::k_invalid_index;
         child_idx = scene.nodes[child_idx].next_sibling) {
      draw_node_tree(scene, child_idx);
    }
    ImGui::TreePop();
  }
  ImGui::PopID();
}

void DebugUI::draw_transform_inspector(Scene& scene) {
  if (selected_node_ < 0 || static_cast<size_t>(selected_node_) >= scene.nodes.size()) {
    ImGui::TextUnformatted("Select a node to edit its local transform.");
    return;
  }

  SceneNode& node = scene.nodes[selected_node_];
  glm::vec3 rotation_degrees = glm::degrees(glm::eulerAngles(node.rotation));
  bool changed = ImGui::DragFloat3("Translation", &node.translation.x, 0.05f);
  changed |= ImGui::DragFloat3("Rotation", &rotation_degrees.x, 0.5f);
  changed |= ImGui::DragFloat3("Scale", &node.scale.x, 0.01f);
  if (changed) {
    node.rotation = glm::quat(glm::radians(rotation_degrees));
    const auto mark_subtree_dirty = [&](auto&& self, uint32_t current_node_idx) -> void {
      SceneNode& current_node = scene.nodes[current_node_idx];
      current_node.transform_dirty = true;
      for (uint32_t child_idx = current_node.first_child; child_idx != SceneNode::k_invalid_index;
           child_idx = scene.nodes[child_idx].next_sibling) {
        self(self, child_idx);
      }
    };
    mark_subtree_dirty(mark_subtree_dirty, static_cast<uint32_t>(selected_node_));
  }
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
