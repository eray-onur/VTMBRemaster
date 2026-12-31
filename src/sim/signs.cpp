// Signs the player reads (docs/scripting/signs.md): game_sign, a pop-up the
// map opens (the tutorial's lessons), and prop_sign, a model the player
// uses (notes, newspapers, bus-stop maps). Each shows a vdata/signs file in
// the game's sign window; the player reading one is "using" it, as
// vampire.dll's players use an entity (+0x1040), and stops by closing it.

#include "classes.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/vfs/game_filesystem.hpp"

namespace openbl::sim {

namespace {

constexpr float kPropUseRadius = 12.0f; // As props.cpp's.

class SignEntity : public Entity {
public:
    using Entity::Entity;
    // The player's use of it begins and ends (CBasePlayer 0x10167d70 and
    // 0x10167fd0 call the entity's own).
    virtual void begin_use(World& world, EntityId player) = 0;
    virtual void end_use(World& world, EntityId player) = 0;

protected:
    // The file the window shows: a NewspaperData's first "Sign" block
    // whose "dependency" (Python) holds names its own, else the file
    // itself (CPropSign::LoadSignData 0x10212200, CGameSign's 0x10212da0).
    std::string resolve(World& world, const std::string& file) const {
        const vfs::GameFileSystem* files = world.files();
        if (!files || file.empty()) {
            return file;
        }
        const auto data = files->read(formats::normalize_game_path(file));
        if (!data) {
            return file;
        }
        const auto doc = formats::parse_keyvalues(
            std::string_view(reinterpret_cast<const char*>(data->data()), data->size()), {.escaped_quotes = true});
        for (const formats::KvNode& root : doc.roots) {
            for (const formats::KvNode& b : root.children) {
                if (!b.is_block || !iequals(b.key, "Sign")) {
                    continue;
                }
                const formats::KvNode* dependency = b.find("dependency");
                const formats::KvNode* filename = b.find("filename");
                if (dependency && filename &&
                    world.check_script(dependency->value, {id(), kNoEntity}).value_or(false)) {
                    return filename->value;
                }
            }
        }
        return file;
    }
};

// game_sign (CGameSign, vampire.dll; datadesc 0x105ab994): definition_file,
// fade_in and fade_out (0.5 s unless given), pause (1 unless given: the
// game stops while it is open). OpenWindow (0x102126c0) stops what the
// player was using and begins its use: OnUseBegin, the window opens.
// CloseWindow (0x10212790) ends its use if the player is reading it, as
// closing the window does: OnUseEnd, the window fades out, and the sign is
// gone unless spawnflag 4 keeps it (0x10212a30). Spawnflag 1: while the
// game runs, the attack button closes it from fade_in + 2 s after it opened
// (0x10212c00). Spawnflag 2 leaves the player free while it is open;
// otherwise the player is held (OpenBL: the program stops the player's
// moves and actions while any sign is open). ChangeFile names another file.
class GameSign final : public SignEntity {
public:
    GameSign(EntityId id, formats::BspEntityPairs kv) : SignEntity(id, std::move(kv)) {
        file_ = std::string(value("definition_file"));
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (iequals(name, "OpenWindow")) {
            const Player* p = world.player();
            if (p) {
                world.begin_sign_use(id(), p->id());
            }
        } else if (iequals(name, "CloseWindow")) {
            if (world.sign_in_use() == id()) {
                world.stop_sign_use();
            }
        } else if (iequals(name, "ChangeFile")) {
            file_ = std::string(parameter);
        } else {
            return Entity::input(world, name, parameter, activator, caller);
        }
        return true;
    }
    void begin_use(World& world, EntityId player) override {
        fire_output(world, "OnUseBegin", player);
        World::SignRequest r;
        r.sign = id();
        r.show = true;
        r.file = resolve(world, file_);
        r.fade = fade_in();
        r.pause = value("pause").empty() || number("pause") != 0;
        if (spawnflags() & 1) {
            r.close_on_attack_after = fade_in() + 2.0f;
        }
        world.request_sign(std::move(r));
    }
    void end_use(World& world, EntityId player) override {
        fire_output(world, "OnUseEnd", player);
        World::SignRequest r;
        r.sign = id();
        r.fade = value("fade_out").empty() ? 0.5f : static_cast<float>(number("fade_out"));
        world.request_sign(std::move(r));
        if (!(spawnflags() & 4)) {
            world.remove(id());
        }
    }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_value(out, "file", file_);
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        file_ = std::string(formats::value_of(in, "file"));
    }

private:
    float fade_in() const { return value("fade_in").empty() ? 0.5f : static_cast<float>(number("fade_in")); }
    std::string file_;
};

// prop_sign (CPropSign, datadesc 0x105ab844): a model the player uses to
// read definition_file (use_icon, 18 unless given). Used (0x10211db0):
// OnReadBegin, the window opens over 0.5 s, the game running unless
// "pause" 1. Any button pressed then closes it (0x10211e00): OnReadEnd, the
// window fades out over 0.5 s (0x10211e70). ChangeFile names another file.
// (It fires no OnUseBegin or OnUseEnd.)
class PropSign final : public SignEntity {
public:
    PropSign(EntityId id, formats::BspEntityPairs kv) : SignEntity(id, std::move(kv)) {
        file_ = std::string(value("definition_file"));
    }
    float use_radius() const override { return kPropUseRadius; }
    bool can_use() const override { return !hidden(); }
    bool use(World& world, EntityId activator) override {
        if (!can_use() || !world.player() || activator != world.player()->id()) {
            return false;
        }
        world.begin_sign_use(id(), activator);
        return true;
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (iequals(name, "ChangeFile")) {
            file_ = std::string(parameter);
            return true;
        }
        return Entity::input(world, name, parameter, activator, caller);
    }
    void begin_use(World& world, EntityId player) override {
        World::SignRequest r;
        r.sign = id();
        r.show = true;
        r.file = resolve(world, file_);
        r.pause = number("pause") != 0;
        r.close_on_press = true;
        world.request_sign(std::move(r));
        fire_output(world, "OnReadBegin", player);
    }
    void end_use(World& world, EntityId player) override {
        World::SignRequest r;
        r.sign = id();
        world.request_sign(std::move(r));
        fire_output(world, "OnReadEnd", player);
    }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_value(out, "file", file_);
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        file_ = std::string(formats::value_of(in, "file"));
    }

private:
    std::string file_;
};

} // namespace

void World::begin_sign_use(EntityId sign, EntityId player) {
    // The player stops what they were using first (0x102126c0).
    if (sign_in_use_ != kNoEntity) {
        stop_sign_use();
    }
    auto* s = dynamic_cast<SignEntity*>(entity(sign));
    if (!s || s->removed()) {
        return;
    }
    sign_in_use_ = sign;
    s->begin_use(*this, player);
}

void World::stop_sign_use() {
    const EntityId sign = std::exchange(sign_in_use_, kNoEntity);
    auto* s = dynamic_cast<SignEntity*>(entity(sign));
    if (s && !s->removed()) {
        s->end_use(*this, player_ ? player_->id() : kNoEntity);
    }
}

void add_sign_classes(EntityClasses& classes) {
    classes["game_sign"] = make<GameSign>();
    classes["prop_sign"] = make<PropSign>();
}

} // namespace openbl::sim
