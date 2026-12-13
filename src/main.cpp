#include "App.hpp"

#include <charconv>
#include <cstdint>
#include <exception>
#include <expected>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

namespace {
struct Options {
  std::optional<uint64_t> frame_limit;
  bool mesh_shaders_enabled{true};
  std::filesystem::path model_path;
};

std::expected<Options, std::string> parse_args(int argc, const char* const* argv) {
  Options options;
  std::optional<uint64_t> frame_limit;
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg{argv[i]};
    constexpr std::string_view option{"--frames"};
    std::string_view value;

    if (arg == "--model") {
      ++i;
      if (i == argc || !options.model_path.empty() || !*argv[i] ||
          std::string_view(argv[i]).starts_with("--")) {
        return std::unexpected{"--model requires one glTF path"};
      }
      options.model_path = argv[i];
      continue;
    }
    if (arg == option) {
      ++i;
      if (i == argc) {
        return std::unexpected{"--frames requires a positive integer"};
      }
      value = argv[i];
    } else if (arg.starts_with("--frames=")) {
      value = arg.substr(option.size() + 1);
    } else {
      return std::unexpected{"usage: tvox [--model path] [--frames count]"};
    }

    uint64_t frames{};
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), frames);
    if (error != std::errc{} || end != value.data() + value.size() || frames == 0) {
      return std::unexpected{"--frames requires a positive integer"};
    }
    if (frame_limit) {
      return std::unexpected{"--frames may only be specified once"};
    }
    frame_limit = frames;
  }
  options.frame_limit = frame_limit;
  return options;
}
} // namespace

int main(int argc, char* argv[]) try {
  auto args = parse_args(argc, argv);
  if (!args) {
    std::cerr << args.error() << '\n';
    return 2;
  }

  App app{args->model_path};
  app.run(args->frame_limit);
} catch (const std::exception& error) {
  std::cerr << error.what() << '\n';
  return 1;
}
