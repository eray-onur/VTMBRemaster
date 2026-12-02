#pragma once

// Where the simulation hands Python statements: the ones entity outputs carry
// (Bloodlines' seventh output field). script::PythonHost runs them in the
// game's Python 2.1 (docs/scripting/README.md); RecordingScriptHost keeps
// them for tests and tools.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::sim {

using EntityId = std::uint32_t;
constexpr EntityId kNoEntity = UINT32_MAX;

// What a statement runs for: the entity whose output fired it, and that
// output's activator.
struct ScriptContext {
    EntityId caller = kNoEntity;
    EntityId activator = kNoEntity;
};

class ScriptHost {
public:
    virtual ~ScriptHost() = default;
    virtual void run(std::string_view statement, const ScriptContext& context) = 0;
    // A Python expression's truth (logic_pythoncheck's python_script);
    // nullopt if it raised, or the host cannot evaluate.
    virtual std::optional<bool> check(std::string_view expression, const ScriptContext&) {
        (void)expression;
        return std::nullopt;
    }
};

class RecordingScriptHost final : public ScriptHost {
public:
    struct Call {
        std::string statement;
        ScriptContext context;
    };
    void run(std::string_view statement, const ScriptContext& context) override {
        calls.push_back({std::string(statement), context});
    }
    std::vector<Call> calls;
};

} // namespace openbl::sim
