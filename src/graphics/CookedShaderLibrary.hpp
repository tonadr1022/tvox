#pragma once

#include "NoGraphicsAPI/NoGraphicsAPI.hpp"

#include <cstddef>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace gfx {

enum class ShaderStageKind { Task, Mesh, Vertex, Fragment, Compute };

struct ShaderCode {
  std::vector<std::byte> bytes;
  std::string entry;
  gpu::uint32x3 threadgroup_size{1, 1, 1};

  [[nodiscard]]
  gpu::ShaderStage stage() const&;
  gpu::ShaderStage stage() const&& = delete;
};

class CookedShaderLibrary {
public:
  explicit CookedShaderLibrary(const std::filesystem::path& directory);

  [[nodiscard]]
  ShaderCode load(std::string_view id, ShaderStageKind expected_stage,
                  gpu::uint32x3 threadgroup_size = {1, 1, 1}) const;

private:
  struct Entry {
    std::string stage;
    std::string native_entry;
    std::string digest;
  };

  std::filesystem::path directory_;
  std::map<std::string, Entry, std::less<>> entries_;
};

} // namespace gfx
