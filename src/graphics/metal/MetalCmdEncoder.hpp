#pragma once

// clang-format off
#include <Metal/MTL4CommandAllocator.hpp>
#include <flat_map>
#include <type_traits> // IWYU pragma: keep
#include <Foundation/NSSharedPtr.hpp>
// clang-format on

#include "graphics/rhi/CmdEncoder.hpp"
#include "graphics/rhi/Graphics.hpp"
#include "small_vector/small_vector.hpp"

#include <Metal/MTL4ComputeCommandEncoder.hpp>
#include <Metal/MTL4RenderCommandEncoder.hpp>
#include <Metal/MTLDepthStencil.hpp>
#include <Metal/MTLDrawable.hpp>
#include <cstddef>

namespace gfx::metal {

class MetalDevice;

class MetalCmdEncoder : public rhi::CmdEncoder {
public:
  ~MetalCmdEncoder() override;
  void begin_rendering(rhi::Swapchain& swapchain) override;
  void begin_rendering(uint32_t width, uint32_t height, std::span<rhi::RenderAttInfo> color_atts,
                       rhi::RenderAttInfo* depth_att) override;
  void end_rendering() override;
  void bind_pipeline(rhi::Pipeline& pipeline) override;
  void set_depth_stencil_state(const rhi::DepthStencilState& state) override;
  void set_scissor(glm::uvec2 origin, glm::uvec2 size) override;

  void draw(const void* root, uint32_t vertex_count, uint32_t instance_count, uint32_t first_vertex,
            uint32_t first_instance) override;
  void draw_indexed(const void* root, uint32_t index_count, uint32_t first_index,
                    const rhi::Buffer& index_buffer) override;
  void draw_mesh_threadgroups(const void* root, glm::uvec3 threadgroups,
                              glm::uvec3 threads_per_task_threadgroup,
                              glm::uvec3 threads_per_mesh_threadgroup) override;
  void dispatch(const void* root, uint32_t thread_groups_x, uint32_t thread_groups_y,
                uint32_t thread_groups_z) override;
  void barrier(rhi::Stage before, rhi::Access before_access, rhi::Stage after,
               rhi::Access after_access) override;
  void copy_buffer_to_buffer(rhi::Buffer& dst, uint32_t dst_offset, rhi::Buffer& src,
                             uint32_t src_offset, uint32_t size) override;
  void copy_texture_from_buffer(rhi::Texture& dst, uint32_t dst_slice, uint32_t dst_mip,
                                rhi::Buffer& src, uint32_t src_offset, uint32_t bytes_per_row,
                                glm::uvec3 src_size, glm::uvec3 dst_origin) override;
  void generate_mipmaps(rhi::Texture& texture) override;

  NS::SharedPtr<MTL4::RenderCommandEncoder> curr_render_encoder_;
  NS::SharedPtr<MTL4::ComputeCommandEncoder> curr_compute_encoder_;
  NS::SharedPtr<MTL4::ArgumentTable> arg_table_;

  gch::small_vector<NS::SharedPtr<MTL::Drawable>, 8> presents_;

  struct DepthStencilStateArgs {
    bool depth_test_enabled{true};
    bool depth_write_enabled{true};
    rhi::CompareOp depth_compare{rhi::CompareOp::Less};

    constexpr uint64_t get_hash() const {
      union Hasher {
        struct {
          uint8_t depth_test_enabled : 1;
          uint8_t depth_write_enabled : 1;
          uint8_t depth_compare : 8;
        } bits;
        uint64_t value;
      } hasher = {};
      hasher.bits.depth_test_enabled = depth_test_enabled;
      hasher.bits.depth_write_enabled = depth_write_enabled;
      hasher.bits.depth_compare = static_cast<uint8_t>(depth_compare);
      return hasher.value;
    }
  };

  std::flat_map<uint64_t, NS::SharedPtr<MTL::DepthStencilState>> depth_stencil_state_cache_;

  NS::SharedPtr<MTL4::CommandAllocator> cmd_allocator_;
  NS::SharedPtr<MTL4::CommandBuffer> cmd_buf_;
  MetalDevice* device_{};
  uint32_t queue_index{};
  rhi::RenderPassInfo renderpass_info_{};

  struct PendingBarrier {
    rhi::Stage before;
    rhi::Access before_access;
    rhi::Stage after;
    rhi::Access after_access;
  };
  gch::small_vector<PendingBarrier, 8> pending_barriers_;

  void end_compute();

private:
  friend class MetalDevice;

  void set_root(const void* root) const;
  void start_compute();
  void flush_pending_barriers();
};

} // namespace gfx::metal
