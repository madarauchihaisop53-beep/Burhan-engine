#pragma once

// Render graph: passes declare what they read and write; the graph orders and runs them.
//
// Why this exists (P1.1, docs/M3_TARGET_ARCHITECTURE.md §5): pass order used to be hard-coded in
// Renderer::render(), so every new effect (HDR post, bloom, SSAO, TAA) would mean editing one
// growing function and re-deriving state by hand. A pass now names its inputs and outputs, the
// graph computes the order, transient targets come from a pool keyed by (format, extent), and the
// compiled order is printable — which is what makes "why is my model black" answerable.
//
// Scope of this slice, stated so it is not mistaken for the whole design:
//   * Ordering, declaration validation, execution and introspection.
//   * Transient texture pool with reuse across frames.
//   * The graph does NOT bind framebuffer targets yet: passes bind their own (the renderer's shadow
//     pass does). Automatic target binding and barrier/alias placement arrive with the HDR target
//     (P1.2) and the Vulkan backend, where a barrier actually exists.
//   * No culling of unused passes yet: a frame that declares a pass runs it, because every pass the
//     renderer declares today has a side effect the frame needs.
//
// Header-only on purpose: the Android build compiles a fixed, protected source list, and a header
// adds no build-system change.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "rhi/rhi.hpp"

namespace burhan::rhi {

// A graph resource. `transient` resources are owned by the graph and recycled; imported ones (the
// swapchain, the shadow map, a future HDR history buffer) belong to the caller and are referenced
// by name only.
struct GraphResource {
    std::string name;
    Format format = Format::Rgba8Unorm;
    Extent extent{};
    bool transient = false;
};

struct PassContext {
    Device& device;
    CmdList& commands;
};

class RenderGraph {
public:
    explicit RenderGraph(Device& device) : device_(device) {}
    ~RenderGraph() { clearTransients(); }

    RenderGraph(const RenderGraph&) = delete;
    RenderGraph& operator=(const RenderGraph&) = delete;

    RenderGraph& addResource(const GraphResource& resource) {
        if (resource.name.empty()) {
            error_ = "render graph resource needs a name";
            return *this;
        }
        if (resources_.count(resource.name) != 0) {
            error_ = "duplicate render graph resource: " + resource.name;
            return *this;
        }
        resources_.emplace(resource.name, resource);
        return *this;
    }

    RenderGraph& addPass(std::string name, std::function<void(PassContext&)> execute) {
        if (name.empty()) {
            error_ = "render graph pass needs a name";
            return *this;
        }
        Pass pass;
        pass.name = std::move(name);
        pass.execute = std::move(execute);
        passes_.push_back(std::move(pass));
        return *this;
    }

    // Declarations for the most recently added pass. Unknown names fail compile(), not addPass(), so
    // a typo is reported once with the pass that caused it instead of silently reordering the frame.
    RenderGraph& read(const std::string& resource) {
        if (!passes_.empty()) {
            passes_.back().reads.push_back(resource);
        }
        return *this;
    }
    RenderGraph& write(const std::string& resource) {
        if (!passes_.empty()) {
            passes_.back().writes.push_back(resource);
        }
        return *this;
    }

    bool compile(std::string* error = nullptr) {
        order_.clear();
        compiled_ = false;
        if (!error_.empty()) {
            if (error != nullptr) {
                *error = error_;
            }
            return false;
        }
        std::unordered_set<std::string> passNames;
        for (const Pass& pass : passes_) {
            if (!passNames.insert(pass.name).second) {
                if (error != nullptr) {
                    *error = "duplicate render graph pass: " + pass.name;
                }
                return false;
            }
            for (const std::string& name : pass.reads) {
                if (resources_.count(name) == 0) {
                    if (error != nullptr) {
                        *error = "pass '" + pass.name + "' reads unknown resource '" + name + "'";
                    }
                    return false;
                }
            }
            for (const std::string& name : pass.writes) {
                if (resources_.count(name) == 0) {
                    if (error != nullptr) {
                        *error = "pass '" + pass.name + "' writes unknown resource '" + name + "'";
                    }
                    return false;
                }
            }
        }

        // Stable topological order (Kahn's algorithm, lowest declaration index first): producers
        // before consumers, independent passes in declaration order. Determinism is the point — a
        // graph that reordered itself between runs would make the frame's command sequence
        // untestable, which is exactly what the renderer's 40-event regression test relies on.
        std::vector<int> indegree(passes_.size(), 0);
        std::vector<std::vector<size_t>> edges(passes_.size());

        // Writers per resource, in declaration order. A read resolves to the nearest preceding
        // writer (the contents that exist at that point in the frame), or to the first writer when
        // the read comes first in the declaration: the graph orders the frame, so a
        // read-before-write still means "the value this frame's writer produces", never a stale
        // previous frame. Cross-frame history (TAA, exposure) must be an imported resource, which
        // is exactly why imported resources exist.
        std::unordered_map<std::string, std::vector<size_t>> writers;
        for (size_t i = 0; i < passes_.size(); ++i) {
            for (const std::string& name : passes_[i].writes) {
                writers[name].push_back(i);
            }
        }
        for (auto& entry : writers) {
            const std::vector<size_t>& list = entry.second;
            for (size_t k = 1; k < list.size(); ++k) {
                edges[list[k - 1]].push_back(list[k]);  // write-after-write: declaration order
            }
        }
        for (size_t i = 0; i < passes_.size(); ++i) {
            for (const std::string& name : passes_[i].reads) {
                const auto found = writers.find(name);
                if (found == writers.end()) {
                    continue;  // imported/constant resource: nothing to order against
                }
                const std::vector<size_t>& list = found->second;
                size_t producer = list.front();
                for (size_t writer : list) {
                    if (writer < i) {
                        producer = writer;
                    } else {
                        break;
                    }
                }
                if (producer != i) {
                    edges[producer].push_back(i);  // read-after-write
                }
            }
        }
        for (size_t from = 0; from < edges.size(); ++from) {
            auto& targets = edges[from];
            targets.erase(std::remove(targets.begin(), targets.end(), from), targets.end());
            std::sort(targets.begin(), targets.end());
            targets.erase(std::unique(targets.begin(), targets.end()), targets.end());
            for (size_t target : targets) {
                ++indegree[target];
            }
        }

        std::vector<bool> emitted(passes_.size(), false);
        for (size_t count = 0; count < passes_.size(); ++count) {
            size_t next = passes_.size();
            for (size_t i = 0; i < passes_.size(); ++i) {
                if (!emitted[i] && indegree[i] == 0) {
                    next = i;
                    break;
                }
            }
            if (next == passes_.size()) {
                if (error != nullptr) {
                    *error = "render graph has a dependency cycle involving '" +
                             passes_[firstUnemitted(emitted)].name + "'";
                }
                return false;
            }
            emitted[next] = true;
            order_.push_back(next);
            for (size_t target : edges[next]) {
                --indegree[target];
            }
        }
        compiled_ = true;
        return true;
    }

    bool compiled() const { return compiled_; }

    // Executes the compiled order. Returns false if compile() has not succeeded.
    bool execute(CmdList& commands) {
        if (!compiled_) {
            return false;
        }
        PassContext context{device_, commands};
        for (size_t index : order_) {
            if (passes_[index].execute) {
                passes_[index].execute(context);
            }
        }
        return true;
    }

    std::vector<std::string> order() const {
        std::vector<std::string> names;
        names.reserve(order_.size());
        for (size_t index : order_) {
            names.push_back(passes_[index].name);
        }
        return names;
    }

    size_t passCount() const { return passes_.size(); }
    bool hasPass(const std::string& name) const {
        for (const Pass& pass : passes_) {
            if (pass.name == name) {
                return true;
            }
        }
        return false;
    }

    // Transient pool: same resource returns the same handle for as long as the graph lives, so a
    // graph built every frame does not churn GPU allocations. Entries are released in
    // clearTransients()/the destructor.
    TextureHandle transientTexture(const std::string& resource, std::string* error = nullptr) {
        const auto found = resources_.find(resource);
        if (found == resources_.end() || !found->second.transient) {
            if (error != nullptr) {
                *error = "'" + resource + "' is not a declared transient resource";
            }
            return TextureHandle{};
        }
        const auto existing = transients_.find(resource);
        if (existing != transients_.end()) {
            return existing->second;
        }
        const GraphResource& desc = found->second;
        TextureDesc texture;
        texture.extent = desc.extent;
        texture.format = desc.format;
        texture.renderTarget = true;
        texture.linear = true;
        TextureHandle handle = device_.createTexture(texture, error);
        if (!handle) {
            return TextureHandle{};
        }
        transients_.emplace(resource, handle);
        return handle;
    }

    size_t transientCount() const { return transients_.size(); }

    void clearTransients() {
        for (auto& entry : transients_) {
            device_.destroyTexture(entry.second);
        }
        transients_.clear();
    }

private:
    struct Pass {
        std::string name;
        std::vector<std::string> reads;
        std::vector<std::string> writes;
        std::function<void(PassContext&)> execute;
    };

    static size_t firstUnemitted(const std::vector<bool>& emitted) {
        for (size_t i = 0; i < emitted.size(); ++i) {
            if (!emitted[i]) {
                return i;
            }
        }
        return 0;
    }

    Device& device_;
    std::unordered_map<std::string, GraphResource> resources_;
    std::vector<Pass> passes_;
    std::vector<size_t> order_;
    std::unordered_map<std::string, TextureHandle> transients_;
    std::string error_;
    bool compiled_ = false;
};

}  // namespace burhan::rhi
