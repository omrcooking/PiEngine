#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace Pi {

enum class BlueprintPinType : uint8_t {
    Exec = 0,
    Bool = 1,
    Float = 2,
    String = 3,
    Vec3 = 4
};

enum class BlueprintPinDir : uint8_t {
    Input = 0,
    Output = 1
};

inline const char* BlueprintPinTypeName(BlueprintPinType t) {
    switch (t) {
    case BlueprintPinType::Exec:   return "Exec";
    case BlueprintPinType::Bool:   return "Bool";
    case BlueprintPinType::Float:  return "Float";
    case BlueprintPinType::String: return "String";
    case BlueprintPinType::Vec3:   return "Vec3";
    default:                       return "Float";
    }
}

struct BlueprintPinDef {
    std::string name;
    BlueprintPinType type = BlueprintPinType::Float;
    BlueprintPinDir dir = BlueprintPinDir::Input;
    std::string defaultValue;
};

struct BlueprintNodeDef {
    std::string typeId;
    std::string title;
    std::string category;
    uint32_t headerColorRgb = 0x3975D6u;
    bool isPure = false;
    std::vector<BlueprintPinDef> pins;
};

struct BlueprintVariable {
    std::string name;
    BlueprintPinType type = BlueprintPinType::Float;
    std::string defaultValue = "0";
};

struct BlueprintNode {
    uint32_t id = 0;
    std::string typeId;
    float x = 0.0f;
    float y = 0.0f;
    std::unordered_map<std::string, std::string> pinDefaults;
    std::string variableName;
};

struct BlueprintLink {
    uint32_t id = 0;
    uint32_t fromNode = 0;
    std::string fromPin;
    uint32_t toNode = 0;
    std::string toPin;
};

struct BlueprintCompileResult {
    bool ok = false;
    std::string luaCode;
    std::vector<std::string> errors;
    std::vector<std::string> warnings;
};

class BlueprintGraph {
public:
    std::string name = "NewBlueprint";
    std::vector<BlueprintVariable> variables;
    std::vector<BlueprintNode> nodes;
    std::vector<BlueprintLink> links;
    uint32_t nextNodeId = 1;
    uint32_t nextLinkId = 1;

    static const std::vector<BlueprintNodeDef>& NodeRegistry();
    static const BlueprintNodeDef* FindNodeDef(const std::string& typeId);
    static bool ArePinTypesCompatible(BlueprintPinType outType, BlueprintPinType inType);
    static BlueprintGraph CreateStarterGraph(const std::string& bpName);

    BlueprintNode* FindNode(uint32_t id);
    const BlueprintNode* FindNode(uint32_t id) const;
    const BlueprintVariable* FindVariable(const std::string& varName) const;
    std::vector<BlueprintPinDef> ResolvePins(const BlueprintNode& node) const;

    uint32_t AddNode(const std::string& typeId, float x, float y, const std::string& varName = {});
    void RemoveNode(uint32_t nodeId);
    bool AddLink(uint32_t fromNode, const std::string& fromPin, uint32_t toNode, const std::string& toPin, std::string* outErr = nullptr);
    void RemoveLink(uint32_t linkId);
    void BreakPinLinks(uint32_t nodeId, const std::string& pinName);

    std::string SaveToJson() const;
    bool LoadFromJson(const std::string& json, std::string& outError);
    bool SaveToFile(const std::string& path, std::string& outError) const;
    bool LoadFromFileOrPak(const std::string& path, std::string& outError);

    BlueprintCompileResult CompileToLua() const;
};

} // namespace Pi
