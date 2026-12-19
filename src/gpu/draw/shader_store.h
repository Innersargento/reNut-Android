#pragma once
// Recompiled shaders: HostShader and the store that finds them.
#include "gpu/core/base.h"
#include "platform/log.h"

namespace renut::gpu {


// One recompiled shader, shared by every bound variant of it.
struct CompiledShader {
  std::unique_ptr<RenderShader> module;
  // A vertex shader's form without its interpolant outputs (RENUT_DEPTH_ONLY),
  // for draws that have no fragment shader.
  std::unique_ptr<RenderShader> depth_module;
  std::vector<std::pair<uint32_t, bool>> inputs;  // vertex shaders only
  bool failed = false;
};

// A vertex element as the bound microcode fetches it.
struct LiveElement {
  uint32_t location;
  uint32_t slot;
  uint32_t offset, stride;
  uint32_t format;
  bool is_signed, normalized;
  uint32_t usage, usage_index;
  // What the live fetch does to the fetched components that the recompiled
  // one does not, as RENUT_SHARED_REMAP_OFFSET stores it; see FetchRemap.
  uint32_t remap = 0;
};

class HostShader : public Shader {
 public:
  HostShader(xenos::ShaderType type, uint64_t hash, const uint32_t* ucode, size_t count)
      : Shader(type, hash, ucode, count) {}

  // What every draw reads of a shader, kept together so it costs one cache line and not a chase
  // through entry and compiled: entry's hash (0 without one), whether the compiled form reads the
  // booleans from the shared block (-1: not known yet, `compiled` was null), the texture slots.
  const ShaderCacheEntry* entry = nullptr;
  uint64_t entry_hash = 0;
  CompiledShader* compiled = nullptr;
  bool texture_mask_decoded = false;
  bool bool_mask_decoded = false;
  bool elements_decoded = false;
  // Texture fetch constants this shader reads; ~0 until TextureMask ran.
  uint32_t texture_mask = 0;
  // Boolean registers the control flow tests, a bit per register in words of
  // 32; the Hi-Z model is specialized on these.
  uint32_t bool_mask[8] = {};
  // The container of the shader object this was loaded for (0: not known), when its microcode is
  // that container's own; `entry` is then the container's, not the first one the keys find.
  uint64_t container = 0;
  // What the cache is keyed by, which is not this shader's own hash.
  uint64_t ucode_key = 0;
  uint64_t loose_key = 0;
  // Vertex shaders: the input layout decoded from this variant's vfetches.
  std::vector<LiveElement> elements;
  // Fetches the shader indexes with a computed register (vfetchLive): slot k
  // of the shared fetch table, as uint4 {stream | format << 8 | flags << 16,
  // stride, offset, exp scale bits}.
  std::vector<std::pair<uint32_t, std::array<uint32_t, 4>>> live_fetches;
  // The same microcode recompiled as the domain stage of a tessellated draw.
  // It reads its control points by patch index, so every one of its fetches is
  // a live fetch and the table differs from the vertex form's.
  const ShaderCacheEntry* domain_entry = nullptr;
  CompiledShader* domain_compiled = nullptr;
  std::vector<std::pair<uint32_t, std::array<uint32_t, 4>>> domain_live_fetches;
  bool domain_decoded = false;
  // One hash of each fetch table (vertex form, domain form), made the first
  // time a draw keys a pipeline by it (0: not made yet).
  uint64_t fetch_spec_hash[2] = {0, 0};
  // Hi-Z: the model entry last found for this shader and the (masked) booleans
  // it was found under, so a draw does not hash and look them up again.
  void* hiz_entry = nullptr;
  uint32_t hiz_bools[8] = {};
  // Format-17 elements to repack (offset, stride) by stream, found once the
  // shader is compiled; signature mixes them for the stream memo.
  std::array<std::vector<std::pair<uint32_t, uint32_t>>, 17> repack;
  std::array<uint64_t, 17> repack_signature{};
  bool repack_decoded = false;
};

class ShaderStore {
 public:
  ShaderStore() {
    for (size_t i = 0; i < g_shaderCacheEntryCount; ++i) {
      by_container_.emplace(g_shaderCacheEntries[i].hash, &g_shaderCacheEntries[i]);
    }
    for (const auto& m : UcodeMap()) {
      by_ucode_.emplace(m.ucode, m.container);
      // The fallback keeps the first container of each loose key, which is the
      // container the store answered with before the swizzle joined the key.
      by_loose_.emplace(m.loose, m.container);
      container_loose_.emplace(m.container, m.loose);
    }
    REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume shader cache: {} shaders, {} microcode keys, {} MB smol-v",
                g_shaderCacheEntryCount, by_ucode_.size(),
                size_t(g_spirvCacheEnd - g_spirvCache) >> 20);
  }

  const ShaderCacheEntry* Find(uint64_t ucode_hash, uint64_t loose_hash) const {
    return Find(ucode_hash, loose_hash, 0);
  }

  // The domain stage form of a vertex shader, recompiled a second time under
  // the container's hash xored with the tag. Absent unless the shader is in
  // tools/shaders/domain-shaders.txt.
  const ShaderCacheEntry* FindDomain(uint64_t ucode_hash, uint64_t loose_hash) const {
    return Find(ucode_hash, loose_hash, RENUT_DOMAIN_SHADER_HASH_TAG);
  }

  CompiledShader* Build(RenderDevice* device, const ShaderCacheEntry* entry, bool vertex) {
    CompiledShader& compiled = compiled_[entry];
    if (compiled.module || compiled.failed) return compiled.failed ? nullptr : &compiled;
    return BuildModules(device, entry, vertex, compiled) ? &compiled : nullptr;
  }

  // The entry of a container hash (ShaderCacheEntry::hash), domain forms included.
  const ShaderCacheEntry* FindContainer(uint64_t hash) const {
    auto entry = by_container_.find(hash);
    return entry == by_container_.end() ? nullptr : entry->second;
  }

  // The entry of the container a shader object was made from, for microcode with that
  // container's loose key (what the key lookups would have matched it by): the object's own
  // container, where several share the key. Null when the container is not here (a stand-in
  // dropped from the map, a second program) or the microcode is another's. `tag` asks for a
  // companion form (the domain stage).
  const ShaderCacheEntry* FindOwn(uint64_t container, uint64_t loose_hash, uint64_t tag = 0) const {
    const auto loose = container_loose_.find(container);
    if (loose == container_loose_.end() || loose->second != loose_hash) return nullptr;
    return FindContainer(container ^ tag);
  }

  // Makes a shader's modules into `compiled`: its SPIR-V and, for a vertex
  // shader, its depth-only form, both as the shader tool made them. Also used
  // on their own by the pipeline precompilation, whose threads must not touch
  // the store.
  static bool BuildModules(RenderDevice* device, const ShaderCacheEntry* entry, bool vertex, CompiledShader& compiled) {
    std::vector<uint32_t> spirv;
    if (!Decode(entry->spirvOffset, entry->spirvSize, spirv)) {
      compiled.failed = true;
      return false;
    }
    // Debug: <files>/plume-spv/<container hash>.spv stands in for the cached
    // SPIR-V of that shader, to try a changed shader without rebuilding the cache.
    if (!g_miss_dump_directory.empty()) {
      const std::string path = std::format("{}/plume-spv/{:016X}.spv",
                                           g_miss_dump_directory.substr(0, g_miss_dump_directory.rfind('/')),
                                           entry->hash);
      if (FILE* file = std::fopen(path.c_str(), "rb")) {
        std::fseek(file, 0, SEEK_END);
        const long bytes = std::ftell(file);
        std::fseek(file, 0, SEEK_SET);
        if (bytes > 0 && bytes % 4 == 0) {
          std::vector<uint32_t> replaced(size_t(bytes) / 4, 0);
          if (std::fread(replaced.data(), 1, size_t(bytes), file) == size_t(bytes)) {
            spirv = std::move(replaced);
            REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume shader {:016X} replaced by {} ({} bytes)", entry->hash, path, bytes);
          }
        }
        std::fclose(file);
      }
    }
    compiled.module = device->createShader(spirv.data(), spirv.size() * 4, "main", RenderShaderFormat::SPIRV);
    if (!compiled.module) {
      compiled.failed = true;
      return false;
    }
    if (vertex) {
      compiled.inputs = ReflectInputs(spirv);
      std::vector<uint32_t> depth;
      if (entry->depthSpirvSize && Decode(entry->depthSpirvOffset, entry->depthSpirvSize, depth)) {
        compiled.depth_module = device->createShader(depth.data(), depth.size() * 4, "main", RenderShaderFormat::SPIRV);
      }
    }
    return true;
  }

 private:
  // A slice of the smol-v blob as SPIR-V words.
  static bool Decode(uint32_t offset, uint32_t size, std::vector<uint32_t>& out) {
    const uint8_t* data = g_spirvCache + offset;
    const size_t bytes = smolv::GetDecodedBufferSize(data, size);
    out.assign((bytes + 3) / 4, 0);
    return bytes && smolv::Decode(data, size, out.data(), bytes);
  }

  const ShaderCacheEntry* Find(uint64_t ucode_hash, uint64_t loose_hash, uint64_t tag) const {
    if (const ShaderCacheEntry* entry = Lookup(by_ucode_, ucode_hash, tag)) return entry;
    return Lookup(by_loose_, loose_hash, tag);
  }

  const ShaderCacheEntry* Lookup(const std::unordered_map<uint64_t, uint64_t>& by_key, uint64_t key,
                                 uint64_t tag) const {
    auto container = by_key.find(key);
    if (container == by_key.end()) return nullptr;
    auto entry = by_container_.find(container->second ^ tag);
    return entry == by_container_.end() ? nullptr : entry->second;
  }

  std::unordered_map<uint64_t, const ShaderCacheEntry*> by_container_;
  std::unordered_map<uint64_t, uint64_t> by_ucode_;
  std::unordered_map<uint64_t, uint64_t> by_loose_;
  std::unordered_map<uint64_t, uint64_t> container_loose_;  // container hash -> its loose key
  std::unordered_map<const ShaderCacheEntry*, CompiledShader> compiled_;
};

}  // namespace renut::gpu
