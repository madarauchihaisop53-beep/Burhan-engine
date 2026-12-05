// BURHAN ENGINE — module dependency graph resolution.
//
// This header is deliberately self-contained: it knows nothing about the registry,
// the host, logging, GL or the platform. It takes a snapshot of the registered
// modules (name + dependency names) and answers one question: in what order must
// they be initialized, and if there is no valid order, exactly why.
//
// Properties the rest of the engine relies on:
//   * Pure and re-entrant — no globals, no static state, no allocation beyond the
//     result vectors. Safe to call from tests or from the host at any time.
//   * Deterministic — when several initialization orders are valid, the
//     lexicographically smallest module name is always chosen next, so the output
//     is identical on every run, every platform and every registration order.
//   * All-or-nothing — if any declaration error, missing dependency or cycle is
//     reported, `ok` is false and `order` is empty. A partially resolved graph is
//     never returned as if it were valid.
//
// Complexity: O((V + E) log V); V is the number of registered modules (tens in the
// current engine, well under a few hundred).
#pragma once

#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace burhan {

struct ModuleDependencyNode {
    std::string name;
    std::vector<std::string> dependencies;  // required modules, initialized before this one
};

struct ModuleDependencyResolution {
    bool ok = false;
    // Deterministic initialization order (dependencies first). Empty when ok == false.
    std::vector<std::string> order;
    // Invalid declarations found before any graph work: empty dependency entries,
    // duplicate dependency entries, self-dependencies and duplicate module names in
    // the input. Each entry is a human-readable sentence.
    std::vector<std::string> declarationErrors;
    // Dependencies naming a module that is not in the input set.
    std::vector<std::string> missingDependencies;
    // Names of the modules that could not be ordered (they are in, or downstream
    // of, a cycle). Empty when there is no cycle.
    std::vector<std::string> circularModules;
    // One concrete cycle witness, e.g. "a -> b -> c -> a". Empty when no cycle could
    // be isolated (should not happen: circularModules is only set from a cycle).
    std::string cyclePath;
};

namespace detail {

// Three-color DFS over the unresolved subgraph to produce a single readable cycle
// witness. `nodes` is indexed 0..n-1; `unresolved` holds the indices that Kahn's
// algorithm could not place. Returns "a -> b -> a", or an empty string if the
// unresolved set contains no back edge (defensive — callers fall back to listing
// circularModules in that case).
inline std::string findCycleWitness(const std::vector<ModuleDependencyNode>& nodes,
                                    const std::unordered_map<std::string, size_t>& index,
                                    const std::vector<size_t>& unresolved) {
    const size_t n = nodes.size();
    std::vector<int> color(n, 0);  // 0 = white, 1 = gray, 2 = black
    std::vector<size_t> path;

    for (const size_t start : unresolved) {
        if (color[start] != 0) {
            continue;
        }
        // Iterative DFS so arbitrarily long chains cannot overflow the stack.
        std::vector<std::pair<size_t, size_t>> stack;  // (node index, next dependency)
        stack.emplace_back(start, 0);
        color[start] = 1;
        path.push_back(start);

        while (!stack.empty()) {
            auto& frame = stack.back();
            const size_t nodeIndex = frame.first;
            bool descended = false;
            while (frame.second < nodes[nodeIndex].dependencies.size()) {
                const std::string& dep = nodes[nodeIndex].dependencies[frame.second];
                ++frame.second;
                const auto found = index.find(dep);
                if (found == index.end()) {
                    continue;  // missing dependencies are reported separately
                }
                const size_t depIndex = found->second;
                if (color[depIndex] == 1) {
                    // Back edge: everything from the first occurrence of depIndex in
                    // the path to the end, closed with depIndex, is the cycle.
                    std::string witness;
                    bool inCycle = false;
                    for (const size_t pathNode : path) {
                        if (pathNode == depIndex) {
                            inCycle = true;
                        }
                        if (inCycle) {
                            if (!witness.empty()) {
                                witness += " -> ";
                            }
                            witness += nodes[pathNode].name;
                        }
                    }
                    witness += " -> " + nodes[depIndex].name;
                    return witness;
                }
                if (color[depIndex] == 0) {
                    color[depIndex] = 1;
                    path.push_back(depIndex);
                    stack.emplace_back(depIndex, 0);
                    descended = true;
                    break;
                }
            }
            if (!descended) {
                color[nodeIndex] = 2;
                stack.pop_back();
                path.pop_back();
            }
        }
    }
    return std::string();
}

}  // namespace detail

// Resolves the initialization order with Kahn's topological sort. Among all ready
// modules the lexicographically smallest name is taken first, which makes the result
// deterministic even when many valid orders exist, and stable under changes in
// registration order.
inline ModuleDependencyResolution resolveModuleDependencies(const std::vector<ModuleDependencyNode>& nodes) {
    ModuleDependencyResolution result;
    const size_t n = nodes.size();

    // --- Index names; duplicate module names are a declaration error. -----------
    std::unordered_map<std::string, size_t> index;
    index.reserve(n * 2 + 1);
    for (size_t i = 0; i < n; ++i) {
        if (nodes[i].name.empty()) {
            result.declarationErrors.push_back("module #" + std::to_string(i) + " has an empty name");
            continue;
        }
        if (!index.emplace(nodes[i].name, i).second) {
            result.declarationErrors.push_back("duplicate module '" + nodes[i].name + "'");
        }
    }

    // --- Declaration checks: self-dependency, duplicates, empty entries. --------
    for (const ModuleDependencyNode& node : nodes) {
        if (node.name.empty()) {
            continue;  // already reported above
        }
        std::set<std::string> seen;
        for (const std::string& dep : node.dependencies) {
            if (dep.empty()) {
                result.declarationErrors.push_back("module '" + node.name + "' declares an empty dependency");
                continue;
            }
            if (dep == node.name) {
                result.declarationErrors.push_back("module '" + node.name + "' depends on itself");
                continue;
            }
            if (!seen.insert(dep).second) {
                result.declarationErrors.push_back("module '" + node.name + "' lists dependency '" + dep +
                                                   "' more than once");
            }
        }
    }
    if (!result.declarationErrors.empty()) {
        return result;  // ok == false, order stays empty
    }

    // --- Missing dependencies. ---------------------------------------------------
    for (const ModuleDependencyNode& node : nodes) {
        for (const std::string& dep : node.dependencies) {
            if (index.find(dep) == index.end()) {
                result.missingDependencies.push_back("module '" + node.name + "' depends on missing module '" + dep +
                                                     "'");
            }
        }
    }
    if (!result.missingDependencies.empty()) {
        return result;  // ok == false
    }

    // --- Kahn's algorithm with a lexicographically ordered ready set. -----------
    std::vector<std::vector<size_t>> dependents(n);  // dependents[i] = nodes that depend on i
    std::vector<size_t> indegree(n, 0);
    for (size_t i = 0; i < n; ++i) {
        indegree[i] = nodes[i].dependencies.size();
        for (const std::string& dep : nodes[i].dependencies) {
            dependents[index.find(dep)->second].push_back(i);
        }
    }

    std::set<std::string> ready;  // name -> index keeps Kahn's deterministic
    for (size_t i = 0; i < n; ++i) {
        if (indegree[i] == 0) {
            ready.insert(nodes[i].name);
        }
    }

    result.order.reserve(n);
    while (!ready.empty()) {
        const std::string name = *ready.begin();
        ready.erase(ready.begin());
        const size_t current = index.find(name)->second;
        result.order.push_back(name);
        for (const size_t dependent : dependents[current]) {
            if (--indegree[dependent] == 0) {
                ready.insert(nodes[dependent].name);
            }
        }
    }

    if (result.order.size() != n) {
        std::vector<size_t> unresolved;
        for (size_t i = 0; i < n; ++i) {
            if (indegree[i] > 0) {
                result.circularModules.push_back(nodes[i].name);
                unresolved.push_back(i);
            }
        }
        result.cyclePath = detail::findCycleWitness(nodes, index, unresolved);
        result.order.clear();  // never hand out a partially resolved order
        return result;         // ok == false
    }

    result.ok = true;
    return result;
}

}  // namespace burhan
