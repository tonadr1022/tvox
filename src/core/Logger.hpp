#pragma once

#include "core/Assert.hpp"
#include "core/Types.hpp"

// TODO: no more print
#include <print> // IWYU pragma: keep
#include <spdlog/sinks/base_sink.h>
#include <spdlog/spdlog.h>

template <typename Mutex>
class ImGuiSpdlogSink : public spdlog::sinks::base_sink<Mutex> {
public:
  void draw(const char* title, bool* open = nullptr);

protected:
  void sink_it_(const spdlog::details::log_msg& msg) override;

  void flush_() override;

private:
  struct LogEntry {
    spdlog::level::level_enum level;
    std::string message;
    size_t color_start = 0;
    size_t color_end = 0;
  };

  std::vector<LogEntry> log_entries_;
};

class Logger {
public:
  static void init();

  static spdlog::logger& get_logger() {
    return *logger;
  }

  static ImGuiSpdlogSink<std::mutex>& get_imgui_sink() {
    return *imgui_sink;
  }

  inline static scoped_ptr<spdlog::logger> logger;
  inline static std::shared_ptr<ImGuiSpdlogSink<std::mutex>> imgui_sink;
};

#define LINFO(...) Logger::get_logger().log(spdlog::level::info, __VA_ARGS__)
#define LWARN(...) std::println("[warn]     " __VA_ARGS__)
#define LERROR(...) std::println("[error]    " __VA_ARGS__)
#define LCRITICAL(...) std::println("[critical] " __VA_ARGS__)
#define LDEBUG(...) std::println("[debug]   " __VA_ARGS__)
#define LOG_ASSERT(cond, str, ...)                                                                 \
  {                                                                                                \
    if (!(cond)) {                                                                                 \
      LCRITICAL(str, ##__VA_ARGS__);                                                               \
      ASSERT(cond);                                                                                \
    }                                                                                              \
  }
