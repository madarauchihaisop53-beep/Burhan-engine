#include "ai/tool_registry.hpp"

#include <algorithm>

#include "core/log.hpp"

namespace burhan {

const char* aiPermissionModeName(AiPermissionMode mode) {
    switch (mode) {
        case AiPermissionMode::Assisted: return "assisted";
        case AiPermissionMode::AutonomousProject: return "autonomous_project";
        case AiPermissionMode::AutonomousScene: return "autonomous_scene";
        case AiPermissionMode::AutonomousFull: return "autonomous_full";
    }
    return "assisted";
}

bool parseAiPermissionMode(const std::string& name, AiPermissionMode* out) {
    if (out == nullptr) {
        return false;
    }
    if (name == "assisted") {
        *out = AiPermissionMode::Assisted;
        return true;
    }
    if (name == "autonomous_project") {
        *out = AiPermissionMode::AutonomousProject;
        return true;
    }
    if (name == "autonomous_scene") {
        *out = AiPermissionMode::AutonomousScene;
        return true;
    }
    if (name == "autonomous_full") {
        *out = AiPermissionMode::AutonomousFull;
        return true;
    }
    return false;
}

ToolResult ToolResult::success(Json data) {
    ToolResult result;
    result.ok = true;
    result.data = std::move(data);
    return result;
}

ToolResult ToolResult::failure(std::string error) {
    ToolResult result;
    result.ok = false;
    result.error = std::move(error);
    return result;
}

void ToolRegistry::add(std::unique_ptr<Tool> tool) {
    if (tool == nullptr) {
        return;
    }
    const std::string name = tool->name();
    for (auto& existing : tools_) {
        if (existing->name() == name) {
            BURHAN_WARN("AI", "duplicate tool registration ignored: " << name);
            return;
        }
    }
    tools_.push_back(std::move(tool));
}

const Tool* ToolRegistry::find(const std::string& name) const {
    for (const auto& tool : tools_) {
        if (tool->name() == name) {
            return tool.get();
        }
    }
    return nullptr;
}

Tool* ToolRegistry::find(const std::string& name) {
    for (const auto& tool : tools_) {
        if (tool->name() == name) {
            return tool.get();
        }
    }
    return nullptr;
}

std::vector<std::string> ToolRegistry::names() const {
    std::vector<std::string> out;
    out.reserve(tools_.size());
    for (const auto& tool : tools_) {
        out.push_back(tool->name());
    }
    std::sort(out.begin(), out.end());
    return out;
}

Json ToolRegistry::catalogJson() const {
    Json catalog = Json::array();
    for (const auto& tool : tools_) {
        catalog.push_back(Json{{"name", tool->name()},
                               {"description", tool->description()},
                               {"minimumMode", aiPermissionModeName(tool->minimumMode())},
                               {"destructive", tool->destructive()},
                               {"parameters", tool->parametersSchema()}});
    }
    return catalog;
}

Json ToolRegistry::openAiToolsJson() const {
    Json tools = Json::array();
    for (const auto& tool : tools_) {
        tools.push_back(Json{{"type", "function"},
                             {"function", Json{{"name", tool->name()},
                                               {"description", tool->description()},
                                               {"parameters", tool->parametersSchema()}}}});
    }
    return tools;
}

Json ToolRegistry::geminiToolsJson() const {
    Json declarations = Json::array();
    for (const auto& tool : tools_) {
        declarations.push_back(Json{{"name", tool->name()},
                                    {"description", tool->description()},
                                    {"parameters", tool->parametersSchema()}});
    }
    return Json::array({Json{{"functionDeclarations", declarations}}});
}

ToolResult ToolRegistry::execute(ToolContext& context, const std::string& name, const Json& arguments) {
    Tool* tool = find(name);
    if (tool == nullptr) {
        return ToolResult::failure("unknown tool: " + name);
    }
    if (context.scene == nullptr) {
        return ToolResult::failure("engine has no active scene");
    }
    if (!hasCapability(context.mode, tool->minimumMode())) {
        return ToolResult::failure("permission denied: '" + name + "' requires " +
                                   aiPermissionModeName(tool->minimumMode()) + " capability (current mode: " +
                                   aiPermissionModeName(context.mode) + ")");
    }
    if (tool->needsProjectFiles() && context.projectFiles == nullptr) {
        return ToolResult::failure("no project filesystem available");
    }
    ToolResult result = tool->execute(context, arguments.is_object() ? arguments : Json::object());
    if (result.ok) {
        BURHAN_INFO("AI", "tool '" << name << "' ok");
    } else {
        BURHAN_WARN("AI", "tool '" << name << "' failed: " << result.error);
    }
    return result;
}

}  // namespace burhan
