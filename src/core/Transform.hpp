#pragma once

#include <NoGraphicsAPIUtility/math.hpp>

struct Transform {
  float3 position{};
  float scale{1.0f};
  quaternion orientation{math::identity_quaternion()};

  [[nodiscard]]
  Transform operator*(const Transform& local) const {
    return {
        .position = position + math::rotate(orientation, local.position) * scale,
        .scale = scale * local.scale,
        .orientation = math::normalize(orientation * local.orientation),
    };
  }
};
