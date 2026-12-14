#pragma once

#include "NoGraphicsAPI/NoGraphicsAPI.hpp"

#include <cstddef>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace gfx {

#ifdef TVOX_SOURCE_DIR
std::filesystem::path shader_cache_directory();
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
  explicit ShaderPackage(const std::filesystem::path& root);

  [[nodiscard]]
  ShaderCode load(std::string_view id, std::string_view expected_stage, uint32 threads = 1) const;

private:
  struct Entry {
    std::string stage;
    std::string native_entry;
    std::filesystem::path path;
  };

  std::filesystem::path root_;
  std::map<std::string, Entry, std::less<>> entries_;
};

} // namespace gfx
