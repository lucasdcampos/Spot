#pragma once

#include "spot/core/ids/asset_id.h"
#include "spot/core/ids/asset_type.h"
#include "spot/core/ids/entity_id.h"
#include "spot/core/math/color.h"
#include "spot/core/math/curve.h"
#include "spot/core/math/gradient.h"
#include "spot/core/math/quaternion.h"
#include "spot/core/math/vector.h"

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <typeinfo>
#include <vector>

namespace Spot {

class Archive;

namespace Detail {
struct ArchiveState;
} // namespace Detail

template <typename T>
concept ArchiveSerializable = requires(T& value, Archive& archive) { value.Serialize(archive); };

struct FieldOptions;

// ADL extension point so higher layers (e.g. AssetRef, ComponentRef) can serialize without core depending on them.
template <typename T>
concept ArchiveFieldExtension =
    requires(Archive& archive, std::string_view name, T& value, const FieldOptions& options) {
        SerializeField(archive, name, value, options);
    };

// Editor/network metadata for a field; ignored by file backends.
struct FieldOptions {
    float min = 0.0f;
    float max = 0.0f;
    float speed = 0.0f;
    // Stored in radians, displayed in degrees.
    bool angle = false;
    bool hdr = false;
    std::span<const std::string_view> enumNames = {};
    const char* tooltip = nullptr;
    bool readOnly = false;
    bool hidden = false;
    std::optional<AssetType> assetType = std::nullopt;
    bool layerMask = false;
    std::function<bool(EntityId)> entityFilter = {};
    // Quantized network bit width for floats; 0 sends full precision.
    int netBits = 0;
    std::string_view componentType = {};
};

class ArchiveBackend {
public:
    virtual ~ArchiveBackend() = default;

    virtual bool IsLoading() const = 0;

    virtual void Field(std::string_view name, bool& value, const FieldOptions& options) = 0;
    virtual void Field(std::string_view name, int& value, const FieldOptions& options) = 0;
    virtual void Field(std::string_view name, std::uint32_t& value, const FieldOptions& options) = 0;
    virtual void Field(std::string_view name, std::int64_t& value, const FieldOptions& options) = 0;
    virtual void Field(std::string_view name, std::uint64_t& value, const FieldOptions& options) = 0;
    virtual void Field(std::string_view name, float& value, const FieldOptions& options) = 0;
    virtual void Field(std::string_view name, double& value, const FieldOptions& options) = 0;
    virtual void Field(std::string_view name, std::string& value, const FieldOptions& options) = 0;
    virtual void Field(std::string_view name, Vector2& value, const FieldOptions& options) = 0;
    virtual void Field(std::string_view name, Vector3& value, const FieldOptions& options) = 0;
    virtual void Field(std::string_view name, Vector4& value, const FieldOptions& options) = 0;
    virtual void Field(std::string_view name, Quaternion& value, const FieldOptions& options) = 0;
    virtual void Field(std::string_view name, Color& value, const FieldOptions& options) = 0;
    virtual void Field(std::string_view name, EntityId& value, const FieldOptions& options) = 0;
    virtual void Field(std::string_view name, AssetId& value, std::optional<AssetType> type,
                       const FieldOptions& options) = 0;
    virtual void EnumField(std::string_view name, std::int64_t& value, const FieldOptions& options) {
        Field(name, value, options);
    }

    virtual void CurveField(std::string_view name, Curve& value, const FieldOptions& options);
    virtual void GradientField(std::string_view name, Gradient& value, const FieldOptions& options);

    // If BeginObject/BeginArray returns false, the matching End* is not called.
    virtual bool BeginObject(std::string_view name, const FieldOptions& options) = 0;
    virtual void EndObject() = 0;
    virtual bool BeginArray(std::string_view name, std::size_t& size, const FieldOptions& options) = 0;
    virtual void BeginElement(std::size_t index) = 0;
    virtual void EndElement() = 0;
    virtual void EndArray() = 0;

    // Type-erased service lookup for ArchiveFieldExtension implementations.
    virtual void* GetContext(const std::type_info& /*type*/) const { return nullptr; }
};

class Archive {
public:
    explicit Archive(ArchiveBackend& backend) : m_backend(&backend) {}
    explicit Archive(Detail::ArchiveState& state);
    ~Archive();

    Archive(const Archive&) = delete;
    Archive& operator=(const Archive&) = delete;

    bool IsLoading() const { return m_backend->IsLoading(); }
    bool IsSaving() const { return !IsLoading(); }

    void Field(std::string_view name, bool& value, const FieldOptions& options = {});
    void Field(std::string_view name, int& value, const FieldOptions& options = {});
    void Field(std::string_view name, std::uint32_t& value, const FieldOptions& options = {});
    void Field(std::string_view name, std::int64_t& value, const FieldOptions& options = {});
    void Field(std::string_view name, std::uint64_t& value, const FieldOptions& options = {});
    void Field(std::string_view name, float& value, const FieldOptions& options = {});
    void Field(std::string_view name, double& value, const FieldOptions& options = {});
    void Field(std::string_view name, std::string& value, const FieldOptions& options = {});
    void Field(std::string_view name, Vector2& value, const FieldOptions& options = {});
    void Field(std::string_view name, Vector3& value, const FieldOptions& options = {});
    void Field(std::string_view name, Vector4& value, const FieldOptions& options = {});
    void Field(std::string_view name, Quaternion& value, const FieldOptions& options = {});
    void Field(std::string_view name, Color& value, const FieldOptions& options = {});
    void Field(std::string_view name, Curve& value, const FieldOptions& options = {});
    void Field(std::string_view name, Gradient& value, const FieldOptions& options = {});
    void Field(std::string_view name, EntityId& value, const FieldOptions& options = {});
    void Field(std::string_view name, AssetId& value, const FieldOptions& options = {});

    template <typename T>
        requires std::is_enum_v<T>
    void Field(std::string_view name, T& value, const FieldOptions& options = {}) {
        auto underlying = static_cast<std::int64_t>(value);
        m_backend->EnumField(name, underlying, options);
        value = static_cast<T>(underlying);
    }

    template <ArchiveFieldExtension T>
    void Field(std::string_view name, T& value, const FieldOptions& options = {}) {
        SerializeField(*this, name, value, options);
    }

    template <ArchiveSerializable T>
    void Field(std::string_view name, T& value, const FieldOptions& options = {}) {
        if (m_backend->BeginObject(name, options)) {
            value.Serialize(*this);
            m_backend->EndObject();
        }
    }

    template <typename T>
    void Field(std::string_view name, std::vector<T>& values, const FieldOptions& options = {}) {
        std::size_t size = values.size();
        if (!m_backend->BeginArray(name, size, options)) {
            return;
        }
        if (IsLoading()) {
            values.resize(size);
        }
        for (std::size_t i = 0; i < values.size(); ++i) {
            m_backend->BeginElement(i);
            Field({}, values[i]);
            m_backend->EndElement();
        }
        m_backend->EndArray();
    }

    template <typename T>
    T* GetContext() const {
        return static_cast<T*>(m_backend->GetContext(typeid(T)));
    }

private:
    std::unique_ptr<ArchiveBackend> m_ownedBackend;
    ArchiveBackend* m_backend;
};

namespace Detail {

template <typename... Fields>
void SerializeFields(Archive& archive, std::string_view names, Fields&... fields) {
    const auto next = [&names] {
        const std::size_t comma = names.find(',');
        std::string_view name = names.substr(0, comma);
        names = comma == std::string_view::npos ? std::string_view() : names.substr(comma + 1);
        constexpr std::string_view Space = " \t\r\n";
        const std::size_t first = name.find_first_not_of(Space);
        name.remove_prefix(first == std::string_view::npos ? name.size() : first);
        name.remove_suffix(name.size() - (name.find_last_not_of(Space) + 1));
        return name;
    };
    (archive.Field(next(), fields), ...);
}

} // namespace Detail

} // namespace Spot

#define SPOT_FIELDS(...)                                                                                               \
    void Serialize(::Spot::Archive& archive) override {                                                                \
        ::Spot::Detail::SerializeFields(archive, #__VA_ARGS__, __VA_ARGS__);                                           \
    }
