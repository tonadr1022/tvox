#pragma once

#include "core/Assert.hpp"
#include "core/Types.hpp"
#include <filesystem>
#include <string>
#include <unordered_map>

using Guid = uint64_t;

class AssetReference {
public:
  Guid guid;

  static AssetReference from_guid(Guid guid) {
    return AssetReference{guid};
  }
};

struct AssetMetadata {
  std::string path;
};

// TODO: scenes themselves are assets, or not?
class AssetManager {
public:
  struct InitInfo {
    std::filesystem::path asset_dir;
  };

  explicit AssetManager(const InitInfo& info);

  template <typename AssetT>
  ref_ptr<AssetT> get_asset(const AssetReference& ref) {
    auto it = cache_.find(ref.guid);
    if (it != cache_.end()) {
      return std::static_pointer_cast<AssetT>(it->second);
    }

    // get the metadata for the guid
    auto metadata_it = guid_to_metadata_.find(ref.guid);
    ASSERT(metadata_it != guid_to_metadata_.end());

    const auto& metadata = metadata_it->second;

    auto asset_load_result = load_asset<AssetT>(metadata);
    if (asset_load_result) {
      cache_[ref.guid] = asset_load_result;
      return asset_load_result;
    }

    LERROR("Failed to load asset {}", metadata.path);
    return nullptr;
  }

private:
  void load_all_metadata();

  std::unordered_map<Guid, AssetMetadata> guid_to_metadata_;
  std::unordered_map<Guid, std::shared_ptr<void>> cache_;
  std::filesystem::path asset_dir_;
};

template <typename AssetT>
ref_ptr<AssetT> load_asset(const AssetMetadata& metadata);
