/**
 * @modified    Tom Clay, 2026 - Adapted for ReXGlue runtime
 * @modified    reNut - taken into the app (renut::gpu::xshader), see shader.h
 */

#include "gpu/xenos/shader.h"

#include <algorithm>
#include <cstring>

namespace renut::gpu {
namespace xshader {
namespace ucode = rex::xenos::ucode;

using namespace ucode;

Shader::Shader(xenos::ShaderType shader_type, uint64_t ucode_data_hash, const uint32_t* ucode_dwords,
               size_t ucode_dword_count, std::endian ucode_source_endian)
    : shader_type_(shader_type), ucode_data_hash_(ucode_data_hash) {
  ucode_data_.resize(ucode_dword_count);
  if (std::endian::native != ucode_source_endian) {
    memory::copy_and_swap(ucode_data_.data(), ucode_dwords, ucode_dword_count);
  } else {
    std::memcpy(ucode_data_.data(), ucode_dwords, sizeof(uint32_t) * ucode_dword_count);
  }
}

void Shader::AnalyzeUcode() {
  if (is_ucode_analyzed_) return;
  is_ucode_analyzed_ = true;

  // The control flow instructions come in pairs of three dwords, all listed at the top of the
  // microcode. Its length is guessed by the first exec's address (as freedreno does).
  uint32_t bound = uint32_t(ucode_data_.size() / 3);
  for (uint32_t i = 0; i < bound; ++i) {
    ControlFlowInstruction cf_ab[2];
    UnpackControlFlowInstructions(ucode_data_.data() + i * 3, cf_ab);
    for (uint32_t j = 0; j < 2; ++j) {
      if (IsControlFlowOpcodeExec(cf_ab[j].GetOpcode())) bound = std::min(bound, uint32_t(cf_ab[j].exec.GetAddress()));
    }
  }

  auto test_bool = [&](uint32_t index) { bool_bitmap_[(index / 32) % 8] |= uint32_t(1) << (index % 32); };
  for (uint32_t i = 0; i < bound; ++i) {
    ControlFlowInstruction cf_ab[2];
    UnpackControlFlowInstructions(ucode_data_.data() + i * 3, cf_ab);
    for (uint32_t j = 0; j < 2; ++j) {
      const ControlFlowInstruction& cf = cf_ab[j];
      switch (cf.GetOpcode()) {
        case ControlFlowOpcode::kCondExec:
        case ControlFlowOpcode::kCondExecEnd:
        case ControlFlowOpcode::kCondExecPredClean:
        case ControlFlowOpcode::kCondExecPredCleanEnd:
          test_bool(cf.cond_exec.GetBoolAddress());
          break;
        case ControlFlowOpcode::kCondCall:
          if (!cf.cond_call.IsUnconditional() && !cf.cond_call.IsPredicated()) test_bool(cf.cond_call.GetBoolAddress());
          break;
        case ControlFlowOpcode::kCondJmp:
          if (!cf.cond_jmp.IsUnconditional() && !cf.cond_jmp.IsPredicated()) test_bool(cf.cond_jmp.GetBoolAddress());
          break;
        default:
          break;
      }
    }
  }
}

}  // namespace xshader
}  // namespace renut::gpu
