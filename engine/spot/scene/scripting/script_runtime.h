#pragma once

#include "spot/assets/script_source.h"
#include "spot/scene/scripting/script_bindings.h"

#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Spot {

using ScriptSourceLoader =
    std::function<std::optional<ScriptSource>(std::string_view request, std::string_view importer)>;

// Self-time/instructions/allocations for one script function (excluding callees).
struct ScriptFunctionProfile {
    std::string name;
    std::string sourceName;
    std::size_t line = 0;
    std::uint64_t calls = 0;
    std::uint64_t instructions = 0;
    std::uint64_t allocations = 0;
    std::chrono::nanoseconds time{};
};

struct ScriptDebugFrame {
    std::string function;
    std::string sourceName;
    std::size_t line = 0;
    std::vector<std::pair<std::string, std::string>> locals;
};
struct ScriptBreak {
    std::vector<ScriptDebugFrame> frames;
};
using ScriptBreakHandler = std::function<void(const ScriptBreak& stop)>;

// Wraps re-entrant calls into a runtime so they run with the owning component's scene context.
using ScriptInvocationScope = std::function<void(const std::function<void()>& call)>;

class ScriptRuntime {
public:
    virtual ~ScriptRuntime() = default;
    virtual void BindLibrary(std::string_view name, const ScriptObjectRef& library) = 0;
    virtual void SetSourceLoader(ScriptSourceLoader loader) = 0;
    // Queried after Initialize() so dynamic languages can discover functions by executing their module.
    virtual bool HasFunction(std::string_view name) const = 0;
    virtual void ValidateFunction(std::string_view name, std::size_t parameterCount) const = 0;
    virtual void Initialize() = 0;
    virtual void Call(std::string_view name, std::span<const ScriptValue> arguments = {}) = 0;
    virtual ScriptObjectRef GetObject() { return nullptr; }
    virtual ScriptObjectRef CreateCoroutine(const ScriptObjectRef& /*function*/) { return nullptr; }
    // Captures runtime-independent values preserved across hot reload.
    virtual std::vector<std::pair<std::string, ScriptValue>> CaptureState() { return {}; }
    virtual void SetBreakpoints(const std::map<std::string, std::vector<std::size_t>>& /*breakpoints*/) {}
    virtual void SetProfiling(bool /*enabled*/) {}
    virtual std::vector<ScriptFunctionProfile> TakeProfile() { return {}; }

    void SetInvocationScope(ScriptInvocationScope scope) { m_invocationScope = std::move(scope); }
    void RunInvocation(const std::function<void()>& call) const {
        if (m_invocationScope) {
            m_invocationScope(call);
        } else {
            call();
        }
    }

private:
    ScriptInvocationScope m_invocationScope;
};

using ScriptRuntimeFactory =
    std::function<std::unique_ptr<ScriptRuntime>(std::string_view source, std::string_view sourceName)>;

struct ScriptExport {
    std::string name;
    ScriptValue value;
};
// One-based line and column (0 if unavailable).
struct ScriptDiagnostic {
    std::size_t line = 0;
    std::size_t column = 0;
    std::string message;
};
using ScriptSyntaxChecker =
    std::function<std::optional<ScriptDiagnostic>(std::string_view source, std::string_view sourceName)>;
using ScriptExportReader =
    std::function<std::vector<ScriptExport>(std::string_view source, std::string_view sourceName)>;

// Case-insensitive names/extensions. Re-registering replaces the language and clears its export reader/syntax checker.
void RegisterScriptLanguage(std::string name, std::vector<std::string> extensions, ScriptRuntimeFactory factory);
void UnregisterScriptLanguage(std::string_view name);
void SetScriptExportReader(std::string_view language, ScriptExportReader reader);
void SetScriptSyntaxChecker(std::string_view language, ScriptSyntaxChecker checker);
std::optional<ScriptDiagnostic> CheckScriptSyntax(std::string_view language, std::string_view source,
                                                  std::string_view sourceName);
std::vector<ScriptExport> GetScriptExports(std::string_view language, std::string_view source,
                                           std::string_view sourceName);
// Throws on unknown language or extension.
std::string GetScriptLanguageForSource(std::string_view sourceName);
std::unique_ptr<ScriptRuntime> CreateScriptRuntime(std::string_view language, std::string_view source,
                                                   std::string_view sourceName);

// Per-instruction script profiling (off by default due to overhead).
void SetScriptProfiling(bool enabled);
bool IsScriptProfiling();
std::vector<ScriptFunctionProfile> GetScriptProfile();
void ResetScriptProfile();

// One-based line breakpoints; hits invoke the break handler and continue without blocking the frame.
void SetScriptBreakpoints(std::string sourceName, std::vector<std::size_t> lines);
std::vector<std::size_t> GetScriptBreakpoints(std::string_view sourceName);
void SetScriptBreakHandler(ScriptBreakHandler handler);

namespace Detail {
void AddScriptProfile(std::span<const ScriptFunctionProfile> profile);
std::uint64_t GetScriptDebugRevision();
std::map<std::string, std::vector<std::size_t>> GetAllScriptBreakpoints();
void ReportScriptBreak(const ScriptBreak& stop);
} // namespace Detail

using ScriptLibraryFactory = std::function<ScriptObjectRef()>;
void RegisterScriptLibrary(std::string name, ScriptLibraryFactory factory);
void UnregisterScriptLibrary(std::string_view name);

namespace Detail {
void BindRegisteredScriptLibraries(ScriptRuntime& runtime);
std::string ResolveScriptModulePath(std::string_view request, std::string_view defaultExtension,
                                    bool allowDotSeparators = false);
void WriteScriptLog(std::string_view loggerName, std::string_view message);
} // namespace Detail

} // namespace Spot
