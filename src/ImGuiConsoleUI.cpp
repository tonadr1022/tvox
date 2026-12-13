#include "ImGuiConsoleUI.hpp"

#include <imgui.h>

void ImGuiConsoleUI::draw(const char* title, bool* open) {
  ImGui::SetNextWindowSize(ImVec2(600, 400), ImGuiCond_FirstUseEver);
  ImGui::Begin(title, open);
  ImGui::Separator();
  ImGui::BeginChild("ConsoleLog", ImVec2(0, 0), true, ImGuiWindowFlags_HorizontalScrollbar);
  ImGui::EndChild();
  ImGui::End();
}
