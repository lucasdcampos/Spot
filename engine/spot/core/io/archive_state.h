#pragma once

// Engine-internal: the JSON behind an Archive. Public headers never include it, so the JSON library stays private.

#include "spot/core/io/archive.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Spot::Detail {

struct ArchiveState;

// Saves and loads entity references, which the scene remaps as it loads copies of entities. Without one, an
// archive writes and reads them as plain numbers.
class EntityReferenceCodec {
public:
    virtual ~EntityReferenceCodec() = default;

    virtual void Field(ArchiveState& state, std::string_view name, EntityId& value) const = 0;
};

struct ArchiveState {
    bool loading = false;
    // The node fields are read from or written to is the last one.
    std::vector<nlohmann::json*> nodes;
    // A service supplied by the caller, without depending on its layer.
    void* context = nullptr;
    const std::type_info* contextType = nullptr;
    const EntityReferenceCodec* entities = nullptr;
};

// The named field of the current node, or the node itself for an empty name; null when loading finds none.
nlohmann::json* FindArchiveField(ArchiveState& state, std::string_view name);
nlohmann::json& AddArchiveField(ArchiveState& state, std::string_view name);
void WarnArchiveFieldType(std::string_view name, const char* expected);

// The document as the engine's files hold it: indented by two spaces, with invalid UTF-8 in names or values replaced
// rather than failing the whole save.
inline std::string DumpJson(const nlohmann::json& document) {
    return document.dump(2, ' ', false, nlohmann::json::error_handler_t::replace);
}

} // namespace Spot::Detail
