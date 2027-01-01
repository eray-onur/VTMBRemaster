// Things the player uses: door knobs, buttons, switches, radios and items lying about.

#include "classes.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/filters.hpp"

#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/sound.hpp"
#include "openbl/sim/terminal_state.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <array>

namespace openbl::sim {

namespace {

// Small props used from close by (the use ray passes within this of them).
constexpr float kPropUseRadius = 12.0f;

// Locks (docs/scripting/locks.md): prop_doorknob and prop_doorknob_electronic
// (using an open one uses the door it is parented to), prop_padlock and
// item_container_lock; vampire.dll's CBaseLockableEnt on CBaseVampireSkillEntity.
// One with a "difficulty" starts locked (0x102259e0). Used locked: its key
// ("key_name") carried opens it (Key_Used; "delete_key" takes the key,
// Key_Removed); else, unless it "requires_key" (every electronic knob
// does), with lockpicks carried
// (item_g_lockpick; else Need_Lockpicks) the player picks it for
// (5 - Lockpicking / 4) / Celerity's rate seconds (0x1020aea0), then
// Lockpicking at least its difficulty opens it (OnSkillSuccess,
// Lockpicking_Skill_Success), else not (OnSkillAttemptCycle,
// Lockpicking_Skill_Too_Low). Use pressed again meanwhile stops the attempt
// unrolled, as does the lock opening some other way. OnUseBegin as the
// attempt begins, OnUseEnd as it ends. Lock and Unlock.
class Lock final : public Entity {
public:
    Lock(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
        state_ = number("difficulty") != 0 ? kLocked : kOpen;
    }
    float use_radius() const override { return kPropUseRadius; }
    bool can_use() const override { return !door_knob() || parent() != kNoEntity; }
    // A container's lock is never seen, only its container: its spawn
    // (CItemContainerLock, 0x102264f0) sets EF_NODRAW (m_fEffects |= 0x40),
    // and its ScriptUnhide (CBaseEntity's, 0x100a8990) only undoes a
    // ScriptHide, putting back the effects saved then, EF_NODRAW with them.
    // All 21 in the maps name padlock1.mdl, whose attachments still place
    // the picking camera and the player.
    bool drawn() const override { return classname() != "item_container_lock"; }
    // Its own state (0x10224100: m_LastRoll under 3); the door it is on goes
    // by this one, not the other way round (CBaseDoor's, 0x100eec70).
    bool is_locked(const World&) const override { return state_ < kOpen; }
    bool use(World& world, EntityId activator) override {
        Player* player = world.player();
        if (!player || activator != player->id() || !player->character()) {
            return open_door(world, activator);
        }
        if (picking_) {
            // Used again while picking it, wherever the player looks
            // (World::use): the attempt stops, with no roll (PlayerUse,
            // 0x10167850: the lock in use takes the press, its slot 0xb0
            // says yes, and 0x10167fd0 ends the attempt).
            end_picking(world, false);
            return true;
        }
        fire_output(world, "OnUseBegin", activator);
        bool used = false;
        Character& c = *player->character();
        if (state_ >= kOpen) {
            used = open_door(world, activator);
        } else if (has_key(c)) {
            use_key(world, *player);
            used = true;
        } else if (requires_key()) {
            world.play_sound(id(), std::string(value("locksnd")));
        } else if (!has_lockpicks(c)) {
            world.play_sound(id(), std::string(value("locksnd")));
            world.infobar("Need_Lockpicks", 15);
        } else {
            begin_picking(world, *player);
            return true; // OnUseEnd as the attempt ends (end_picking).
        }
        fire_output(world, "OnUseEnd", activator);
        return used;
    }
    void think(World& world) override {
        Player* player = world.player();
        if (!picking_ || !player || !player->character()) {
            end_picking(world, false);
            return;
        }
        // No longer for picking: the attempt stops, with no roll. PlayerUse
        // asks the lock each frame (0x101678e5, its CanBegin 0x10224ae0):
        // opened meanwhile (its Unlock), or neither its key nor lockpicks
        // carried any more.
        if (Character& c = *player->character(); state_ >= kOpen || !(has_key(c) || has_lockpicks(c))) {
            end_picking(world, false);
            return;
        }
        // Gone from it: put back in front of it (the player's skill use,
        // 0x10167e00, asks the lock to place them again, 0x10224440, when
        // farther than its use distance, 80; OpenBL measures from the eyes).
        const formats::Vec3 at = position(), eye = player->eye();
        const float dx = at[0] - eye[0], dy = at[1] - eye[1], dz = at[2] - eye[2];
        if (dx * dx + dy * dy + dz * dz > kReach * kReach) {
            place_player(world, *player);
        }
        const Character& c = *player->character();
        const int skill = c.trait("Intrusion").value_or(0), difficulty = static_cast<int>(number("difficulty"));
        if (world.time() < picking_->until) {
            send_bar(world, World::kBarLockpick | World::kBarShown, skill);
            set_next_think(world.time() + 0.05);
            return;
        }
        // The roll (0x10224fa0; CBaseVampireSkillEntity's, 0x1020b090):
        // OnSkillAttemptCycle whatever comes of it, then OnSkillSuccess or
        // OnSkillFail (its Success and Fail, 0x1020b270 and 0x1020b2f0; a
        // botch, OnSkillBotch, needs dice, which no skill entity rolls).
        fire_output(world, "OnSkillAttemptCycle", player->id());
        if (skill >= difficulty) {
            state_ = kOpen;
            fire_output(world, "OnSkillSuccess", player->id());
            world.criminal_act(1, -1, "LockPick"); // 0x1017e900
            // With the lock's difficulty, as the other (0x10225006).
            world.infobar("Lockpicking_Skill_Success", 75, std::to_string(difficulty));
        } else {
            fire_output(world, "OnSkillFail", player->id());
            world.infobar("Lockpicking_Skill_Too_Low", 24, std::to_string(difficulty));
        }
        end_picking(world, true);
    }
    std::optional<float> lock_progress(const World& world) const override {
        if (!picking_) {
            return std::nullopt;
        }
        const double total = picking_->until - picking_->from;
        return total <= 0 ? 1.0f : static_cast<float>(std::clamp((world.time() - picking_->from) / total, 0.0, 1.0));
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (iequals(name, "Lock")) {
            state_ = kLocked;
        } else if (iequals(name, "Unlock")) {
            state_ = kOpen;
        } else {
            return Entity::input(world, name, parameter, activator, caller);
        }
        return true;
    }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_number(out, "lock_state", state_);
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        state_ = static_cast<int>(formats::number_of(in, "lock_state", state_));
    }

private:
    // The lock's states (m_LastRoll): open from 3.
    static constexpr int kLocked = 1, kOpen = 3;
    // m_bRequiresKey (+0x815): an electronic knob's spawn sets it whatever
    // the map says (0x102262f0), so only its key opens one.
    bool requires_key() const {
        return number("requires_key") != 0 || iequals(classname(), "prop_doorknob_electronic");
    }
    static constexpr std::string_view kLockpick = "item_g_lockpick";
    // How far the player may stray while picking (the lock's use distance, 80).
    static constexpr float kReach = 80;

    bool door_knob() const { return classname().starts_with("prop_doorknob"); }
    bool has_key(Character& c) const {
        const std::string key(value("key_name"));
        const auto it = c.items.find(key);
        return !key.empty() && it != c.items.end() && it->second > 0;
    }
    static bool has_lockpicks(const Character& c) {
        const auto it = c.items.find(std::string(kLockpick));
        return it != c.items.end() && it->second > 0;
    }
    bool open_door(World& world, EntityId activator) {
        Entity* door = door_knob() ? world.entity(parent()) : nullptr;
        return door && !door->removed() && door->use(world, activator);
    }
    // The key (0x10224950): open, the key perhaps taken, and the door opened.
    void use_key(World& world, Player& player) {
        Character& c = *player.character();
        const std::string key(value("key_name"));
        std::string name = key;
        if (const Rules* rules = world.rules()) {
            if (const auto def = rules->item_defs.find(key);
                def != rules->item_defs.end() && !def->second.print_name.empty()) {
                name = def->second.print_name;
            }
        }
        world.infobar("Key_Used", 19, name);
        state_ = kOpen;
        if (number("delete_key") != 0) {
            world.infobar("Key_Removed", 20, name);
            if (--c.items[key] <= 0) {
                c.items.erase(key);
            }
        }
        open_door(world, player.id());
    }
    void begin_picking(World& world, Player& player) {
        const Character& c = *player.character();
        const float rate = std::max(celerity_rate(c), 0.01f);
        const double seconds = std::max(0.0, (5.0 - 0.25 * c.trait("Intrusion").value_or(0)) / rate);
        picking_ = Picking{world.time(), world.time() + seconds};
        world.set_lockpicking(id());
        fire_output(world, "OnSkillAttemptBegin", player.id());
        place_player(world, player);
        send_bar(world, World::kBarLockpick | World::kBarShown, c.trait("Intrusion").value_or(0));
        set_next_think(world.time() + 0.05);
    }
    // The attempt over, rolled or stopped (CBasePlayer's 0x10167fd0 asking
    // the lock, 0x10225140; then the lock's own message, 0x102252f0): the
    // bar told to go, at the percent the attempt reached, "Success" on it if
    // the lock is now open; the lockpick put away; OnUseEnd (the skill
    // entity's end of use, 0x1020adc0, as its begin, 0x1020acb0, fired
    // OnUseBegin).
    void end_picking(World& world, bool rolled) {
        if (!picking_) {
            return;
        }
        const Player* player = world.player();
        const int skill = player && player->character() ? player->character()->trait("Intrusion").value_or(0) : 0;
        int flags = World::kBarLockpick | World::kBarHidden;
        if (rolled && state_ >= kOpen) {
            flags |= World::kBarSuccess;
        }
        send_bar(world, flags, skill);
        picking_.reset();
        if (world.lockpicking() == id()) {
            world.set_lockpicking(kNoEntity);
        }
        fire_output(world, "OnUseEnd", player ? player->id() : kNoEntity);
    }
    // The bar's message (0x102252f0): its flags, how far the attempt is
    // (100 - 100 x the time left over the whole, truncated), the lock's
    // difficulty and the player's Lockpicking.
    void send_bar(World& world, int flags, int skill) const {
        World::ProgressBarMessage m;
        m.flags = flags;
        if (picking_) {
            const double total = picking_->until - picking_->from;
            const double left = std::max(picking_->until - world.time(), 0.0);
            m.percent = total <= 0 ? 100 : static_cast<int>(std::clamp(100.0 - 100.0 * left / total, 0.0, 100.0));
        } else {
            m.percent = 100;
        }
        m.difficulty = static_cast<int>(number("difficulty"));
        m.skill = skill;
        world.send_progress_bar(m);
    }
    // The player put in front of the lock to pick it (0x10224440): the spot
    // 31 units out from the lock along its model's camera_position less its
    // camera_target (level), ground found under it within 1024 units, and
    // the player swept there from where they stand, facing the lock. A spot
    // in something solid or over nothing leaves the player where they are
    // (the original says so on the console). A lock whose model has no such
    // attachments: World::lock_view.
    void place_player(World& world, Player& player) const {
        const auto view = world.lock_view(id());
        if (!view) {
            return;
        }
        float ax = view->from[0] - view->to[0], ay = view->from[1] - view->to[1];
        const float len = std::sqrt(ax * ax + ay * ay);
        if (len <= 0.0f) {
            return;
        }
        ax /= len;
        ay /= len;
        const formats::Vec3 at = position();
        const formats::Vec3 spot{at[0] + 31.0f * ax, at[1] + 31.0f * ay, at[2]};
        const Trace down = world.trace(spot, {spot[0], spot[1], spot[2] - 1024.0f}, {}, {}, contents::PlayerSolid,
                                       player.id());
        if (down.start_solid || down.fraction >= 1.0f) {
            return;
        }
        const Trace sweep =
            world.trace(player.feet(), down.end, player.mins(), player.maxs(), contents::PlayerSolid, player.id());
        player.teleport(world, sweep.end);
        player.stop();
        player.turn_view(std::atan2(at[1] - player.feet()[1], at[0] - player.feet()[0]) * 57.2957795f);
    }

    struct Picking {
        double from = 0, until = 0;
    };
    int state_ = kOpen;
    std::optional<Picking> picking_;
};

// prop_hacking, prop_keypad: a computer or a keypad (docs/scripting/
// computers.md). Used, it asks the game to open its terminal
// (World::take_terminal_request): a computer's "hack_file", a keypad's
// passcode screen; "start_enabled" 0 (or Disable) keeps it off. OnUseBegin
// now, OnUseEnd when the player leaves it (the game fires it); a computer's
// commands fire OnTrigger0..7, a keypad's code OnCorrectPassword or
// OnIncorrectPassword. A keypad given its code is done with (CPropKeypad's
// use, 0x1021ddc0): the game sends it Solved. A computer keeps what its
// terminal was told (TerminalState): the game takes it as the player sits
// down and gives it back as they leave.
class Computer final : public Entity {
public:
    Computer(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
        enabled_ = value("start_enabled").empty() || number("start_enabled") != 0;
    }
    float use_radius() const override { return 24.0f; }
    bool can_use() const override { return enabled_ && !terminal_.solved && !hidden(); }
    bool use(World& world, EntityId activator) override {
        if (!can_use() || !world.player() || activator != world.player()->id()) {
            return false;
        }
        fire_output(world, "OnUseBegin", activator);
        world.request_terminal(id());
        return true;
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (iequals(name, "Enable")) {
            enabled_ = true;
        } else if (iequals(name, "Disable")) {
            enabled_ = false;
        } else if (iequals(name, "Use")) { // Source's InputUse, as if the player used it.
            return world.player() && use(world, world.player()->id());
        } else if (iequals(name, "Solved")) { // OpenBL's: the keypad's code given.
            terminal_.solved = true;
        } else {
            return Entity::input(world, name, parameter, activator, caller);
        }
        return true;
    }
    TerminalState* terminal_state() override { return &terminal_; }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_value(out, "enabled", enabled_ ? "1" : "0");
        formats::add_value(out, "solved", terminal_.solved ? "1" : "0");
        std::string unlocked, flags;
        for (const bool u : terminal_.unlocked) {
            unlocked += unlocked.empty() ? "" : " ";
            unlocked += u ? "1" : "0";
        }
        for (const int f : terminal_.email_flags) {
            flags += (flags.empty() ? "" : " ") + std::to_string(f);
        }
        formats::add_value(out, "unlocked", unlocked);
        formats::add_value(out, "email_unlocked", terminal_.email_unlocked ? "1" : "0");
        formats::add_value(out, "email_flags", flags);
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        enabled_ = formats::value_of(in, "enabled") != "0";
        terminal_ = {};
        terminal_.solved = formats::value_of(in, "solved") == "1";
        for (const std::string_view u : split_spaces(formats::value_of(in, "unlocked"))) {
            terminal_.unlocked.push_back(u == "1");
        }
        terminal_.email_unlocked = formats::value_of(in, "email_unlocked") == "1";
        for (const std::string_view f : split_spaces(formats::value_of(in, "email_flags"))) {
            terminal_.email_flags.push_back(std::atoi(std::string(f).c_str()));
        }
    }
    // An original save: m_bEnabled; a keypad's m_bIsUnlocked (done with); a
    // computer's m_bSubdirUnlocked (5 menus), m_bEmailUnlocked and
    // m_EmailFlags (128 emails). (A field all zero is not in the save.)
    void restore(World& world, const SavedFields& saved) override {
        Entity::restore(world, saved);
        const auto bytes = [&](std::string_view name) -> const std::vector<std::byte>* {
            const auto it = saved.find(name);
            return it == saved.end() ? nullptr : &it->second->data;
        };
        if (const auto* b = bytes("m_bEnabled"); b && !b->empty()) {
            enabled_ = (*b)[0] != std::byte{0};
        }
        terminal_ = {};
        if (const auto* b = bytes("m_bIsUnlocked"); b && !b->empty()) {
            terminal_.solved = (*b)[0] != std::byte{0};
        }
        if (const auto* b = bytes("m_bSubdirUnlocked")) {
            for (const std::byte c : *b) {
                terminal_.unlocked.push_back(c != std::byte{0});
            }
        }
        if (const auto* b = bytes("m_bEmailUnlocked"); b && !b->empty()) {
            terminal_.email_unlocked = (*b)[0] != std::byte{0};
        }
        if (const auto* b = bytes("m_EmailFlags")) {
            for (std::size_t i = 0; i + 4 <= b->size(); i += 4) {
                std::int32_t f = 0;
                std::memcpy(&f, b->data() + i, 4);
                terminal_.email_flags.push_back(f);
            }
        }
    }

private:
    static std::vector<std::string_view> split_spaces(std::string_view text) {
        std::vector<std::string_view> out;
        std::size_t at = 0;
        while (at < text.size()) {
            const std::size_t end = std::min(text.find(' ', at), text.size());
            if (end > at) {
                out.push_back(text.substr(at, end - at));
            }
            at = end + 1;
        }
        return out;
    }
    bool enabled_ = true;
    TerminalState terminal_;
};

// item_container, item_container_animated, item_container_one_item_filtered:
// things that hold items (vampire.dll's CItemContainer and its kinds;
// docs/scripting/containers.md): equip0..equip11 at the start. Used, a
// container whose item_container_lock (parented to it) is locked passes the
// use to the lock (picked or keyed: locks.md); else it opens (its
// soundgroup's "open", usable/openable/<group>, OnUseBegin) and the game
// shows its loot screen; the animated kind's lid plays its "open" and
// "close". The one-item kind (the temple's pedestals) holds at most one.
// SpawnItemInContainer (an item's classname), AddEntityToContainer (the
// items the parameter names, moved in: InputAddEntityToContainer,
// 0x10208e50; money keeps its amount) and DeleteItems. One with "health"
// breaks (docs/scripting/containers.md#breaking-them).
class Container final : public Entity {
public:
    Container(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
        for (int i = 0; i < 12; ++i) {
            if (const auto item = value("equip" + std::to_string(i)); !item.empty() && !iequals(item, "None")) {
                items_.emplace_back(item);
                cash_.push_back(0);
            }
        }
    }
    float use_radius() const override { return 24.0f; }
    bool can_use() const override { return !hidden(); }
    bool is_locked(const World& world) const override { return lock(world) != nullptr; }
    // While its lock holds, the lock stands for it (CItemContainer's virtual
    // 0x98, 0x10208bf0: m_hLockEnt while locked, else itself).
    EntityId use_entity(const World& world, EntityId) const override {
        const Entity* l = lock(world);
        return l ? l->id() : id();
    }
    bool use(World& world, EntityId activator) override {
        if (hidden() || !world.player() || activator != world.player()->id()) {
            return false;
        }
        if (Entity* l = lock(world)) {
            return l->use(world, activator);
        }
        sound(world, "open");
        play(world, "open");
        fire_output(world, "OnUseBegin", activator);
        world.request_loot(id());
        return true;
    }
    const std::vector<std::string>* contents() const override { return &items_; }
    void remove_item(World& world, std::string_view item) override {
        const auto it = std::find_if(items_.begin(), items_.end(), [&](const std::string& i) { return iequals(i, item); });
        if (it == items_.end()) {
            return;
        }
        if (const auto at = it - items_.begin(); at < static_cast<std::ptrdiff_t>(cash_.size())) {
            cash_.erase(cash_.begin() + at);
        }
        items_.erase(it);
        world.touch();
    }
    bool take_item(World& world, std::size_t index, EntityId taker) override {
        Player* player = world.player();
        Character* c = player ? player->character() : nullptr;
        if (index >= items_.size() || !c) {
            return false;
        }
        // Money moved in (the haven drawer's $100 envelope): its cash, as
        // its pickup gives it.
        if (index < cash_.size() && cash_[index] > 0) {
            c->money += cash_[index];
            player->infobar(world, "money_gained", std::to_string(cash_[index]));
            items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(index));
            cash_.erase(cash_.begin() + static_cast<std::ptrdiff_t>(index));
            fire_output(world, "OnItemRemove", taker);
            return true;
        }
        // A melee weapon they have already stays in it, with the notice.
        // (*OpenBL's:* where the original's goes, taken out before its pickup
        // turns it down, was not traced.)
        if (!c->can_carry_one_more(items_[index]) || world.refuse_second_weapon(items_[index])) {
            return false;
        }
        const std::string item = items_[index];
        items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(index));
        if (index < cash_.size()) {
            cash_.erase(cash_.begin() + static_cast<std::ptrdiff_t>(index));
        }
        // A gun in it is full (CBaseCombatWeapon::Spawn, 0x10250ce0).
        int rounds = -1;
        if (const Rules* rules = world.rules()) {
            if (const auto def = rules->item_defs.find(item); def != rules->item_defs.end()) {
                rounds = def->second.magazine;
            }
        }
        world.take_loot(item, rounds);
        fire_output(world, "OnItemRemove", taker);
        return true;
    }
    bool give_item(World& world, std::string_view item, EntityId giver) override {
        Player* player = world.player();
        Character* c = player ? player->character() : nullptr;
        const auto it = c ? c->items.find(std::string(item)) : decltype(c->items.end()){};
        if (!c || it == c->items.end() || it->second <= 0 || (one_item() && !items_.empty())) {
            return false;
        }
        if (--it->second <= 0) {
            c->items.erase(it);
        }
        items_.emplace_back(item);
        cash_.push_back(0);
        fire_output(world, "OnItemInsert", giver);
        return true;
    }
    void close_container(World& world, EntityId activator) override {
        sound(world, "close");
        play(world, "close");
        fire_output(world, "OnUseEnd", activator);
    }
    // Breaking (CItemContainer's OnTakeDamage, 0x10209c50): one spawned
    // with "health" takes damage (m_takedamage, and the breakables' flag
    // 0x20000000, 0x10209605), the points off its health whole
    // (CVDmg_t::GetDmg), and breaks at none left (0x10209b20): its
    // "dmgmodel" for its model, its lock gone (m_hLockEnt removed), OnBreak;
    // it takes no more. Still a container, now open to anyone.
    bool breakable() const override { return !broken_ && number("health") > 0; }
    bool take_damage(World& world, const Damage& d) override {
        if (!breakable()) {
            return false;
        }
        const int health = static_cast<int>(number("health") - d.points);
        set_value("health", std::to_string(health));
        world.touch();
        if (health <= 0) {
            break_open(world, d.attacker);
        }
        return true;
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (iequals(name, "SpawnItemInContainer")) {
            if (!parameter.empty()) {
                items_.emplace_back(parameter);
                cash_.push_back(0);
            }
        } else if (iequals(name, "AddEntityToContainer")) {
            for (const EntityId id : world.find_by_name(parameter)) {
                Entity* e = world.entity(id);
                if (!e || e->removed() || !e->classname().starts_with("item_")) {
                    continue;
                }
                items_.push_back(e->classname());
                cash_.push_back(e->classname().starts_with("item_m_") ? static_cast<int>(e->number("starting_money")) : 0);
                world.remove(id);
            }
            world.touch();
        } else if (iequals(name, "DeleteItems")) {
            items_.clear();
            cash_.clear();
        } else if (iequals(name, "Use")) { // Source's InputUse, as if the player used it.
            return world.player() && use(world, world.player()->id());
        } else {
            return Entity::input(world, name, parameter, activator, caller);
        }
        return true;
    }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        std::string all;
        for (const std::string& i : items_) {
            all += (all.empty() ? "" : " ") + i;
        }
        formats::add_value(out, "items", all);
        std::string cash;
        for (const int amount : cash_) {
            cash += (cash.empty() ? "" : " ") + std::to_string(amount);
        }
        formats::add_value(out, "cash", cash);
        if (broken_) {
            formats::add_value(out, "broken", "1");
        }
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        broken_ = formats::value_of(in, "broken") == "1";
        if (const formats::KvNode* n = in.find("items")) {
            items_.clear();
            std::size_t at = 0;
            const std::string& all = n->value;
            while (at < all.size()) {
                const std::size_t sp = std::min(all.find(' ', at), all.size());
                if (sp > at) {
                    items_.push_back(all.substr(at, sp - at));
                }
                at = sp + 1;
            }
            cash_.assign(items_.size(), 0);
            if (const formats::KvNode* m = in.find("cash")) {
                std::size_t k = 0, from = 0;
                const std::string& sums = m->value;
                while (from < sums.size() && k < cash_.size()) {
                    const std::size_t sp = std::min(sums.find(' ', from), sums.size());
                    cash_[k++] = std::atoi(sums.substr(from, sp - from).c_str());
                    from = sp + 1;
                }
            }
        }
    }

private:
    bool one_item() const { return classname() == "item_container_one_item_filtered"; }
    // Its lock, while it holds (CItemContainer's m_hLockEnt: the
    // item_container_lock parented to it).
    Entity* lock(const World& world) const {
        for (EntityId e = 0; e < world.entity_count(); ++e) {
            Entity* l = const_cast<World&>(world).entity(e);
            if (l && !l->removed() && l->parent() == id() && l->classname() == "item_container_lock" &&
                l->is_locked(world)) {
                return l;
            }
        }
        return nullptr;
    }
    void sound(World& world, std::string_view name) {
        if (const auto group = value("soundgroup"); !group.empty()) {
            world.play_sound(id(), world.scheme_sound("usable/openable/" + std::string(group), name));
        }
    }
    // The animated kind's lid (CItemContainerAnimated, 0x10209df0 and
    // 0x10209e10, as the loot screen opens and closes): the model's
    // sequence of that name, held at its end; one without it takes its
    // first sequence (0x10209e30: "%s no sequence named:%s").
    void play(World& world, std::string_view name) {
        if (classname() != "item_container_animated") {
            return;
        }
        const std::string model(value("model"));
        std::string sequence(name);
        if (!world.sequence_seconds(model, sequence)) {
            sequence = "#0";
        }
        set_animation(world, Animation{sequence, world.time(), world.sequence_seconds(model, sequence).value_or(0.0f),
                                       {}, world.sequence_loops(model, sequence)});
    }
    void break_open(World& world, EntityId attacker) {
        broken_ = true;
        // (Without one the original warns "Broken container %s has an
        // invalid break model!" and keeps its own.)
        if (const std::string model(value("dmgmodel")); !model.empty() && world.set_model(id(), model)) {
            set_animation(world, Animation{"#0", world.time(), 0.0f, {}, false});
        }
        for (EntityId e = 0; e < world.entity_count(); ++e) {
            const Entity* l = world.entity(e);
            if (l && !l->removed() && l->parent() == id() && l->classname() == "item_container_lock") {
                world.remove(e);
            }
        }
        fire_output(world, "OnBreak", attacker);
    }
    std::vector<std::string> items_;
    std::vector<int> cash_; // Parallel to items_: money moved in keeps its amount (0: none).
    bool broken_ = false;
};

// item_* (the item's class, as vdata/items names it): lying in the world,
// the player picks it up by using it (it joins their inventory) and it goes.
// OnPlayerPickup fires.
class ItemPickup final : public Entity {
public:
    using Entity::Entity;
    // Made while the map runs (dropped): a body (docs/scripting/physics.md#items).
    void spawn(World& world) override {
        Entity::spawn(world);
        if (created()) {
            world.add_prop_collision(id());
        }
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        if (value("loose") == "1") {
            world.add_prop_collision(id());
        }
    }
    // Pushed by what strikes it, as anything with a physics object is
    // (VPhysicsTakeDamage, 0x100a1580).
    bool take_damage(World& world, const Damage& d) override {
        world.physics().push_by_damage(world, id(), d.points, d.bits, d.from, d.attacker);
        return false;
    }
    // A bomb planted (a trigger_bomb_site's, "planted") stays where it is.
    bool planted() const { return value("planted") == "1"; }
    float use_radius() const override { return planted() ? 0.0f : 16.0f; }
    bool can_use() const override { return !hidden() && !planted(); }
    bool use(World& world, EntityId activator) override {
        Player* player = world.player();
        Character* c = player ? player->character() : nullptr;
        if (hidden() || planted() || !c) {
            return false;
        }
        // Money (item_m_*, its "starting_money"): cash, not an item
        // (vampire.dll's m_iCashAmount; Interface/InfoBar/Money_Gained.wav).
        const auto def = world.rules() ? world.rules()->item_defs.find(classname())
                                       : decltype(world.rules()->item_defs.end()){};
        // Gained, not added to what they carry (below).
        const auto carried = c->items.find(classname());
        const bool had = carried != c->items.end() && carried->second > 0;
        // A melee weapon they have already: refused, with "You already have
        // this weapon." (World::refuse_second_weapon).
        if (world.refuse_second_weapon(classname())) {
            return false;
        }
        const bool money = classname().starts_with("item_m_") && number("starting_money") > 0;
        if (money) {
            c->money += static_cast<int>(number("starting_money"));
            player->infobar(world, "money_gained", std::to_string(static_cast<int>(number("starting_money"))));
        } else if (world.rules() && def != world.rules()->item_defs.end() && keeps_rounds(def->second)) {
            // A gun, with its rounds: full, unless an NPC dropped it
            // ("rounds"). One the player has already gives them to their
            // ammunition (Character::take_gun, with GiveAmmo's sound); what
            // does not fit stays in it, where it lies.
            const int rounds = value("rounds").empty() ? def->second.magazine : static_cast<int>(number("rounds"));
            const Character::GunTaken taken = c->take_gun(classname(), rounds);
            if (!taken.kept) {
                if (taken.ammo > 0) {
                    world.play_sound(player->id(), "weapons/misc/ammo_pickup.wav");
                }
                if (taken.left > 0) {
                    set_value("rounds", std::to_string(taken.left));
                    world.touch();
                    return true;
                }
                fire_output(world, "OnPlayerPickup", activator);
                world.remove(id());
                return true;
            }
        } else {
            // A full stack takes no more: it stays where it lies (0x10173f90).
            if (!c->can_carry_one_more(classname())) {
                return false;
            }
            c->add_item(classname());
        }
        // Its "pickup" sound, from the player (the item goes now). The
        // original's pickup leaves before it for a second of a stack (a
        // blood pack: 0x10174092 grows the stack and returns), so that one
        // is silent there and fires no OnPlayerPickup (CBaseCombatWeapon's
        // 0x10252c10, which its callers run only when the pickup succeeds);
        // OpenBL's plays the sound and fires it.
        play_item_sound(world, classname(), "pickup", player->id());
        // An item new to them is told at the top centre, Item_Gained's
        // notice (0x10174245). A gun they own (its rounds taken) and money
        // leave the pickup before it.
        if (!had && !money) {
            world.item_gained(classname());
        }
        fire_output(world, "OnPlayerPickup", activator);
        world.remove(id());
        return true;
    }

};

// func_button (CBaseButton, vampire.dll: ButtonUse 0x100c9250, ButtonActivate
// 0x100c9560, TriggerAndWait 0x100c96a0, ButtonReturn 0x100c97c0,
// ButtonBackHome 0x100c98e0). Used while out, it fires OnPressed and goes in
// (OnIn), then comes back out (OnOut) after "wait" seconds, or at -1 stays
// in. Used while in, a toggle button (spawnflag 32: the havens' TVs, the
// Ventrue tower's lights) fires OnPressed and comes back out at once; any
// other does nothing. Going in it plays its soundgroup's switch "on", coming
// out its "off", unless spawnflag 8192; the "sounds" key is not read (only
// worldspawn's is, 0x1023b6b5). Spawnflag 2048 starts it locked: then it
// fires OnUseLocked. Lock and Unlock. Spawnflag 1024 makes it usable (Spawn,
// 0x100c8d60, ObjectCaps, 0x100c9670; the door_block brushes are not), 256 a
// thing to step on (ButtonTouch, 0x100c9430: the Chinese temple's traps):
// touched by the player while out it is pressed; locked, nothing at all
// happens. *OpenBL's:* it does not move, so it is
// never between in and out; a toggle button turned out early does not come
// out again when its wait runs out.
class FuncButton final : public Entity {
public:
    FuncButton(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
        locked_ = (spawnflags() & 2048) != 0;
    }
    bool can_use() const override { return (spawnflags() & 1024) != 0; }
    void player_touch(World& world, EntityId by, const formats::Vec3&) override {
        if ((spawnflags() & 256) != 0 && !in_ && !locked_ && !hidden()) {
            use(world, by);
        }
    }
    // "use_filter_name" (5 buttons: the theatre's camera mounts, the
    // Malkavian mansion's bookshelf): one the activator does not pass is as
    // good as locked for them (its locked sound and icon).
    bool refuses(World& world, EntityId activator) const {
        const std::string_view filter = value("use_filter_name");
        return !filter.empty() && !passes_filter(world, filter, activator);
    }
    bool use(World& world, EntityId activator) override {
        if (locked_ || refuses(world, activator)) {
            fire_output(world, "OnUseLocked", activator);
            world.play_sound(id(), std::string(value("locked_sound")));
            return true;
        }
        activator_ = activator;
        if (in_) {
            if ((spawnflags() & 32) != 0) {
                fire_output(world, "OnPressed", activator);
                come_out(world);
            }
            return true;
        }
        fire_output(world, "OnPressed", activator);
        in_ = true;
        switch_sound(world, "on");
        fire_output(world, "OnIn", activator);
        if (const float wait = number("wait", 1.0f); wait >= 0) {
            set_next_think(world.time() + std::max(wait, 0.1f));
        }
        return true;
    }
    void think(World& world) override { come_out(world); }
    void come_out(World& world) {
        in_ = false;
        set_next_think(std::nullopt);
        fire_output(world, "OnOut", activator_);
        switch_sound(world, "off");
    }
    // The soundgroup's switch sound (the scheme's "on" or "off").
    void switch_sound(World& world, std::string_view name) {
        if ((spawnflags() & 8192) != 0) {
            return;
        }
        const std::string_view group = value("soundgroup");
        world.play_sound(id(), world.scheme_sound(group.empty() ? std::string("usable/switches")
                                                                : "usable/switches/" + std::string(group),
                                                  name));
    }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_value(out, "locked", locked_ ? "1" : "0");
        formats::add_value(out, "in", in_ ? "1" : "0");
        formats::add_number(out, "activator", activator_);
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        locked_ = formats::value_of(in, "locked") == "1";
        in_ = formats::value_of(in, "in") == "1";
        activator_ = static_cast<EntityId>(formats::number_of(in, "activator", kNoEntity));
    }
    // The original's save: m_bLocked, and m_toggle_state (CBaseToggle: 0 at
    // the top, pressed in; 1 at the bottom, out; 2 going in; 3 coming out;
    // left out when 0). One still in that comes back out does so when its
    // saved think falls due (m_flNextThink, from the save's time).
    void restore(World& world, const SavedFields& saved) override {
        Entity::restore(world, saved);
        locked_ = saved_int(saved, "m_bLocked") != 0;
        const int state = saved_int(saved, "m_toggle_state");
        in_ = state == 0 || state == 2;
        if (in_ && number("wait", 1.0f) >= 0) {
            const float next = saved_float(saved, "m_flNextThink");
            set_next_think(world.time() + (next > 0.0f && next < 1e30f ? next : std::max(number("wait", 1.0f), 0.1f)));
        }
    }
    bool input(World& world, std::string_view name, std::string_view, EntityId activator, EntityId) override {
        if (iequals(name, "Lock")) {
            locked_ = true;
        } else if (iequals(name, "Unlock")) {
            locked_ = false;
        } else if (iequals(name, "Press")) {
            use(world, activator);
        } else {
            return false;
        }
        return true;
    }

private:
    bool locked_;

public:
    bool is_locked(const World& world) const override {
        // The filters only look (names, items, feats): asking one changes nothing.
        World& w = const_cast<World&>(world);
        return locked_ || (w.player() && refuses(w, w.player()->id()));
    }
    bool in_ = false;
    EntityId activator_ = kNoEntity;
};

// prop_radio (CPropRadio, vampire.dll; vtable 0x1048e1c4, datadesc
// 0x105b41b0): a stereo playing Deb of Night's show (docs/scripting/props.md#radios).
// Its show is the first "Show" of vdata/system/Radio_Data.txt whose
// "dependency" (Python) holds (Precache, 0x1022bd60), chosen again whenever
// the map is loaded or entered again (World::revisit here). It plays from
// the radio as the map starts (Activate, 0x1022c4a0) and goes on whether
// the radio is on or off: off, it is unheard (SetFakeSilence, 0x100a8fc0:
// Entity::fake_silent), so turned on again the show is further along. Its
// "volume" is clamped to 0.01..1 and its "radius" to 1..10000 (Spawn,
// 0x1022c220), heard to that radius (0x10228350, soundlevel_for_radius).
// Spawnflag 1 starts it on.
// Used (0x1022c680), it turns on if off, off if on; Activate and Deactivate
// (0x1022c860, 0x1022c920) turn it if it is not that way already. Each turn
// (SetState, 0x1022c750) plays the switch scheme's on or off of its
// "soundgroup" (0x1022bf10); no radio names one, and the scheme's folder
// itself has neither, so none is heard. It glows highlights/default
// (0x1022c180) with its use_icon (0x1022c0e0), none in any map.
// OpenBL's: the show loops (the files are radio_loop_N.mp3; whether the
// original's ends after one play is not known).
class PropRadio final : public Entity {
public:
    PropRadio(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)), on_((spawnflags() & 1) != 0) {
        set_fake_silence(!on_);
    }
    float use_radius() const override { return kPropUseRadius; }
    bool can_use() const override { return true; }
    void activate(World& world) override { start_show(world); }
    void revisit(World& world, bool) override { start_show(world); }
    bool use(World& world, EntityId) override {
        turn(world, !on_);
        return true;
    }
    bool input(World& world, std::string_view name, std::string_view, EntityId, EntityId) override {
        if (iequals(name, "Activate")) {
            if (!on_) {
                turn(world, true);
            }
        } else if (iequals(name, "Deactivate")) {
            if (on_) {
                turn(world, false);
            }
        } else {
            return false;
        }
        return true;
    }
    void restore(World& world, const SavedFields& saved) override {
        Entity::restore(world, saved);
        on_ = saved_int(saved, "m_bActivated") != 0;
    }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_value(out, "on", on_ ? "1" : "0");
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        on_ = formats::value_of(in, "on") == "1";
    }

private:
    // The show, from the start (as the original's Activate emits it anew).
    void start_show(World& world) {
        world.stop_sound(sound_);
        sound_ = 0;
        Sound s;
        s.path = show(world);
        if (s.path.empty()) {
            return;
        }
        s.source = id();
        s.owner = id();
        s.volume = std::clamp(number("volume", 0.0f), 0.01f, 1.0f);
        s.soundlevel = soundlevel_for_radius(std::clamp(number("radius", 0.0f), 1.0f, 10000.0f));
        s.loop = true;
        sound_ = world.start_sound(std::move(s));
    }
    std::string show(World& world) const {
        const vfs::GameFileSystem* files = world.files();
        const auto data = files ? files->read("vdata/system/radio_data.txt") : std::nullopt;
        if (!data) {
            return {};
        }
        const auto doc =
            formats::parse_keyvalues(std::string_view(reinterpret_cast<const char*>(data->data()), data->size()),
                                     {.escaped_quotes = true});
        for (const formats::KvNode& root : doc.roots) {
            for (const formats::KvNode& b : root.children) {
                const formats::KvNode* dependency = b.is_block && iequals(b.key, "Show") ? b.find("dependency") : nullptr;
                const formats::KvNode* filename = dependency ? b.find("filename") : nullptr;
                if (filename && world.check_script(dependency->value, {id(), kNoEntity}).value_or(false)) {
                    return filename->value;
                }
            }
        }
        return {};
    }
    void turn(World& world, bool on) {
        const std::string_view group = value("soundgroup");
        world.play_sound(id(), world.scheme_sound(group.empty() ? std::string("usable/switches")
                                                                : "usable/switches/" + std::string(group),
                                                  on ? "on" : "off"));
        on_ = on;
        set_fake_silence(!on);
    }

    bool on_;
    SoundId sound_ = 0;
};

} // namespace

std::unique_ptr<Entity> make_item(EntityId id, formats::BspEntityPairs kv) {
    return std::make_unique<ItemPickup>(id, std::move(kv));
}

const std::vector<EntityId>& item_ids(const World& world) { return world.ids_of<ItemPickup>(); }

void add_usable_classes(EntityClasses& classes) {
    classes["prop_doorknob"] = make<Lock>();
    classes["prop_doorknob_electronic"] = make<Lock>();
    classes["prop_padlock"] = make<Lock>();
    classes["prop_hacking"] = make<Computer>();
    classes["item_container"] = make<Container>();
    classes["item_container_animated"] = make<Container>();
    classes["item_container_one_item_filtered"] = make<Container>();
    classes["prop_keypad"] = make<Computer>();
    classes["item_container_lock"] = make<Lock>();
    classes["func_button"] = make<FuncButton>();
    classes["prop_radio"] = make<PropRadio>();
}

namespace {

// The icons by number, as entities' use_icon, locked_icon and key_icon give
// them (client.dll's table at 0x102700b0; 0 none).
constexpr std::array<std::string_view, 73> kUseIcons = {
    "", "CarryBody", "Hacking", "Intrusion", "Key", "accesscard", "Lootable", "Monitor", "Phone", "PhysicsHand",
    "Portal", "Stakeable", "Switchable", "Sewer", "Talk_Female", "Talk_Male", "Nosferatu_Warning", "Use_Bomb", "Note",
    "stealth_succeed", "stealth_chance", "Button_1", "Button_2", "Button_3", "Button_4", "Button_5", "Button_6",
    "Button_7", "Button_8", "Button_G", "Button_Locked", "Button_Up", "Button_Down", "stop", "drop", "arrowright",
    "arrowleft", "sconce", "reeltoreel", "key", "clipboard", "printedpapers", "spotlight", "phonograph", "phonograph",
    "cashregister", "giovanbook", "payphone", "webcam", "button_penthouse", "bustopmap", "sewermap", "deadbody",
    "electroniclock", "electroniclocked", "breakable", "bustopmap", "sewerlines", "door_playerwanted",
    "door_transition", "sewer_transition", "pedestal", "dance_male", "dance_female", "switch", "valve", "malkchaos",
    "malkkey", "malkmind", "malkorder", "malksight", "malktime", "push",
};

std::string icon_material(int n) {
    return n > 0 && n < static_cast<int>(kUseIcons.size()) ? "hud/context_icons/" + std::string(kUseIcons[static_cast<std::size_t>(n)])
                                                           : std::string();
}

} // namespace

void World::infobar(std::string_view name, std::string_view detail) {
    int index = -1;
    if (rules_) {
        for (std::size_t i = 0; i < rules_->infobar_types.size(); ++i) {
            if (iequals(rules_->infobar_types[i].internal_name, name)) {
                index = static_cast<int>(i);
                break;
            }
        }
    }
    infobar(name, index, detail);
}

void World::notice(std::string text) {
    InfobarMessage m;
    m.type = "mod";
    m.text = std::move(text);
    infobars_.push_back(std::move(m));
}

void World::infobar_text(std::string_view name, std::string text) {
    const std::size_t before = infobars_.size();
    infobar(name);
    if (infobars_.size() > before) {
        infobars_.back().text = std::move(text);
    }
}

void World::infobar(std::string_view name, int index, std::string_view detail) {
    const formats::InfobarType* type = rules_ ? rules_->infobar_type(name) : nullptr;
    if (type && type->disabled) {
        return;
    }
    if (type && !type->hud_msg && time_ < notices_hushed_until_) {
        return; // A session's first moments (hush_notices; OpenBL's).
    }
    if (player_) {
        play_sound(player_->id(), "Interface/Infobar/" + std::string(name) + ".wav", 1.0f, 0);
    }
    std::string text;
    if (rules_) {
        if (const auto it = rules_->name_tables.find("Infobar_Strings");
            it != rules_->name_tables.end() && index >= 0 && index < static_cast<int>(it->second.size())) {
            text = it->second[static_cast<std::size_t>(index)];
        }
    }
    InfobarMessage m;
    m.type = std::string(name);
    // Passed_Str types are their text; so is the experience table's award,
    // whose line is the award's own description (client-side in the
    // original, from the award's number).
    if (type && !detail.empty() &&
        (iequals(type->print_type, "Passed_Str") || iequals(name, "award_table_experience"))) {
        m.text = std::string(detail);
    } else {
        m.text = text.empty() ? std::string(name) : text;
        // A Data type's number goes straight after its string (client.dll's
        // "%s%d", 0x1005706b). *OpenBL's:* not after a finished sentence:
        // vanilla's "Lockpicking skill succeeded." has no place for one.
        if (!iequals(name, "Lockpicking_Skill_Success") || !m.text.ends_with('.')) {
            m.text += detail;
        }
    }
    if (type) {
        m.hud = type->hud_msg;
        m.filter_multiple = type->filter_multiple;
        m.reset_timer = type->reset_timer;
        m.r = type->r;
        m.g = type->g;
        m.b = type->b;
    }
    infobars_.push_back(std::move(m));
}

std::string_view World::talk_refusal(EntityId npc, bool player_asks) const {
    // In CanTalk's order (0x102c21c0), each refusal named.
    const Entity* e = entity(npc);
    if (!e) {
        return "gone";
    }
    const auto c = npc_characters_.find(npc);
    if (c != npc_characters_.end() && dead(c->second)) {
        return "dead";
    }
    // IsUnconscious (0x10341aa0): MiscFlags bit 0, which a discipline hit's
    // MiscFlag sets (no shipped hit names it; SetUnconscious has no caller).
    if (c != npc_characters_.end() && (c->second.misc_flags & 1u) != 0) {
        return "unconscious";
    }
    // 0x100b5190: the entity's +0xf4, ScriptHide's (0x100a8710).
    if (e->script_hidden()) {
        return "hidden";
    }
    // The state's mask without bit 4 and no NO_DIALOG: fighting, what the
    // game says (fleeing, cowering, suspicious, held by a power). Not
    // m_iIsOblivious (Npc::oblivious): CanTalk never reads it, and the NPC of
    // a script that cannot be interrupted is in the Script state, which talks.
    if (perception_.fighting(npc) || (npc_refuses_talk_ && npc_refuses_talk_(npc))) {
        return "busy";
    }
    // Talking with someone else (0x102c1170): voicing a line
    // (m_bIsTalking); the player's partner is the only conversation.
    if (saying_line(npc)) {
        return "talking";
    }
    // The player driven by a controller of class 3 (0x10175180: the
    // frenzy's npc_VFrenzyShadow; the wolf form's is 2 and talks).
    if (frenzy_.frenzying()) {
        return "the player is in frenzy";
    }
    // Seen (0x10146b20): Obfuscate's cover, unless the NPC sees through it.
    // (sees_through keeps the NPC's senses worked out: a cache.)
    World& self = const_cast<World&>(*this);
    if (!(player_asks && perception_.talking_breaks_cover) && perception_.obfuscated(self) &&
        !self.perception_.sees_through(self, npc)) {
        return "does not notice the player";
    }
    // IsBusyWithDiscipline (0x1033e2b0): D_IS_BUSY.
    if (npc_busy_with_discipline(npc)) {
        return "busy";
    }
    // The game rules' +0x4ac (0x1023bd00): a level change under way.
    if (level_change_) {
        return "the level is changing";
    }
    if (e->value("player_reaction").starts_with("D_FR")) {
        return "afraid"; // IRelationType D_FR (vt+0x650).
    }
    return {};
}

bool World::grab_prop(EntityId id) const {
    const Entity* e = physics_.has(id) ? entity(id) : nullptr;
    return e && !(rules_ && e->classname().starts_with("item_") && rules_->item_defs.contains(std::string(e->classname())));
}

std::optional<World::UseIcon> World::use_icon(EntityId target) const {
    // Carrying something: the hand closed (vampire.dll precaches
    // hud/PhysicsHand_Closed.vmt with the hand, 0x1014a07e).
    if (physics_.carried()) {
        UseIcon icon;
        icon.material = "hud/PhysicsHand_Closed";
        return icon;
    }
    // Nothing to use, standing in a bomb site: the site's icon (17,
    // Use_Bomb), unlit. The player's target info (vampire.dll 0x10174580)
    // takes the site when its use finder finds nothing, and the site's icon
    // (0x10211210) is 17 for the player it holds, 0 for anyone else.
    if (target == kNoEntity) {
        if (const Entity* site = entity(bomb_site_); site && !site->removed()) {
            UseIcon icon;
            icon.material = icon_material(17);
            return icon;
        }
        // Else the dance floor stood on: dance_male or dance_female by the
        // player's gender (0x102314a0, IsMale), unlit, whether it can be
        // used or not (the target info asks no CanUse).
        if (const Entity* floor = entity(dance_floor_); floor && !floor->removed()) {
            const Character* me = player_ ? player_->character() : nullptr;
            UseIcon icon;
            icon.material = icon_material(me && !me->male() ? 63 : 62);
            return icon;
        }
        return std::nullopt;
    }
    // A physics prop the player's Strength lifts, within the hand's reach:
    // the hand (context icon 9, hud/Context_Icons/PhysicsHand).
    if (grab_prop(target)) {
        // A prop_physics_contested still held (its motion disabled until
        // pulled free): the hand whatever the Strength (vtable 0x8c,
        // 0x10193130: 9 until broken).
        const PhysicsProps::Body* b = physics_.body(target);
        const Entity* held = entity(target);
        if (b && b->frozen && held && held->classname() == "prop_physics_contested") {
            UseIcon icon;
            icon.material = icon_material(9);
            return icon;
        }
        if (!player_ || !physics_.why_not_grab(*this, target, player_->eye()).empty()) {
            return std::nullopt;
        }
        UseIcon icon;
        icon.material = icon_material(9);
        return icon;
    }
    const Entity* e = entity(target);
    if (!e || e->removed() || !e->can_use()) {
        return std::nullopt;
    }
    // A body holds nothing (containers.md#bodies).
    if (const auto c = npc_characters_.find(target); c != npc_characters_.end() && dead(c->second)) {
        return std::nullopt;
    }
    // Someone to talk to: their gender's mouth (the footage; no glow); one
    // that will not now shows nothing (0x102c0220 asks CanTalk).
    if (e->talks() && dynamic_cast<const Npc*>(e) && !talk_refusal(target, true).empty()) {
        return std::nullopt;
    }
    if (e->talks()) {
        UseIcon icon;
        icon.material = icon_material(npc_female(*this, target) ? 14 : 15);
        icon.talk = true;
        return icon;
    }
    UseIcon icon;
    // Door knobs glow by their lock (client.dll's hud/LockHighlight_*);
    // the rest highlights/default.
    if (e->classname().starts_with("prop_doorknob")) {
        icon.highlight = e->is_locked(*this) ? "hud/LockHighlight_LOCKED" : "hud/LockHighlight_OPEN";
    } else {
        icon.highlight = "highlights/default";
    }
    // What the map gives it (0x10224d40): locked, its key_icon when the player
    // carries its key, else its locked_icon; open, its use_icon.
    const auto number = [&](std::string_view key) { return std::atoi(std::string(e->value(key)).c_str()); };
    if (!e->value("use_icon").empty() || !e->value("locked_icon").empty()) {
        const bool locked = e->is_locked(*this) && !e->value("locked_icon").empty();
        const Character* me = player_ ? player_->character() : nullptr;
        const std::string key(e->value("key_name"));
        const bool keyed = locked && me && !key.empty() && me->items.contains(key) && me->items.at(key) > 0 &&
                           number("key_icon") != 0;
        icon.material = icon_material(keyed ? number("key_icon") : locked ? number("locked_icon") : number("use_icon"));
    } else if (e->classname() == "prop_hacking" || e->classname() == "prop_keypad") {
        icon.material = icon_material(2); // Computers: Hacking (the footage); keypads too (not seen).
    } else if (rules_ && e->classname().starts_with("item_")) {
        // An item lying about: its picture (the inventory's selected tile)
        // and its name; weapons glow red.
        if (const auto it = rules_->item_defs.find(std::string(e->classname())); it != rules_->item_defs.end()) {
            icon.material = it->second.sprite;
            icon.label = it->second.print_name;
        }
        if (e->classname().starts_with("item_w_")) {
            icon.highlight = "highlights/weapon";
        }
    }
    // A radio glows with no icon (none in any map): CPropRadio's highlight
    // (0x1022c180) is always 1, highlights/default. The HUD shows no icon.
    if (icon.material.empty() && e->classname() != "prop_radio") {
        return std::nullopt;
    }
    return icon;
}

} // namespace openbl::sim
