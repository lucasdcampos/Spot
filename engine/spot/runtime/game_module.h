#pragma once

#include "spot/runtime/module.h"

#include <concepts>
#include <memory>

#if defined(_WIN32)
#define SPOT_MODULE_EXPORT extern "C" __declspec(dllexport)
#define SPOT_MODULE_LOCAL
#else
#define SPOT_MODULE_EXPORT extern "C" __attribute__((visibility("default")))
// Each module keeps its own, even where shared libraries share the symbols they all define.
#define SPOT_MODULE_LOCAL __attribute__((visibility("hidden")))
#endif

#define SPOT_MODULE_CONCAT_INNER(a, b) a##b
#define SPOT_MODULE_CONCAT(a, b) SPOT_MODULE_CONCAT_INNER(a, b)

// Declares the game's module entry point once in a game translation unit (defaults to GameCodeModule).
#define SPOT_GAME_MODULE(...)                                                                                          \
    SPOT_MODULE_LOCAL ::Spot::Detail::ModuleRegistration* ::Spot::Detail::moduleRegistrations = nullptr;               \
    void ::Spot::RegisterGameComponents() {                                                                            \
        ::Spot::Detail::RunModuleRegistrations(::Spot::Detail::moduleRegistrations);                                   \
    }                                                                                                                  \
    std::unique_ptr<::Spot::Module> Spot::CreateGameModule() {                                                         \
        return std::make_unique<::Spot::Detail::GameModuleType<__VA_ARGS__>::Type>();                                  \
    }                                                                                                                  \
    SPOT_MODULE_EXPORT ::Spot::Module* SpotCreateGameModule() {                                                        \
        return ::Spot::CreateGameModule().release();                                                                   \
    }

#define SPOT_COMPONENT(type)                                                                                           \
    static const ::Spot::Detail::ModuleRegistration SPOT_MODULE_CONCAT(spotComponentRegistration, __LINE__)(           \
        [] { ::Spot::RegisterComponent<type>(#type); })

namespace Spot {

SPOT_MODULE_LOCAL void RegisterGameComponents();
std::unique_ptr<Module> CreateGameModule();

class GameCodeModule : public Module {
protected:
    void OnStart() override { RegisterGameComponents(); }
};

namespace Detail {

struct ModuleRegistration;
extern SPOT_MODULE_LOCAL ModuleRegistration* moduleRegistrations;

struct ModuleRegistration {
    using Function = void (*)();

    // Links into the module-local intrusive list during static initialization, before the module starts.
    explicit ModuleRegistration(Function registration) : function(registration), next(moduleRegistrations) {
        moduleRegistrations = this;
    }

    Function function;
    const ModuleRegistration* next;
};

inline void RunModuleRegistrations(const ModuleRegistration* registration) {
    for (; registration; registration = registration->next) {
        registration->function();
    }
}

template <typename T = GameCodeModule>
struct GameModuleType {
    static_assert(std::derived_from<T, Module>, "SPOT_GAME_MODULE names a Module");
    using Type = T;
};

void StartModule(Module& module);
void StopModule(Module& module);

inline void LoadGameCode() {
    const std::unique_ptr<Module> module = CreateGameModule();
    StartModule(*module);
    StopModule(*module);
}

} // namespace Detail

} // namespace Spot
