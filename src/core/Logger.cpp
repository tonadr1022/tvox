#include "Logger.hpp"
#include "spdlog/sinks/stdout_color_sinks.h"

#include <algorithm>
#include <imgui.h>
#include <string_view>
#include <vector>

namespace {

using ImGuiSpdlogSink_mt = ImGuiSpdlogSink<std::mutex>;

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

void Logger::init() {
  imgui_sink = std::make_shared<ImGuiSpdlogSink_mt>();
  auto stdout_sink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
  logger = make_scoped<spdlog::logger>("engine", spdlog::sinks_init_list{imgui_sink, stdout_sink});
  logger->set_level(spdlog::level::debug);
  logger->flush_on(spdlog::level::err);
}

template <typename Mutex>
void ImGuiSpdlogSink<Mutex>::LogEntry::draw() const {
  if (message.empty()) {
    ImGui::TextUnformatted(" ");
    return;
  }

  const char* begin = message.data();
  const char* end = begin + message.size();
  if (color_start == color_end) {
    ImGui::TextUnformatted(begin, end);
    return;
  }

  const char* color_begin = begin + color_start;
  const char* color_end_text = begin + color_end;
  if (begin < color_begin) {
    ImGui::TextUnformatted(begin, color_begin);
    ImGui::SameLine(0.0f, 0.0f);
  }
  ImGui::PushStyleColor(ImGuiCol_Text, get_level_color(level));
  ImGui::TextUnformatted(color_begin, color_end_text);
  ImGui::PopStyleColor();
  if (color_end_text < end) {
    ImGui::SameLine(0.0f, 0.0f);
    ImGui::TextUnformatted(color_end_text, end);
  }
}

template <typename Mutex>
void ImGuiSpdlogSink<Mutex>::draw(const char* title, bool* open) {
  const ImGuiViewport* viewport = ImGui::GetMainViewport();
  const float height = std::min(200.0f, viewport->WorkSize.y);
  ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x, viewport->WorkPos.y + viewport->WorkSize.y),
                          ImGuiCond_FirstUseEver, ImVec2(0.0f, 1.0f));
  ImGui::SetNextWindowSize(ImVec2(viewport->WorkSize.x, height), ImGuiCond_FirstUseEver);

  if (!ImGui::Begin(title, open)) {
    ImGui::End();
    return;
  }
  const bool clear = ImGui::Button("Clear");
  ImGui::SameLine();
  const bool copy = ImGui::Button("Copy");
  ImGui::SameLine();
  ImGui::Checkbox("Auto-scroll", &auto_scroll_);
  ImGui::SameLine();
  filter_.Draw("Filter (-exclude, include)", 180.0f);
  ImGui::Separator();

  std::string clipboard;
  const bool visible = ImGui::BeginChild("ConsoleLog", ImVec2(0, 0), ImGuiChildFlags_Borders,
                                         ImGuiWindowFlags_HorizontalScrollbar);
  if (visible || clear || copy) {
    std::scoped_lock<Mutex> lock(this->mutex_);
    if (clear) {
      log_entries_.clear();
    }

    std::vector<const LogEntry*> filtered;
    filtered.reserve(log_entries_.size());
    for (const auto& entry : log_entries_) {
      if (filter_.PassFilter(entry.message.data(), entry.message.data() + entry.message.size())) {
        filtered.push_back(&entry);
        if (copy) {
          clipboard += entry.message;
          clipboard += '\n';
        }
      }
    }

    if (visible) {
      const bool follow = auto_scroll_ && ImGui::GetScrollY() >= ImGui::GetScrollMaxY();
      ImGuiListClipper clipper;
      clipper.Begin(static_cast<int>(filtered.size()), ImGui::GetTextLineHeightWithSpacing());
      if (follow && !filtered.empty()) {
        clipper.IncludeItemByIndex(static_cast<int>(filtered.size() - 1));
      }
      while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
          filtered[i]->draw();
        }
      }

      if (follow && !filtered.empty()) {
        ImGui::SetScrollHereY(1.0f);
      }
    }
  }
  ImGui::EndChild();
  ImGui::End();
  if (copy && !clipboard.empty()) {
    ImGui::SetClipboardText(clipboard.c_str());
  }
}

template <typename Mutex>
void ImGuiSpdlogSink<Mutex>::sink_it_(const spdlog::details::log_msg& msg) {
  spdlog::memory_buf_t formatted;
  msg.color_range_start = msg.color_range_end = 0;
  this->formatter_->format(msg, formatted);
  const std::string_view text{formatted.data(), formatted.size()};
  size_t start = 0;
  do {
    const auto newline = text.find('\n', start);
    auto line = text.substr(start, newline == text.npos ? text.npos : newline - start);
    if (line.ends_with('\r')) {
      line.remove_suffix(1);
    }
    const auto color_offset = [&](size_t offset) {
      return std::clamp(offset, start, start + line.size()) - start;
    };
    const auto color_start = color_offset(msg.color_range_start);
    const auto color_end = std::max(color_start, color_offset(msg.color_range_end));
    if (log_entries_.size() == max_log_lines) {
      log_entries_.pop_front();
    }
    log_entries_.push_back({msg.level, std::string{line}, color_start, color_end});
    if (newline == text.npos) {
      break;
    }
    start = newline + 1;
  } while (start < text.size());
}

template <typename Mutex>
void ImGuiSpdlogSink<Mutex>::flush_() {
}

template class ImGuiSpdlogSink<std::mutex>;
