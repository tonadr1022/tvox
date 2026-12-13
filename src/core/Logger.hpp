#pragma once

#include "core/Assert.hpp"
#include "core/Types.hpp"

#include <deque>
#include <imgui.h>
#include <mutex>
#include <spdlog/sinks/base_sink.h>
#include <spdlog/spdlog.h>
#include <string>

template <typename Mutex>
class ImGuiSpdlogSink : public spdlog::sinks::base_sink<Mutex> {
public:
  void draw(const char* title, bool* open = nullptr);

protected:
  void sink_it_(const spdlog::details::log_msg& msg) override;

  void flush_() override;

private:
  struct LogEntry {
    void draw() const;

    spdlog::level::level_enum level;
    std::string message;
    size_t color_start = 0;
    size_t color_end = 0;
  };

  static constexpr size_t max_log_lines = 4096;
  std::deque<LogEntry> log_entries_;
  ImGuiTextFilter filter_;
  bool auto_scroll_{true};
};

class Logger {
public:
  static void init();

  static spdlog::logger& get_logger() {
    return logger ? *logger : *spdlog::default_logger_raw();
  }

  static ImGuiSpdlogSink<std::mutex>& get_imgui_sink() {
    return *imgui_sink;
  }

  inline static scoped_ptr<spdlog::logger> logger;
  inline static std::shared_ptr<ImGuiSpdlogSink<std::mutex>> imgui_sink;
};

#define LINFO(...) Logger::get_logger().log(spdlog::level::info, __VA_ARGS__)
#define LWARN(...) Logger::get_logger().log(spdlog::level::warn, __VA_ARGS__)
#define LERROR(...) Logger::get_logger().log(spdlog::level::err, __VA_ARGS__)
#define LCRITICAL(...) Logger::get_logger().log(spdlog::level::critical, __VA_ARGS__)
#define LDEBUG(...) Logger::get_logger().log(spdlog::level::debug, __VA_ARGS__)
#define LOG_ASSERT(cond, str, ...)                                                                 \
  {                                                                                                \
    if (!(cond)) {                                                                                 \
      LCRITICAL(str, ##__VA_ARGS__);                                                               \
      ASSERT(cond);                                                                                \
    }                                                                                              \
  }
