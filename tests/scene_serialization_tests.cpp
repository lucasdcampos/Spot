#include "log_capture.h"

#include <spot.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using Spot::Entity;
using Spot::EntityId;
using Spot::Scene;

namespace {

enum class Team { Red, Blue };

struct Waypoint {
    Spot::Vector2 position;
    float wait = 0.0f;

    void Serialize(Spot::Archive& archive) {
        archive.Field("position", position);
        archive.Field("wait", wait);
    }

    friend bool operator==(const Waypoint&, const Waypoint&) = default;
};

// Uses every kind of field the archive supports.
class Everything final : public Spot::Component {
public:
    bool flag = false;
    int count = 0;
    std::uint32_t mask = 0;
    std::int64_t big = 0;
    std::uint64_t huge = 0;
    float speed = 0.0f;
    double precise = 0.0;
    std::string label;
    Spot::Vector2 v2;
    Spot::Vector3 v3;
    Spot::Vector4 v4;
    Spot::Quaternion rotation;
    Spot::Color color;
    Team team = Team::Red;
    EntityId target = EntityId::Invalid;
    Waypoint home;
    std::vector<Waypoint> route;
    std::vector<std::string> names;
    int starts = 0;

protected:
    void OnStart() override { ++starts; }

    void Serialize(Spot::Archive& archive) override {
        archive.Field("flag", flag);
        archive.Field("count", count);
        archive.Field("mask", mask);
        archive.Field("big", big);
        archive.Field("huge", huge);
        archive.Field("speed", speed);
        archive.Field("precise", precise);
        archive.Field("label", label);
        archive.Field("v2", v2);
        archive.Field("v3", v3);
        archive.Field("v4", v4);
        archive.Field("rotation", rotation);
        archive.Field("color", color);
        archive.Field("team", team);
        archive.Field("target", target);
        archive.Field("home", home);
        archive.Field("route", route);
        archive.Field("names", names);
    }
};

class Speed final : public Spot::Component {
public:
    float value = 1.0f;

protected:
    void Serialize(Spot::Archive& archive) override { archive.Field("value", value); }
};

class Unregistered final : public Spot::Component {};

// Saves its fields without a Serialize() of its own.
class Listed final : public Spot::Component {
public:
    float speed = 5.0f;
    int health = 100;
    Spot::Vector3 home = {};
    std::vector<std::string> tags;

    SPOT_FIELDS(speed, health, home, tags)
};

void RegisterTestComponents() {
    Spot::RegisterComponent<Everything>("Everything");
    Spot::RegisterComponent<Speed>("Speed");
    Spot::RegisterComponent<Listed>("Listed");
}

} // namespace

TEST_CASE("Components register under a name", "[scene][serialization]") {
    RegisterTestComponents();

    CHECK(Spot::IsComponentRegistered<Speed>());
    CHECK_FALSE(Spot::IsComponentRegistered<Unregistered>());
}

TEST_CASE("Scenes save and load entities, hierarchy and components", "[scene][serialization]") {
    RegisterTestComponents();

    Scene original;
    Entity& player = original.CreateEntity("Player");
    player.AddTag("Player");
    player.AddTag("Hero");
    player.GetTransform().SetPosition({1.0f, 2.0f, 3.0f});
    player.GetTransform().SetRotation2D(0.5f);
    player.GetTransform().SetScale({2.0f, 2.0f, 1.0f});
    Entity& sword = player.CreateChild("Sword");
    sword.SetActive(false);
    Entity& enemy = original.CreateEntity("Enemy");

    auto& saved = player.AddComponent<Everything>();
    saved.flag = true;
    saved.count = -7;
    saved.mask = 0xF0F0u;
    saved.big = -5'000'000'000;
    saved.huge = 9'000'000'000'000'000'000u;
    saved.speed = 2.5f;
    saved.precise = 0.1;
    saved.label = "café";
    saved.v2 = {1.0f, 2.0f};
    saved.v3 = {3.0f, 4.0f, 5.0f};
    saved.v4 = {6.0f, 7.0f, 8.0f, 9.0f};
    saved.rotation = Spot::Quaternion::FromAxisAngle({0.0f, 1.0f, 0.0f}, 1.0f);
    saved.color = {0.1f, 0.2f, 0.3f, 0.4f};
    saved.team = Team::Blue;
    saved.target = enemy.GetId();
    saved.home = {{10.0f, 20.0f}, 1.5f};
    saved.route = {{{1.0f, 1.0f}, 0.0f}, {{2.0f, 2.0f}, 3.0f}};
    saved.names = {"a", "b"};
    sword.AddComponent<Speed>().value = 4.0f;
    sword.GetComponent<Speed>()->SetEnabled(false);

    const std::string text = original.SaveToString();

    Scene loaded;
    REQUIRE(loaded.LoadFromString(text));
    REQUIRE(loaded.GetEntityCount() == 3);

    Entity* loadedPlayer = loaded.FindEntity("Player");
    Entity* loadedSword = loaded.FindEntity("Sword");
    Entity* loadedEnemy = loaded.FindEntity("Enemy");
    REQUIRE(loadedPlayer);
    REQUIRE(loadedSword);
    REQUIRE(loadedEnemy);

    CHECK(loadedPlayer->HasTag("Player"));
    CHECK(loadedPlayer->HasTag("Hero"));
    CHECK(loadedSword->GetParent() == loadedPlayer);
    CHECK_FALSE(loadedSword->IsActiveSelf());
    CHECK(loadedPlayer->GetTransform().GetPosition() == Spot::Vector3{1.0f, 2.0f, 3.0f});
    CHECK(loadedPlayer->GetTransform().GetRotation() == player.GetTransform().GetRotation());
    CHECK(loadedPlayer->GetTransform().GetScale() == Spot::Vector3{2.0f, 2.0f, 1.0f});

    const auto* everything = loadedPlayer->GetComponent<Everything>();
    REQUIRE(everything);
    CHECK(everything->flag);
    CHECK(everything->count == -7);
    CHECK(everything->mask == 0xF0F0u);
    CHECK(everything->big == -5'000'000'000);
    CHECK(everything->huge == 9'000'000'000'000'000'000u);
    CHECK(everything->speed == 2.5f);
    CHECK(everything->precise == 0.1);
    CHECK(everything->label == "café");
    CHECK(everything->v2 == saved.v2);
    CHECK(everything->v3 == saved.v3);
    CHECK(everything->v4 == saved.v4);
    CHECK(everything->rotation == saved.rotation);
    CHECK(everything->color == saved.color);
    CHECK(everything->team == Team::Blue);
    CHECK(everything->home == saved.home);
    CHECK(everything->route == saved.route);
    CHECK(everything->names == saved.names);
    // References between saved entities point to the loaded copies.
    CHECK(everything->target == loadedEnemy->GetId());
    CHECK(everything->target != enemy.GetId());

    const auto* speed = loadedSword->GetComponent<Speed>();
    REQUIRE(speed);
    CHECK(speed->value == 4.0f);
    CHECK_FALSE(speed->IsEnabled());

    // Loaded components start on the next update, like any new component.
    CHECK(everything->starts == 0);
    loaded.Update(0.016f);
    CHECK(everything->starts == 1);
}

TEST_CASE("Sprites and cameras save and load", "[scene][serialization]") {
    Scene scene;
    auto& sprite = scene.CreateEntity("Sprite").AddComponent<Spot::SpriteRenderer>();
    sprite.SetColor(Spot::Color{0.5f, 0.25f, 1.0f, 0.75f});
    sprite.SetSize({3.0f, 2.0f});
    sprite.SetFlippedX(true);
    sprite.SetOrder(-4);
    auto& camera = scene.CreateEntity("Camera").AddComponent<Spot::Camera>();
    camera.SetProjection(Spot::CameraProjection::Orthographic);
    camera.SetOrthographicSize(12.0f);
    camera.SetFarPlane(80.0f);

    Scene loaded;
    REQUIRE(loaded.LoadFromString(scene.SaveToString()));
    const auto* loadedSprite = loaded.FindEntity("Sprite")->GetComponent<Spot::SpriteRenderer>();
    REQUIRE(loadedSprite);
    CHECK(loadedSprite->GetColor() == sprite.GetColor());
    CHECK(loadedSprite->GetSize() == Spot::Vector2{3.0f, 2.0f});
    CHECK(loadedSprite->IsFlippedX());
    CHECK_FALSE(loadedSprite->IsFlippedY());
    CHECK(loadedSprite->GetOrder() == -4);
    const auto* loadedCamera = loaded.FindEntity("Camera")->GetComponent<Spot::Camera>();
    REQUIRE(loadedCamera);
    CHECK(loadedCamera->GetProjection() == Spot::CameraProjection::Orthographic);
    CHECK(loadedCamera->GetOrthographicSize() == 12.0f);
    CHECK(loadedCamera->GetFarPlane() == 80.0f);
}

TEST_CASE("Saved scenes are readable JSON", "[scene][serialization]") {
    RegisterTestComponents();
    Scene scene;
    scene.CreateEntity("Player").AddComponent<Speed>().value = 3.0f;

    const std::string text = scene.SaveToString();

    CHECK_THAT(text, Catch::Matchers::ContainsSubstring("\"format\": \"spot-scene\""));
    CHECK_THAT(text, Catch::Matchers::ContainsSubstring("\"name\": \"Player\""));
    CHECK_THAT(text, Catch::Matchers::ContainsSubstring("\"type\": \"Speed\""));
    CHECK_THAT(text, Catch::Matchers::ContainsSubstring("\"value\": 3.0"));
}

TEST_CASE("Missing fields keep their defaults and wrong ones are skipped", "[scene][serialization]") {
    RegisterTestComponents();
    auto capture = std::make_shared<Spot::Tests::CaptureSink>();
    const Spot::Tests::ScopedSinks sinks({capture});

    Scene scene;
    REQUIRE(scene.LoadFromString(R"({
        "format": "spot-scene",
        "version": 1,
        "entities": [
            {"name": "Bare"},
            {"name": "Odd", "position": "here", "components": [
                {"type": "Speed", "data": {"value": "fast"}},
                {"type": "Missing"}
            ]}
        ]
    })"));

    Entity* bare = scene.FindEntity("Bare");
    REQUIRE(bare);
    CHECK(bare->IsActiveSelf());
    CHECK(bare->GetTransform().GetScale() == Spot::Vector3{1.0f, 1.0f, 1.0f});
    CHECK(bare->GetParent() == nullptr);

    Entity* odd = scene.FindEntity("Odd");
    REQUIRE(odd);
    CHECK(odd->GetTransform().GetPosition() == Spot::Vector3{});
    REQUIRE(odd->GetComponent<Speed>());
    CHECK(odd->GetComponent<Speed>()->value == 1.0f);
    // Games skip the unknown component.
    CHECK(odd->GetComponents<Spot::Component>().size() == 1);
    CHECK_FALSE(odd->GetComponent<Spot::MissingComponent>());

    std::vector<std::string> warnings;
    for (const auto& record : capture->GetRecords()) {
        if (record.level == Spot::LogLevel::Warning) {
            warnings.push_back(record.message);
        }
    }
    REQUIRE(warnings.size() == 3);
    CHECK_THAT(warnings[0], Catch::Matchers::ContainsSubstring("'position'"));
    CHECK_THAT(warnings[1], Catch::Matchers::ContainsSubstring("'value'"));
    CHECK_THAT(warnings[2], Catch::Matchers::ContainsSubstring("'Missing'"));
    CHECK_THAT(warnings[2], Catch::Matchers::ContainsSubstring("skipped"));
}

TEST_CASE("Invalid scene text loads nothing", "[scene][serialization]") {
    auto capture = std::make_shared<Spot::Tests::CaptureSink>();
    const Spot::Tests::ScopedSinks sinks({capture});
    Scene scene;

    CHECK_FALSE(scene.LoadFromString("not json"));
    CHECK_FALSE(scene.LoadFromString(R"({"format": "something else", "entities": []})"));
    CHECK_FALSE(scene.LoadFromString(R"({"format": "spot-scene", "version": 99, "entities": []})"));
    CHECK_FALSE(scene.LoadFromString(R"({"format": "spot-scene", "version": 1, "entities": [1, 2]})"));
    CHECK_FALSE(scene.LoadFromString(R"({"format": 3, "version": "1"})"));

    CHECK(scene.GetEntityCount() == 0);
    CHECK(capture->GetRecords().size() == 5);
}

TEST_CASE("Unregistered components are left out with a warning", "[scene][serialization]") {
    RegisterTestComponents();
    auto capture = std::make_shared<Spot::Tests::CaptureSink>();
    const Spot::Tests::ScopedSinks sinks({capture});

    Scene scene;
    Entity& entity = scene.CreateEntity("Thing");
    entity.AddComponent<Unregistered>();
    entity.AddComponent<Speed>();

    Scene loaded;
    REQUIRE(loaded.LoadFromString(scene.SaveToString()));

    Entity* thing = loaded.FindEntity("Thing");
    REQUIRE(thing);
    CHECK(thing->HasComponent<Speed>());
    CHECK_FALSE(thing->HasComponent<Unregistered>());
    REQUIRE(capture->GetRecords().size() == 1);
    CHECK_THAT(capture->GetRecords()[0].message, Catch::Matchers::ContainsSubstring("not registered"));
}

TEST_CASE("A saved entity loads as many copies as needed", "[scene][serialization]") {
    RegisterTestComponents();
    Scene scene;
    Entity& parent = scene.CreateEntity("Parent");
    Entity& turret = parent.CreateChild("Turret");
    turret.CreateChild("Barrel").AddComponent<Speed>().value = 9.0f;
    turret.GetTransform().SetPosition({5.0f, 0.0f, 0.0f});

    const std::string text = turret.SaveToString();
    REQUIRE(scene.LoadFromString(text));
    REQUIRE(scene.LoadFromString(text));

    // The copies are roots, since their parent was not saved with them.
    std::vector<Entity*> turrets;
    for (Entity* root : scene.GetRootEntities()) {
        if (root->GetName() == "Turret") {
            turrets.push_back(root);
        }
    }
    REQUIRE(turrets.size() == 2);
    CHECK(turrets[0] != turrets[1]);
    for (Entity* copy : turrets) {
        CHECK(copy->GetTransform().GetPosition() == Spot::Vector3{5.0f, 0.0f, 0.0f});
        Entity* barrel = copy->FindChild("Barrel");
        REQUIRE(barrel);
        CHECK(barrel->GetComponent<Speed>()->value == 9.0f);
    }
}

TEST_CASE("Components of unknown types keep their data for tools that save them again", "[scene][serialization]") {
    const Spot::Tests::ScopedSinks sinks({});
    const std::string text = R"({"format": "spot-scene", "version": 1, "entities": [
        {"name": "Holder", "components": [{"type": "FromAGame", "enabled": false, "data": {"speed": 4.5}}]}
    ]})";
    Scene game;
    REQUIRE(game.LoadFromString(text));
    CHECK_FALSE(game.FindEntity("Holder")->GetComponent<Spot::MissingComponent>());
    Scene scene;
    REQUIRE(scene.Instantiate(text, {.keepUnknownComponents = true}).size() == 1);

    const std::string saved = scene.SaveToString();

    CHECK_THAT(saved, Catch::Matchers::ContainsSubstring("\"type\": \"FromAGame\""));
    CHECK_THAT(saved, Catch::Matchers::ContainsSubstring("\"speed\": 4.5"));
    const auto* missing = scene.FindEntity("Holder")->GetComponent<Spot::MissingComponent>();
    REQUIRE(missing);
    CHECK_FALSE(missing->IsEnabled());
    CHECK(Spot::GetComponentTypeName(*missing) == "FromAGame");
}

TEST_CASE("Instantiated entities go under a parent at a place among its children", "[scene][serialization]") {
    RegisterTestComponents();
    Scene scene;
    Entity& holder = scene.CreateEntity("Holder");
    holder.CreateChild("Existing A");
    holder.CreateChild("Existing B");
    Entity& template1 = scene.CreateEntity("One");
    template1.CreateChild("Inner");
    Entity& template2 = scene.CreateEntity("Two");
    Entity* const saved[] = {&template1, &template2};
    const std::string text = scene.SaveEntitiesToString(saved);

    const auto roots = scene.Instantiate(text, {.parent = &holder, .siblingIndex = 1});

    REQUIRE(roots.size() == 2);
    CHECK(roots[0]->GetName() == "One");
    CHECK(roots[0]->FindChild("Inner"));
    CHECK(roots[0]->GetId() != template1.GetId());
    std::vector<std::string> children;
    for (const Entity* child : holder.GetChildren()) {
        children.push_back(child->GetName());
    }
    CHECK(children == std::vector<std::string>{"Existing A", "One", "Two", "Existing B"});
    CHECK(scene.Instantiate("not a scene").empty());
}

TEST_CASE("Saving several entities saves those below others once", "[scene][serialization]") {
    Scene scene;
    Entity& parent = scene.CreateEntity("Parent");
    Entity& child = parent.CreateChild("Child");
    Entity* const both[] = {&child, &parent};

    Scene loaded;
    REQUIRE(loaded.LoadFromString(scene.SaveEntitiesToString(both)));

    CHECK(loaded.GetEntityCount() == 2);
    REQUIRE(loaded.FindEntity("Child"));
    CHECK(loaded.FindEntity("Child")->GetParent() == loaded.FindEntity("Parent"));
}

TEST_CASE("Instantiating can bring entities back with their ids and outside references", "[scene][serialization]") {
    RegisterTestComponents();
    Scene scene;
    Entity& target = scene.CreateEntity("Target");
    Entity& pointer = scene.CreateEntity("Pointer");
    pointer.AddComponent<Everything>().target = target.GetId();
    const EntityId pointerId = pointer.GetId();
    Entity* const saved[] = {&pointer};
    const std::string text = scene.SaveEntitiesToString(saved);
    pointer.Destroy();
    REQUIRE_FALSE(scene.GetEntity(pointerId));

    const auto restored = scene.Instantiate(text, {.keepIds = true, .keepExternalReferences = true});

    REQUIRE(restored.size() == 1);
    CHECK(restored[0]->GetId() == pointerId);
    CHECK(scene.GetEntity(pointerId) == restored[0]);
    CHECK(restored[0]->GetComponent<Everything>()->target == target.GetId());
    // Ids already in use get new ones, and new entities never reuse restored ids.
    const auto copy = scene.Instantiate(text, {.keepIds = true});
    REQUIRE(copy.size() == 1);
    CHECK(copy[0]->GetId() != pointerId);
    CHECK(copy[0]->GetComponent<Everything>()->target == EntityId::Invalid);
    CHECK(static_cast<std::uint64_t>(scene.CreateEntity().GetId()) > static_cast<std::uint64_t>(pointerId));
}

TEST_CASE("Components save to text and load back into the same or a new component", "[scene][serialization]") {
    RegisterTestComponents();
    Scene scene;
    Entity& entity = scene.CreateEntity();
    auto& speed = entity.AddComponent<Speed>();
    speed.value = 7.0f;
    speed.SetEnabled(false);
    const std::string text = Spot::SaveComponentToString(speed);
    CHECK_THAT(text, Catch::Matchers::ContainsSubstring("\"Speed\""));

    speed.value = 1.0f;
    speed.SetEnabled(true);
    REQUIRE(Spot::LoadComponentFromString(speed, text));
    CHECK(speed.value == 7.0f);
    CHECK_FALSE(speed.IsEnabled());

    Spot::Component* added = Spot::AddComponentFromString(entity, text, 0);
    REQUIRE(added);
    CHECK(entity.GetComponentIndex(*added) == 0);
    CHECK(dynamic_cast<Speed*>(added)->value == 7.0f);

    const Spot::Tests::ScopedSinks sinks({});
    auto& other = entity.AddComponent<Everything>();
    CHECK_FALSE(Spot::LoadComponentFromString(other, text));
    CHECK_FALSE(Spot::LoadComponentFromString(speed, "{"));
    CHECK_FALSE(Spot::AddComponentFromString(entity, "[]"));
    CHECK(Spot::SaveComponentToString(entity.AddComponent<Unregistered>()).empty());
}

TEST_CASE("The registry lists, creates and forgets component types", "[scene][serialization]") {
    RegisterTestComponents();
    Spot::RegisterComponent<Unregistered>("Temporary");

    const auto names = Spot::GetComponentTypeNames();
    CHECK(std::ranges::is_sorted(names));
    CHECK(std::ranges::find(names, "MeshRenderer") != names.end());
    CHECK(std::ranges::find(names, "Temporary") != names.end());
    const auto created = Spot::CreateComponent("Speed");
    REQUIRE(created);
    CHECK(Spot::GetComponentTypeName(*created) == "Speed");

    Spot::UnregisterComponent("Temporary");
    CHECK_FALSE(Spot::IsComponentRegistered<Unregistered>());
    CHECK_FALSE(Spot::CreateComponent("Temporary"));
    CHECK(Spot::GetComponentTypeName(*Spot::CreateComponent("Speed")) == "Speed");
}

TEST_CASE("Loaded components are told to validate their fields", "[scene][serialization]") {
    class Validated final : public Spot::Component {
    public:
        float value = 0.0f;
        int validations = 0;

    protected:
        void Serialize(Spot::Archive& archive) override { archive.Field("value", value); }

        void OnValidate() override { ++validations; }
    };

    Spot::RegisterComponent<Validated>("Validated");
    Scene scene;
    Entity& entity = scene.CreateEntity();
    auto& component = entity.AddComponent<Validated>();
    component.value = 2.0f;
    const std::string text = Spot::SaveComponentToString(component);

    REQUIRE(Spot::LoadComponentFromString(component, text));
    CHECK(component.validations == 1);
    auto* added = dynamic_cast<Validated*>(Spot::AddComponentFromString(entity, text));
    REQUIRE(added);
    CHECK(added->validations == 1);
    Spot::UnregisterComponent("Validated");
}

namespace {

// Lists the fields it sees, as "name:kind", and gives some new values, as an inspector would after edits.
class RecordingBackend final : public Spot::ArchiveBackend {
public:
    std::vector<std::string> fields;
    std::vector<Spot::FieldOptions> options;
    std::vector<std::pair<std::string, Spot::AssetType>> assetTypes;

    bool IsLoading() const override { return true; }

    void Field(std::string_view name, bool& value, const Spot::FieldOptions& o) override {
        Record(name, "bool", o);
        value = true;
    }

    void Field(std::string_view name, int& value, const Spot::FieldOptions& o) override {
        Record(name, "int", o);
        value = 42;
    }

    void Field(std::string_view name, std::uint32_t&, const Spot::FieldOptions& o) override { Record(name, "u32", o); }

    void Field(std::string_view name, std::int64_t&, const Spot::FieldOptions& o) override { Record(name, "i64", o); }

    void Field(std::string_view name, std::uint64_t&, const Spot::FieldOptions& o) override { Record(name, "u64", o); }

    void Field(std::string_view name, float& value, const Spot::FieldOptions& o) override {
        Record(name, "float", o);
        value = 2.5f;
    }

    void Field(std::string_view name, double&, const Spot::FieldOptions& o) override { Record(name, "double", o); }

    void Field(std::string_view name, std::string& value, const Spot::FieldOptions& o) override {
        Record(name, "string", o);
        value = "edited";
    }

    void Field(std::string_view name, Spot::Vector2&, const Spot::FieldOptions& o) override { Record(name, "vec2", o); }

    void Field(std::string_view name, Spot::Vector3&, const Spot::FieldOptions& o) override { Record(name, "vec3", o); }

    void Field(std::string_view name, Spot::Vector4&, const Spot::FieldOptions& o) override { Record(name, "vec4", o); }

    void Field(std::string_view name, Spot::Quaternion&, const Spot::FieldOptions& o) override {
        Record(name, "quat", o);
    }

    void Field(std::string_view name, Spot::Color&, const Spot::FieldOptions& o) override { Record(name, "color", o); }

    void Field(std::string_view name, EntityId&, const Spot::FieldOptions& o) override { Record(name, "entity", o); }

    void Field(std::string_view name, Spot::AssetId&, std::optional<Spot::AssetType> type,
               const Spot::FieldOptions& o) override {
        Record(name, "asset", o);
        if (type) {
            assetTypes.emplace_back(name, *type);
        }
    }

    void EnumField(std::string_view name, std::int64_t& value, const Spot::FieldOptions& o) override {
        Record(name, "enum", o);
        value = 1;
    }

    bool BeginObject(std::string_view name, const Spot::FieldOptions& o) override {
        Record(name, "{", o);
        return true;
    }

    void EndObject() override { fields.push_back("}"); }

    bool BeginArray(std::string_view name, std::size_t& size, const Spot::FieldOptions& o) override {
        Record(name, "[", o);
        size = 2;
        return true;
    }

    void BeginElement(std::size_t index) override { fields.push_back(std::to_string(index)); }

    void EndElement() override {}

    void EndArray() override { fields.push_back("]"); }

private:
    void Record(std::string_view name, const char* kind, const Spot::FieldOptions& o) {
        fields.push_back(std::string(name) + ":" + kind);
        options.push_back(o);
    }
};

class Annotated final : public Spot::Component {
public:
    float speed = 1.0f;
    Team team = Team::Red;
    std::vector<Waypoint> route;
    std::string label;

protected:
    void Serialize(Spot::Archive& archive) override {
        static constexpr std::array<std::string_view, 2> TeamNames{"Red", "Blue"};
        archive.Field("speed", speed, {.min = 0.0f, .max = 10.0f, .tooltip = "Units per second"});
        archive.Field("team", team, {.enumNames = TeamNames});
        archive.Field("route", route);
        archive.Field("label", label, {.readOnly = true});
    }
};

} // namespace

TEST_CASE("Archives hand fields and their options to any backend, which can change them", "[scene][serialization]") {
    Spot::RegisterComponent<Annotated>("Annotated");
    Scene scene;
    auto& component = scene.CreateEntity().AddComponent<Annotated>();
    RecordingBackend backend;
    Spot::Archive archive(backend);

    Spot::SerializeComponent(component, archive);

    CHECK(backend.fields == std::vector<std::string>{"speed:float", "team:enum", "route:[", "0", ":{", "position:vec2",
                                                     "wait:float", "}", "1", ":{", "position:vec2", "wait:float", "}",
                                                     "]", "label:string"});
    CHECK(backend.options[0].max == 10.0f);
    CHECK(std::string(backend.options[0].tooltip) == "Units per second");
    REQUIRE(backend.options[1].enumNames.size() == 2);
    CHECK(backend.options[1].enumNames[1] == "Blue");
    CHECK(backend.options.back().readOnly);
    CHECK(component.speed == 2.5f);
    CHECK(component.team == Team::Blue);
    CHECK(component.route.size() == 2);
    CHECK(component.label == "edited");

    // Asset references tell the backend which type of asset they take.
    auto& renderer = scene.CreateEntity().AddComponent<Spot::MeshRenderer>();
    RecordingBackend rendererBackend;
    Spot::Archive rendererArchive(rendererBackend);
    Spot::SerializeComponent(renderer, rendererArchive);
    CHECK(std::ranges::find(rendererBackend.assetTypes, std::pair{std::string("mesh"), Spot::AssetType::Mesh}) !=
          rendererBackend.assetTypes.end());
    CHECK(
        std::ranges::find(rendererBackend.assetTypes, std::pair{std::string("material"), Spot::AssetType::Material}) !=
        rendererBackend.assetTypes.end());
    Spot::UnregisterComponent("Annotated");
}

TEST_CASE("Scenes save to and load from files", "[scene][serialization]") {
    RegisterTestComponents();
    const auto path = std::filesystem::temp_directory_path() / "spot_scene_test.json";

    Scene scene;
    scene.CreateEntity("Saved").AddComponent<Speed>().value = 6.0f;
    REQUIRE(scene.SaveToFile(path));

    Scene loaded;
    REQUIRE(loaded.LoadFromFile(path));
    std::filesystem::remove(path);
    REQUIRE(loaded.FindEntity("Saved"));
    CHECK(loaded.FindEntity("Saved")->GetComponent<Speed>()->value == 6.0f);

    auto capture = std::make_shared<Spot::Tests::CaptureSink>();
    const Spot::Tests::ScopedSinks sinks({capture});
    CHECK_FALSE(loaded.LoadFromFile(path));
}

TEST_CASE("Fields listed with SPOT_FIELDS save and load under their names", "[scene][serialization]") {
    RegisterTestComponents();
    Scene scene;
    Listed& listed = scene.CreateEntity("Hero").AddComponent<Listed>();
    listed.speed = 7.5f;
    listed.health = 42;
    listed.home = {1.0f, 2.0f, 3.0f};
    listed.tags = {"brave", "tall"};
    const std::string text = scene.SaveToString();
    CHECK_THAT(text, Catch::Matchers::ContainsSubstring("\"speed\": 7.5"));
    CHECK_THAT(text, Catch::Matchers::ContainsSubstring("\"health\": 42"));
    CHECK_THAT(text, Catch::Matchers::ContainsSubstring("\"tags\""));

    Scene loaded;
    REQUIRE(loaded.LoadFromString(text));
    const auto* copy = loaded.FindEntity("Hero")->GetComponent<Listed>();
    REQUIRE(copy != nullptr);
    CHECK(copy->speed == 7.5f);
    CHECK(copy->health == 42);
    CHECK(copy->home == Spot::Vector3{1.0f, 2.0f, 3.0f});
    CHECK(copy->tags == std::vector<std::string>{"brave", "tall"});
}

TEST_CASE("Unregistered components of a load are reported once per type", "[scene][serialization]") {
    RegisterTestComponents();
    auto capture = std::make_shared<Spot::Tests::CaptureSink>();
    const Spot::Tests::ScopedSinks sinks({capture});

    Scene scene;
    for (const auto* name : {"Crate", "Crate", "Barrel", "Cone", "Ball", "Plank"}) {
        scene.CreateEntity(name).AddComponent<Speed>();
    }
    // As a game's types appear while its code is not loaded.
    std::string text = scene.SaveToString();
    for (auto found = text.find("\"Speed\""); found != std::string::npos; found = text.find("\"Speed\"")) {
        text.replace(found, 7, "\"Gone\"");
    }
    Scene loaded;
    REQUIRE(loaded.LoadFromString(text));
    REQUIRE(capture->GetRecords().size() == 1);
    const auto& message = capture->GetRecords()[0].message;
    CHECK_THAT(message, Catch::Matchers::StartsWith("6 components of type"));
    CHECK_THAT(message, Catch::Matchers::ContainsSubstring("not registered"));
    CHECK_THAT(message, Catch::Matchers::EndsWith("(on 'Crate', 'Barrel', 'Cone' and 2 more)"));
}
