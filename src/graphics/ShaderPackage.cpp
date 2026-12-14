#include "ShaderPackage.hpp"

#include "core/FileIo.hpp"

#include <cstdlib>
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

} // namespace

#ifdef TVOX_SOURCE_DIR
std::filesystem::path development_shader_cache() {
  const char* output = std::getenv("TVOX_SHADER_OUTPUT");
  return output && *output ? output : TVOX_SOURCE_DIR "/build/shaders";
}
#endif

gpu::ShaderStage ShaderCode::stage() const {
  return {.code = {bytes.data(), bytes.size()},
          .entry_point = entry.c_str(),
          .threadgroup_size = {threads, 1, 1}};
}

std::expected<ShaderPackage, std::string>
ShaderPackage::open(const std::filesystem::path& directory) {
  std::error_code error;
  // Pin the package before opening the manifest and its blobs through the same directory.
  auto resolved = std::filesystem::canonical(directory, error);
  if (error || !std::filesystem::is_regular_file(resolved / "manifest.toml", error)) {
    return std::unexpected(std::format("No shader package at {}", directory.string()));
  }
  try {
    return ShaderPackage{std::move(resolved)};
  } catch (const std::runtime_error& exception) {
    return std::unexpected(exception.what());
  }
}

std::expected<ShaderPackage, std::string>
ShaderPackage::open_for_launch(const std::filesystem::path& override_directory) {
  if (!override_directory.empty()) {
    return open(override_directory);
  }
  if (const char* directory = std::getenv("TVOX_SHADER_PACKAGE"); directory && *directory) {
    return open(directory);
  }
#ifdef TVOX_SOURCE_DIR
  auto package = open(development_shader_cache() / "active");
  if (!package) {
    package.error() += "\nRun ./scripts/compile-shaders.sh to prepare the development cache.";
  }
  return package;
#else
  return open(core::resource_path("shaders"));
#endif
}

ShaderPackage::ShaderPackage(std::filesystem::path directory) : directory_(std::move(directory)) {
  const auto manifest_path = directory_ / "manifest.toml";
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

bool ShaderPackage::has_same_shader(const ShaderPackage& other, std::string_view id) const {
  const auto entry = entries_.find(id);
  const auto previous = other.entries_.find(id);
  return entry != entries_.end() && previous != other.entries_.end() &&
         entry->second == previous->second;
}

ShaderCode ShaderPackage::load(std::string_view id, std::string_view expected_stage,
                               uint32 threads) const {
  const auto entry = entries_.find(id);
  if (entry == entries_.end()) {
    throw std::runtime_error(
        std::format("Shader '{}' is missing from {}", id, directory_.string()));
  }
  const auto& metadata = entry->second;
  if (metadata.stage != expected_stage) {
    throw std::runtime_error(std::format("Shader '{}' has stage '{}', expected '{}'", id,
                                         metadata.stage, expected_stage));
  }
  const auto path = directory_ / "blobs" / (metadata.digest + ".metallib");
  if (!std::filesystem::is_regular_file(path) || std::filesystem::canonical(path) != path) {
    throw std::runtime_error(
        std::format("Shader '{}' does not refer to a regular package path", id));
  }
  auto bytes = core::read_binary_file(path);
  if (!bytes) {
    throw std::runtime_error(bytes.error());
  }
  if (bytes->empty()) {
    throw std::runtime_error(std::format("Shader '{}' has an empty blob", id));
  }
  return {.bytes = std::move(*bytes), .entry = metadata.native_entry, .threads = threads};
}

} // namespace gfx
