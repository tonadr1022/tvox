#include "Asset.hpp"
#include "core/Assert.hpp"
#include "yaml-cpp/yaml.h"

AssetManager::AssetManager(const InitInfo& info) : asset_dir_(info.asset_dir) {
  load_all_metadata();
}

void AssetManager::load_all_metadata() {
  for (const auto& entry : std::filesystem::recursive_directory_iterator(asset_dir_)) {
    if (entry.is_regular_file() && entry.path().extension() == ".meta") {
      // TODO: cache the .meta path in some way so we don't have to load the meta file every time?
      const auto& meta_file_path = entry.path();
      auto asset_file_path = meta_file_path;
      asset_file_path = asset_file_path.replace_extension("");
      {
        try {
          YAML::Node meta_node = YAML::LoadFile(meta_file_path.string());
          auto guid = meta_node["guid"].as<Guid>();
          guid_to_metadata_[guid] = AssetMetadata{.path = asset_file_path.string()};
        } catch (const YAML::Exception& e) {
          LERROR("Failed to load asset metadata {}: (line={} column={} pos={}) {}",
                 meta_file_path.string(), e.mark.line, e.mark.column, e.mark.pos, e.msg);
          FATAL_IF(true, "lol");
        }
      }
    }
  }
}
