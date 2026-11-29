// AI tool layer: the bridge between a language model and the real engine.
//
// Every tool is a typed, schema-described operation executed against live engine
// state (scene, assets, undo stack). The same registry produces the function-calling
// payloads for OpenAI-compatible and Gemini providers, so provider differences stay
// in the Kotlin adapter layer while the actual engine operations stay in native code.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "core/json.hpp"
#include "core/result.hpp"
#include "scene/commands.hpp"
#include "scene/scene.hpp"

namespace burhan {

class AssetDatabase;
class FileSystem;

// Permission modes are capability masks, not an ordering: project mode grants file
// writes, scene mode grants scene edits, and AutonomousFull grants both. A tool
// declares which capability it needs, and the registry requires that bit to be set.
//   Assisted          = 0 : read-only; the AI proposes, the user applies
//   AutonomousProject = 1 : may read/write authorised project files (code, scripts)
//   AutonomousScene   = 2 : may create/modify/delete scene content
//   AutonomousFull    = 3 : both
enum class AiPermissionMode : int {
    Assisted = 0,
    AutonomousProject = 1,
    AutonomousScene = 2,
    AutonomousFull = 3,
};

inline bool hasCapability(AiPermissionMode mode, AiPermissionMode required) {
    return (static_cast<int>(mode) & static_cast<int>(required)) == static_cast<int>(required);
}

const char* aiPermissionModeName(AiPermissionMode mode);
bool parseAiPermissionMode(const std::string& name, AiPermissionMode* out);

struct ToolContext {
    Scene* scene = nullptr;
    UndoStack* undo = nullptr;
    AssetDatabase* assets = nullptr;
    FileSystem* projectFiles = nullptr;  // sandboxed project root for project tools
    AiPermissionMode mode = AiPermissionMode::Assisted;
    EntityId selected = kInvalidEntity;
};

struct ToolResult {
    bool ok = false;
    std::string error;
    Json data = Json::object();

    static ToolResult success(Json data);
    static ToolResult failure(std::string error);
};

class Tool {
public:
    virtual ~Tool() = default;
    virtual std::string name() const = 0;
    virtual std::string description() const = 0;
    // JSON Schema object describing the "arguments" payload.
    virtual Json parametersSchema() const = 0;
    virtual AiPermissionMode minimumMode() const { return AiPermissionMode::AutonomousScene; }
    virtual bool destructive() const { return false; }
    // Optional: tools needing project files must declare it so the registry can warn.
    virtual bool needsProjectFiles() const { return false; }
    virtual ToolResult execute(ToolContext& context, const Json& arguments) = 0;
    // Hints the editor UI can show before execution (e.g. "Create 30 objects").
    virtual std::string summarize(const Json& arguments) const {
        (void)arguments;
        return description();
    }
};

class ToolRegistry {
public:
    void add(std::unique_ptr<Tool> tool);
    const Tool* find(const std::string& name) const;
    Tool* find(const std::string& name);
    std::vector<std::string> names() const;
    size_t size() const { return tools_.size(); }

    // Provider payloads ------------------------------------------------------
    Json catalogJson() const;      // engine-native: [{name, description, minimumMode, schema}]
    Json openAiToolsJson() const;  // [{ "type":"function", "function": {...} }]
    Json geminiToolsJson() const;  // [{ "functionDeclarations": [...] }]

    // Executes one tool call. Returns a failure when the permission mode is too low,
    // the tool is unknown, or the tool itself rejects the arguments.
    ToolResult execute(ToolContext& context, const std::string& name, const Json& arguments);

private:
    std::vector<std::unique_ptr<Tool>> tools_;
};

// Registers the built-in scene, material, lighting, environment, gameplay and
// project-file tools documented in docs/AI_TOOLS.md.
ToolRegistry createDefaultToolRegistry();

}  // namespace burhan
