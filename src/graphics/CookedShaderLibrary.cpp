#include "CookedShaderLibrary.hpp"

#include "core/FileIo.hpp"

#include <filesystem>
#include <format>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <toml++/toml.hpp>
#include <utility>

namespace gfx {
namespace {

std::string required_string(const toml::table& table, std::string_view key) {
  auto value = table[key].value<std::string>();
  if (!value || value->empty()) {
    throw std::runtime_error(std::format("Shader manifest requires a nonempty '{}' field", key));
  }
  return std::move(*value);
}

std::string_view stage_name(ShaderStageKind stage) {
  switch (stage) {
  case ShaderStageKind::Task:
    return "amplification";
  case ShaderStageKind::Mesh:
    return "mesh";
  case ShaderStageKind::Vertex:
    return "vertex";
  case ShaderStageKind::Fragment:
    return "fragment";
  case gfx::ShaderStageKind::Compute:
    return "compute";
  }
  std::unreachable();
}

} // namespace

gpu::ShaderStage ShaderCode::stage() const& {
  return {.code = {bytes.data(), bytes.size()},
          .entry_point = entry.c_str(),
          .threadgroup_size = threadgroup_size};
}

CookedShaderLibrary::CookedShaderLibrary(const std::filesystem::path& directory) {
  std::error_code error;
  directory_ = std::filesystem::canonical(directory, error);
  const auto manifest_path = directory_ / "manifest.toml";
  if (error || !std::filesystem::is_regular_file(manifest_path, error)) {
    throw std::runtime_error(std::format("Missing cooked shader manifest at {}",
                                         (directory / "manifest.toml").string()));
  }
  const auto manifest = toml::parse_file(manifest_path.string());
  if (manifest["schema_version"].value<int>() != 1 ||
      manifest["backend"].value<std::string_view>() != "metal" ||
      manifest["target"].value<std::string_view>() != "metal") {
    throw std::runtime_error(
        std::format("Unsupported Metal shader manifest at {}", manifest_path.string()));
  }

  const auto* entries = manifest["entries"].as_array();
  if (!entries) {
    throw std::runtime_error(std::format("Missing shader entries in {}", manifest_path.string()));
  }
  for (const auto& node : *entries) {
    const auto* table = node.as_table();
    if (!table) {
      throw std::runtime_error("Invalid shader manifest entry");
    }
    auto id = required_string(*table, "id");
    auto digest = required_string(*table, "sha256");
    if (digest.size() != 64 || digest.find_first_not_of("0123456789abcdef") != std::string::npos) {
      throw std::runtime_error(std::format("Invalid digest for shader '{}'", id));
    }
    const auto relative = std::filesystem::path{"blobs"} / (digest + ".metallib");
    if (required_string(*table, "path") != relative.generic_string()) {
      throw std::runtime_error(std::format("Invalid blob path for shader '{}'", id));
    }
    if (!entries_
             .try_emplace(id, Entry{.stage = required_string(*table, "stage"),
                                    .native_entry = required_string(*table, "entry"),
                                    .digest = std::move(digest)})
             .second) {
      throw std::runtime_error(std::format("Duplicate shader '{}'", id));
    }
  }
}

ShaderCode CookedShaderLibrary::load(std::string_view id, ShaderStageKind expected_stage,
                                     gpu::uint32x3 threadgroup_size) const {
  const auto entry = entries_.find(id);
  if (entry == entries_.end()) {
    throw std::runtime_error(
        std::format("Shader '{}' is missing from {}", id, directory_.string()));
  }
  const auto& metadata = entry->second;
  if (metadata.stage != stage_name(expected_stage)) {
    throw std::runtime_error(std::format("Shader '{}' has stage '{}', expected '{}'", id,
                                         metadata.stage, stage_name(expected_stage)));
  }
  const auto path = directory_ / "blobs" / (metadata.digest + ".metallib");
  if (!std::filesystem::is_regular_file(path) || std::filesystem::canonical(path) != path) {
    throw std::runtime_error(
        std::format("Shader '{}' has a missing or invalid blob at {}", id, path.string()));
  }
  auto bytes = core::read_binary_file(path);
  if (!bytes) {
    throw std::runtime_error(bytes.error());
  }
  if (bytes->empty()) {
    throw std::runtime_error(std::format("Shader '{}' has an empty blob", id));
  }
  return {.bytes = std::move(*bytes),
          .entry = metadata.native_entry,
          .threadgroup_size = threadgroup_size};
}

} // namespace gfx
