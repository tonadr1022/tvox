#include "Logger.hpp"
#include "spdlog/sinks/stdout_color_sinks.h"

#include <imgui.h>

namespace {

using ImGuiSpdlogSink_mt = ImGuiSpdlogSink<std::mutex>;

namespace {
ImVec4 get_level_color(spdlog::level::level_enum level) {
  switch (level) {
  case spdlog::level::trace:
    return {0.55f, 0.55f, 0.55f, 1.00f}; // Gray
  case spdlog::level::debug:
    return {0.00f, 0.85f, 1.00f, 1.00f}; // Vibrant Cyan
  case spdlog::level::info:
    return {0.15f, 0.95f, 0.25f, 1.00f}; // Vibrant Green
  case spdlog::level::warn:
    return {1.00f, 0.80f, 0.00f, 1.00f}; // Vivid Yellow
  case spdlog::level::err:
    return {1.00f, 0.18f, 0.18f, 1.00f}; // Pure Red
  case spdlog::level::critical:
    return {1.00f, 0.05f, 0.55f, 1.00f}; // Hot Magenta
  default:
    return {1.00f, 1.00f, 1.00f, 1.00f};
  }
}
} // namespace

} // namespace

void Logger::init() {
  imgui_sink = std::make_shared<ImGuiSpdlogSink_mt>();
  auto stdout_sink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
  logger = make_scoped<spdlog::logger>("engine", spdlog::sinks_init_list{imgui_sink, stdout_sink});
}

template <typename Mutex>
void ImGuiSpdlogSink<Mutex>::draw(const char* title, bool* open) {
  ImGui::SetNextWindowSize(ImVec2(600, 400), ImGuiCond_FirstUseEver);
  ImGui::Begin(title, open);
  ImGui::Separator();
  ImGui::BeginChild("ConsoleLog", ImVec2(0, 0), true, ImGuiWindowFlags_HorizontalScrollbar);

  std::scoped_lock<Mutex> lock(spdlog::sinks::base_sink<Mutex>::mutex_);
  for (const auto& entry : log_entries_) {
    const char* begin = entry.message.data();
    const char* end = begin + entry.message.size();

    if (entry.color_start < entry.color_end && entry.color_end <= entry.message.size()) {
      const char* color_begin = begin + entry.color_start;
      const char* color_end = begin + entry.color_end;

      // 1. Prefix (e.g., timestamp)
      if (begin < color_begin) {
        ImGui::TextUnformatted(begin, color_begin);
        ImGui::SameLine(0.0f, 0.0f);
      }

      // 2. Colored [level] badge
      ImGui::PushStyleColor(ImGuiCol_Text, get_level_color(entry.level));
      ImGui::TextUnformatted(color_begin, color_end);
      ImGui::PopStyleColor();

      // 3. Message body
      if (color_end < end) {
        ImGui::SameLine(0.0f, 0.0f);
        ImGui::TextUnformatted(color_end, end);
      }
    } else {
      ImGui::TextUnformatted(begin, end);
    }
  }

  ImGui::EndChild();
  ImGui::End();
}

template <typename Mutex>
void ImGuiSpdlogSink<Mutex>::sink_it_(const spdlog::details::log_msg& msg) {
  spdlog::memory_buf_t formatted;
  spdlog::sinks::base_sink<Mutex>::formatter_->format(msg, formatted);
  log_entries_.push_back({
      msg.level,
      fmt::to_string(formatted),
      msg.color_range_start,
      msg.color_range_end,
  });
}

template <typename Mutex>
void ImGuiSpdlogSink<Mutex>::flush_() {
}

template class ImGuiSpdlogSink<std::mutex>;
