#pragma once

#include "NoGraphicsAPI/NoGraphicsAPI.hpp"

#include <cstddef>
#include <expected>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace gfx {

#ifdef TVOX_SOURCE_DIR
std::filesystem::path development_shader_cache();
#endif

struct ShaderCode {
  std::vector<std::byte> bytes;
  std::string entry;
  uint32 threads;

  [[nodiscard]]
  gpu::ShaderStage stage() const;
};

class ShaderPackage {
public:
  [[nodiscard]]
  static std::expected<ShaderPackage, std::string> open(const std::filesystem::path& directory);
  [[nodiscard]]
  static std::expected<ShaderPackage, std::string>
  open_for_launch(const std::filesystem::path& override_directory);

  [[nodiscard]]
  bool has_same_shader(const ShaderPackage& other, std::string_view id) const;

  [[nodiscard]]
  ShaderCode load(std::string_view id, std::string_view expected_stage, uint32 threads = 1) const;

private:
  explicit ShaderPackage(std::filesystem::path directory);

  struct Entry {
    std::string stage;
    std::string native_entry;
    std::string digest;

    bool operator==(const Entry&) const = default;
  };

  std::filesystem::path directory_;
  std::map<std::string, Entry, std::less<>> entries_;
};

} // namespace gfx
