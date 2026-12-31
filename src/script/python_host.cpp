// Python.h first: it sets macros the C library headers read.
#include "Python.h"
#include "compile.h"
#include "eval.h"
#include "marshal.h"

#include "openbl/script/python_host.hpp"

#include "python_files.hpp"

#include "openbl/formats/vdata.hpp"
#include "openbl/sim/feeding.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/npc_camera.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/sound.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <stdexcept>
#include <utility>

// cmake/python21/sigcheck.c: asked every few instructions of a script.
extern "C" int (*openbl_script_check)(void);

namespace openbl::script {

struct PythonHost::Impl {
    FileReader read;
    OutputSink output;
    std::unique_ptr<vfs::ScriptFiles> files;
    sim::World* world = nullptr;
    // Changes with every bind(): entity objects made for an earlier world
    // report their entity as deleted.
    std::uint64_t generation = 0;
    // Where modules are looked for, in the game's file system.
    std::vector<std::string> search_path{"python", "python/lib"};
    // One object per entity, so scripts can compare them with `is`.
    std::map<sim::EntityId, PyObject*> entities;
    PyObject* main_dict = nullptr; // Borrowed from __main__.
    PyObject* builtin_import = nullptr;
    ScriptStats stats;
    // The console as scripts reach it: the lines `ccmd` ran, until the game
    // takes them; the variables `cvar` reads and sets.
    std::vector<std::string> console_commands;
    std::map<std::string, std::string, std::less<>> cvars;
    std::function<std::optional<std::string>(std::string_view, std::string_view)> mod_settings;
    // __main__.Character: the class entities answer to for what scripts set
    // on it (the original's entities are instances of such classes).
    PyObject* character_class = nullptr;
    std::uint64_t frame = 0; // next_frame()'s count, for OneOfSet.
    // Mods' scripts, by the mod's id: their module's dictionary (borrowed),
    // and `data` as the script made it when it was loaded.
    struct Mod {
        PyObject* dict = nullptr;
        std::vector<std::string> first_data;
        std::set<std::string> told; // Entries of `data` that cannot be saved, said once.
    };
    std::map<std::string, Mod> mods;
    std::vector<ModTimer> mod_timers;
    std::map<std::string, std::vector<std::string>> mod_elements; // Of each mod's interface.
    std::vector<ModShow> mod_shows;
    std::string map_name;
    std::vector<std::string> mods_played;

    void write(std::string_view text) const { output(text); }
    void report_error(std::string_view what);
    void clear_entities();
    int load_from(const std::string& dir, const std::string& name, const std::string& full_name, bool package);
    int load_module(const std::string& name);
    int load_submodule(const std::string& parent_name, const std::string& child);
};

namespace {

PythonHost::Impl* g_host = nullptr;

// How long a mod's function may run (docs/MODS.md#events). Once over, every
// instruction raises, so that no `except` in a loop keeps it going.
struct ScriptLimit {
    using Clock = std::chrono::steady_clock;
    bool on = false, over = false;
    Clock::time_point until{};
    double seconds = 0;
};
ScriptLimit g_limit;
constexpr int kCheckInterval = 10; // Python's own.

extern "C" int check_script_limit(void) {
    if (!g_limit.on || (!g_limit.over && ScriptLimit::Clock::now() < g_limit.until)) {
        return 0;
    }
    g_limit.over = true;
    PyThreadState_Get()->interp->checkinterval = 0;
    char text[64];
    std::snprintf(text, sizeof(text), "stopped: it ran for more than %g seconds", g_limit.seconds);
    PyErr_SetString(PyExc_RuntimeError, text);
    return -1;
}

class Limited {
public:
    explicit Limited(double seconds) : before_(g_limit) {
        openbl_script_check = check_script_limit;
        g_limit.on = true;
        g_limit.over = false;
        g_limit.seconds = seconds;
        g_limit.until = ScriptLimit::Clock::now() +
                        std::chrono::duration_cast<ScriptLimit::Clock::duration>(std::chrono::duration<double>(seconds));
    }
    ~Limited() {
        PyThreadState_Get()->interp->checkinterval = kCheckInterval;
        g_limit = before_;
    }
    Limited(const Limited&) = delete;
    Limited& operator=(const Limited&) = delete;

private:
    ScriptLimit before_;
};

// While a mod's function that answers runs (docs/MODS.md#deciding), in the
// middle of a use or a blow: nothing may change under it.
bool g_answering = false;

bool answering() {
    if (g_answering) {
        PyErr_SetString(PyExc_RuntimeError, "a function that answers can change nothing in the game: use after(0, function, ...)");
    }
    return g_answering;
}

// The game's own scripts, run while a mod's function runs: they have all the
// time they take, and it is not the mod's.
class Unlimited {
public:
    Unlimited() : was_(g_limit.on), from_(ScriptLimit::Clock::now()) { g_limit.on = false; }
    ~Unlimited() {
        g_limit.on = was_;
        g_limit.until += ScriptLimit::Clock::now() - from_;
    }
    Unlimited(const Unlimited&) = delete;
    Unlimited& operator=(const Unlimited&) = delete;

private:
    bool was_;
    ScriptLimit::Clock::time_point from_;
};

// Python 2.1 takes names and code as char* but never writes to them.
char* cs(const char* s) {
    return const_cast<char*>(s);
}

PyObject* none() {
    Py_INCREF(Py_None);
    return Py_None;
}

// ---------------------------------------------------------------------------
// Keyvalues as Python values: what reads as an integer becomes an int, a
// number a float, three numbers a tuple of floats (origins, angles), the rest
// a string.

PyObject* to_python(std::string_view text) {
    const std::string s(text);
    if (!s.empty() && !std::isspace(static_cast<unsigned char>(s[0]))) {
        char* end = nullptr;
        errno = 0;
        const long i = std::strtol(s.c_str(), &end, 10);
        if (*end == 0 && errno == 0) {
            return PyInt_FromLong(i);
        }
        const double d = std::strtod(s.c_str(), &end);
        if (*end == 0) {
            return PyFloat_FromDouble(d);
        }
        double v[3];
        char tail = 0;
        if (std::sscanf(s.c_str(), "%lf %lf %lf %c", &v[0], &v[1], &v[2], &tail) == 3) {
            return Py_BuildValue(cs("(ddd)"), v[0], v[1], v[2]);
        }
    }
    return PyString_FromStringAndSize(s.data(), static_cast<int>(s.size()));
}

// A Python value as keyvalue text: str(), with tuples joined by spaces.
std::optional<std::string> to_text(PyObject* v) {
    if (PyTuple_Check(v)) {
        std::string out;
        for (int i = 0; i < PyTuple_Size(v); ++i) {
            auto item = to_text(PyTuple_GET_ITEM(v, i));
            if (!item) {
                return std::nullopt;
            }
            out += (i ? " " : "") + *item;
        }
        return out;
    }
    PyObject* s = PyObject_Str(v);
    if (!s) {
        return std::nullopt;
    }
    std::string out(PyString_AsString(s), static_cast<std::size_t>(PyString_Size(s)));
    Py_DECREF(s);
    return out;
}

PyObject* vector3(const formats::Vec3& v) {
    return Py_BuildValue(cs("(ddd)"), static_cast<double>(v[0]), static_cast<double>(v[1]), static_cast<double>(v[2]));
}

std::string format_vector(const float (&v)[3]) {
    char buf[96];
    std::snprintf(buf, sizeof(buf), "%g %g %g", v[0], v[1], v[2]);
    return buf;
}

// ---------------------------------------------------------------------------
// Entity: a game entity as scripts see it. Methods of its own (GetName,
// GetOrigin, ...), its keyvalues as attributes (lowercase, as the original's
// fields are), and any other capitalised name as one of its inputs, called
// like a method: ent.ScriptUnhide(), ent.Skin(2).

struct EntityObject {
    PyObject_HEAD
    sim::EntityId id;
    std::uint64_t generation;
};

PyTypeObject EntityType;

bool is_entity(PyObject* o) {
    return o && o->ob_type == &EntityType;
}

// The live entity behind an object, or null with the original's error set.
sim::Entity* live(PyObject* self) {
    const auto* o = reinterpret_cast<EntityObject*>(self);
    sim::Entity* e = g_host && g_host->world && o->generation == g_host->generation ? g_host->world->entity(o->id)
                                                                                     : nullptr;
    if (!e || e->removed()) {
        PyErr_SetString(PyExc_RuntimeError, "game entity has been deleted");
        return nullptr;
    }
    return e;
}

PyObject* wrap(sim::EntityId id) {
    auto& cache = g_host->entities;
    if (auto it = cache.find(id); it != cache.end()) {
        Py_INCREF(it->second);
        return it->second;
    }
    auto* o = PyObject_NEW(EntityObject, &EntityType);
    if (!o) {
        return nullptr;
    }
    o->id = id;
    o->generation = g_host->generation;
    auto* obj = reinterpret_cast<PyObject*>(o);
    cache[id] = obj;
    Py_INCREF(obj); // The cache's reference.
    return obj;
}

PyObject* wrap_all(const std::vector<sim::EntityId>& ids) {
    PyObject* list = PyList_New(0);
    for (sim::EntityId id : ids) {
        PyObject* o = wrap(id);
        if (!o || PyList_Append(list, o) < 0) {
            Py_XDECREF(o);
            Py_DECREF(list);
            return nullptr;
        }
        Py_DECREF(o);
    }
    return list;
}

// A capitalised name only as it is spelled: the original's lookup compares
// case and all (0x10195940), so env_shake's amplitude is its keyvalue and
// Amplitude the input. (Maps spell some keys otherwise than the original's
// fields, so lowercase names match any case.)
bool has_value(const sim::Entity& e, const char* key) {
    const bool exact = std::isupper(static_cast<unsigned char>(key[0])) != 0;
    for (const auto& [k, v] : e.keyvalues()) {
        if (exact ? k == key : sim::iequals(k, key)) {
            return true;
        }
    }
    return false;
}

// Where the entity is now: the player's feet, else its map origin moved as
// it has moved (doors, things carried by their parents).
formats::Vec3 current_origin(const sim::Entity& e) {
    if (const auto* player = dynamic_cast<const sim::Player*>(&e)) {
        return player->feet();
    }
    formats::Vec3 o = e.origin();
    if (const auto moved = g_host->world->render_transform(e.id())) {
        o = moved->apply(o);
    }
    return o;
}

// How it is turned in the world now (its map angles turned by its motion).
formats::Vec3 angles_of(const sim::Entity& e) {
    return g_host->world->world_angles(e.id());
}

PyObject* entity_GetName(PyObject* self, PyObject* args) {
    if (!PyArg_ParseTuple(args, cs(":GetName"))) {
        return nullptr;
    }
    const sim::Entity* e = live(self);
    return e ? PyString_FromString(e->targetname().c_str()) : nullptr;
}

PyObject* entity_SetName(PyObject* self, PyObject* args) {
    if (answering()) {
        return nullptr;
    }
    char* name = nullptr;
    if (!PyArg_ParseTuple(args, cs("s:SetName"), &name)) {
        return nullptr;
    }
    sim::Entity* e = live(self);
    if (!e) {
        return nullptr;
    }
    e->set_value("targetname", name);
    return none();
}

PyObject* entity_GetOrigin(PyObject* self, PyObject* args) {
    if (!PyArg_ParseTuple(args, cs(":GetOrigin"))) {
        return nullptr;
    }
    const sim::Entity* e = live(self);
    return e ? vector3(current_origin(*e)) : nullptr;
}

PyObject* entity_GetCenter(PyObject* self, PyObject* args) {
    if (!PyArg_ParseTuple(args, cs(":GetCenter"))) {
        return nullptr;
    }
    const sim::Entity* e = live(self);
    if (!e) {
        return nullptr;
    }
    if (const auto* player = dynamic_cast<const sim::Player*>(e)) {
        const auto feet = player->feet();
        return vector3({feet[0], feet[1], feet[2] + player->maxs()[2] * 0.5f});
    }
    // Brush entities: the middle of their model's bounds.
    const std::string_view model = e->value("model");
    const auto& models = g_host->world->bsp().models;
    if (model.size() > 1 && model[0] == '*') {
        const auto index = std::strtoul(std::string(model.substr(1)).c_str(), nullptr, 10);
        if (index < models.size()) {
            const auto& m = models[index];
            const auto o = e->origin();
            formats::Vec3 c{o[0] + (m.mins[0] + m.maxs[0]) * 0.5f, o[1] + (m.mins[1] + m.maxs[1]) * 0.5f,
                            o[2] + (m.mins[2] + m.maxs[2]) * 0.5f};
            if (const auto moved = g_host->world->render_transform(e->id())) {
                c = moved->apply(c);
            }
            return vector3(c);
        }
    }
    // WorldSpaceCenter (vt+0x300, which GetCenter returns: vampire.dll
    // 0x10197280): an NPC's, the middle of the hull it moves with; any other
    // model's, of its box as posed. (Until 2026-12-25 their origins: what a
    // script made at an NPC's centre lay at its feet.)
    if (dynamic_cast<const sim::Npc*>(e) || g_host->world->character(e->id())) {
        const sim::NpcHull hull = sim::npc_hull(*e);
        formats::Vec3 o = current_origin(*e);
        for (std::size_t k = 0; k < 3; ++k) {
            o[k] += (hull.mins[k] + hull.maxs[k]) * 0.5f;
        }
        return vector3(o);
    }
    if (const auto box = g_host->world->entity_box(e->id())) {
        return vector3({(box->first[0] + box->second[0]) * 0.5f, (box->first[1] + box->second[1]) * 0.5f,
                        (box->first[2] + box->second[2]) * 0.5f});
    }
    return vector3(current_origin(*e));
}

PyObject* entity_GetAngles(PyObject* self, PyObject* args) {
    if (!PyArg_ParseTuple(args, cs(":GetAngles"))) {
        return nullptr;
    }
    const sim::Entity* e = live(self);
    return e ? vector3(angles_of(*e)) : nullptr;
}

// The direction the entity faces (pitch and yaw of its angles), as a unit vector.
PyObject* entity_GetAngleVectors(PyObject* self, PyObject* args) {
    if (!PyArg_ParseTuple(args, cs(":GetAngleVectors"))) {
        return nullptr;
    }
    const sim::Entity* e = live(self);
    if (!e) {
        return nullptr;
    }
    const auto a = angles_of(*e);
    const double pitch = a[0] * 3.14159265358979 / 180.0, yaw = a[1] * 3.14159265358979 / 180.0;
    return Py_BuildValue(cs("(ddd)"), std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw),
                         -std::sin(pitch));
}

PyObject* entity_GetModelName(PyObject* self, PyObject* args) {
    if (!PyArg_ParseTuple(args, cs(":GetModelName"))) {
        return nullptr;
    }
    const sim::Entity* e = live(self);
    return e ? PyString_FromString(std::string(e->value("model")).c_str()) : nullptr;
}

// npc.SetModel(path) (vampire.dll 0x101977a0): its model, if the model
// loads (the Embrace dresses the sire and the stakers by the player's clan,
// theatre.py's courtroomSire).
PyObject* entity_SetModel(PyObject* self, PyObject* args) {
    if (answering()) {
        return nullptr;
    }
    char* path = nullptr;
    if (!PyArg_ParseTuple(args, cs("s:SetModel"), &path)) {
        return nullptr;
    }
    sim::Entity* e = live(self);
    if (!e) {
        return nullptr;
    }
    g_host->world->set_model(e->id(), path);
    return none();
}

// SetOrigin((x, y, z)) and SetAngles((pitch, yaw, roll)) (0x101975e0,
// 0x101976b0): where it is and how it is turned in the world (the placed
// bomb's prop takes the bomb's place, ventrue.py's despawnBomb).
PyObject* entity_SetOrigin(PyObject* self, PyObject* args) {
    if (answering()) {
        return nullptr;
    }
    formats::Vec3 v{};
    if (!PyArg_ParseTuple(args, cs("(fff):SetOrigin"), &v[0], &v[1], &v[2])) {
        return nullptr;
    }
    sim::Entity* e = live(self);
    if (!e) {
        return nullptr;
    }
    g_host->world->set_origin(e->id(), v);
    return none();
}

PyObject* entity_SetAngles(PyObject* self, PyObject* args) {
    if (answering()) {
        return nullptr;
    }
    formats::Vec3 v{};
    if (!PyArg_ParseTuple(args, cs("(fff):SetAngles"), &v[0], &v[1], &v[2])) {
        return nullptr;
    }
    sim::Entity* e = live(self);
    if (!e) {
        return nullptr;
    }
    g_host->world->set_angles(e->id(), v);
    return none();
}

PyObject* entity_IsAlive(PyObject* self, PyObject* args) {
    if (!PyArg_ParseTuple(args, cs(":IsAlive"))) {
        return nullptr;
    }
    const sim::Entity* e = live(self);
    if (!e) {
        return nullptr;
    }
    // m_lifeState alive (0x100b4dc0): a body not yet gone answers 0.
    const sim::Character* c = g_host->world->character(e->id());
    return PyInt_FromLong(c && sim::dead(*c) ? 0 : 1);
}

// npc.SetDisposition("Anger", 3): its mood, which its face and stance
// follow (vdata/system/dispositiontable.txt).
PyObject* entity_SetDisposition(PyObject* self, PyObject* args) {
    if (answering()) {
        return nullptr;
    }
    char* name = nullptr;
    int level = 1;
    if (!PyArg_ParseTuple(args, cs("s|i:SetDisposition"), &name, &level)) {
        return nullptr;
    }
    sim::Entity* e = live(self);
    if (!e) {
        return nullptr;
    }
    e->set_value("disposition", name);
    e->set_value("disposition_level", std::to_string(level));
    return none();
}

// npc.SetExpression(name, delay=0, fade_in=0.25, seconds=9999, fade_out=0.25,
// weight=1): an expression on its face over its disposition's ("Osfffff",
// 0x10197ce0; CBaseCombatCharacter::SetExpression 0x10106580). OpenBL keeps
// the name and the time; the fades are the face's own.
PyObject* entity_SetExpression(PyObject* self, PyObject* args) {
    if (answering()) {
        return nullptr;
    }
    char* name = nullptr;
    float delay = 0, fade_in = 0.25f, seconds = 9999.0f, fade_out = 0.25f, weight = 1.0f;
    if (!PyArg_ParseTuple(args, cs("s|fffff:SetExpression"), &name, &delay, &fade_in, &seconds, &fade_out, &weight)) {
        return nullptr;
    }
    sim::Entity* e = live(self);
    if (!e) {
        return nullptr;
    }
    const double now = g_host->world->time();
    e->set_value("script_expression", name);
    e->set_value("script_expression_from", std::to_string(now + delay));
    e->set_value("script_expression_until", std::to_string(now + delay + fade_in + seconds));
    return none();
}

// npc.SetGesture(sequence): that sequence of its model played once over
// what it is doing, at its own length (vampire.dll 0x10197f70: LookupSequence,
// then AddGestureSequence with the sequence's duration, 0x10099140, as a
// scene's gesture event). A name its model has not does nothing. Only a
// combat character takes it.
PyObject* entity_SetGesture(PyObject* self, PyObject* args) {
    if (answering()) {
        return nullptr;
    }
    char* name = nullptr;
    if (!PyArg_ParseTuple(args, cs("s:SetGesture"), &name)) {
        return nullptr;
    }
    sim::Entity* e = live(self);
    if (!e) {
        return nullptr;
    }
    if (!g_host->world->character(e->id())) {
        PyErr_SetString(PyExc_TypeError, "SetGesture needs to be called by a combat character.");
        return nullptr;
    }
    g_host->world->script_gesture(e->id(), name);
    return none();
}

// caster.DialogDiscipline(target, power): the caster's power lands on the
// target as a cast of the disciplines' manager does (vampire.dll 0x10198310,
// "OOs": both combat characters, the power by its InternalName among the
// manager's, 0x101e12f0, then the cast, 0x101e3380), without blood, aim or
// range: for a dialogue's line to work a discipline. No script or dialogue
// of the game or of the mods read calls it. The original's errors are kept;
// a name it does not know does nothing there (and its first power's name is
// refused as "Invalid discipline name", a slip of its test: here it casts).
PyObject* entity_DialogDiscipline(PyObject* self, PyObject* args) {
    if (answering()) {
        return nullptr;
    }
    PyObject* other = nullptr;
    char* name = nullptr;
    if (!PyArg_ParseTuple(args, cs("Os"), &other, &name)) {
        PyErr_SetString(PyExc_TypeError, "bad args to DialogDiscipline()");
        return nullptr;
    }
    sim::Entity* e = live(self);
    if (!e) {
        return nullptr;
    }
    sim::Entity* target = is_entity(other) ? live(other) : nullptr;
    if (!target) {
        PyErr_Clear();
    }
    // (The player's sheet is its own, an NPC's the world's.)
    const auto combat = [](sim::Entity* x) { return x->character() || g_host->world->character(x->id()); };
    if (!target || !combat(e) || !combat(target)) {
        PyErr_SetString(PyExc_TypeError,
                        "DialogDiscipline needs to be called by a conbat character, with a combat character as the "
                        "target, and the name of a discipline as the 2nd argument.");
        return nullptr;
    }
    g_host->world->discipline_hits().cast_on(*g_host->world, name, e->id(), target->id());
    return none();
}

// npc.React(pc, amount[, reason]): the NPC's dialogue reaction to that
// player moved by the amount (vampire.dll 0x10197b00, "OOis" or "OOi":
// CBaseCombatCharacter::AdjustDialogReaction, 0x10332ef0, on the NPC's list
// of reactions, +0x1598). Nothing in the original reads that list but a
// line of debug text nothing prints (0x10227ee0, "%d-%s"), and no script or
// dialogue of the game or of the mods read calls React: taken with the
// original's tests, to no effect.
PyObject* entity_React(PyObject* self, PyObject* args) {
    if (answering()) {
        return nullptr;
    }
    PyObject* other = nullptr;
    int amount = 0;
    char* reason = nullptr;
    if (!PyArg_ParseTuple(args, cs("Oi|s"), &other, &amount, &reason)) {
        PyErr_SetString(PyExc_TypeError, "bad args to React()");
        return nullptr;
    }
    sim::Entity* e = live(self);
    if (!e) {
        return nullptr;
    }
    if (!sim::npc_character_class(e->classname())) {
        PyErr_SetString(PyExc_TypeError, "you should probably only be setting the reactions of NPCs");
        return nullptr;
    }
    sim::Entity* target = is_entity(other) ? live(other) : nullptr;
    if (!target) {
        PyErr_Clear();
        PyErr_SetString(PyExc_TypeError, "missing entity to react to");
        return nullptr;
    }
    if (target->classname() != "player") {
        PyErr_SetString(PyExc_TypeError, "you should probably only be setting an NPC's reaction to PCs");
        return nullptr;
    }
    return none();
}

// npc.StartBarter(stage, restrict_flags=0, vendor_state=0): the vendor's
// barter screen (vampire.dll 0x101993c0, "Oiii" or "Oii"). Its arguments go
// to SyncVendorInventory (0x10323cc0) in that order: the story stage and
// the vendor state against each item's MinStage and MinVendorState, and
// the second as the vendor's m_iVendorRestrictFlags (+0xe34), which an
// item's restrict_flags must meet for the vendor to buy it (client.dll
// 0x1007d790). Larry's dialogue passes G.Larry_Special third, for his
// MAC-10; Trip's G.Trip_Drugs second. Until 2026-12-19 OpenBL took the
// second as the vendor state.
PyObject* entity_StartBarter(PyObject* self, PyObject* args) {
    if (answering()) {
        return nullptr;
    }
    int stage = 0, special = 0, vendor_state = 0;
    if (!PyArg_ParseTuple(args, cs("|iii:StartBarter"), &stage, &special, &vendor_state)) {
        return nullptr;
    }
    sim::Entity* e = live(self);
    if (!e) {
        return nullptr;
    }
    g_host->world->request_barter({e->id(), stage, vendor_state, special});
    return none();
}

// npc.WorldMap(G.WorldMap_State), pc.SewerMap(...): the travel maps
// (vampire.dll, 0x10199520): the destinations open are G's
// Santamonica_Open, Museum_Open, ... Ninesintro_Open (a bit each, in that
// order: 0x1058f668), sent to the client ("showmapscreen %d"). The state
// argument is accepted and not used (the shipped scripts never set it).
PyObject* travel_map(PyObject* args, bool sewer) {
    int state = 0;
    if (!PyArg_ParseTuple(args, cs(sewer ? "|i:SewerMap" : "|i:WorldMap"), &state)) {
        return nullptr;
    }
    static const char* const kOpen[] = {"Santamonica_Open", "Museum_Open", "Hollywood_Open", "Mansion_Open",
                                         "Griffith_Open",    "Giovanni_Open", "Downtown_Open", "Dane_Open",
                                         "Chinatown_Open",   "Society_Open", "Kingsway_Open", "Ninesintro_Open"};
    std::uint32_t open = 0;
    PyObject* g = PyDict_GetItemString(PyModule_GetDict(PyImport_AddModule(cs("__main__"))), cs("G"));
    for (std::uint32_t i = 0; g && i < std::size(kOpen); ++i) {
        if (PyObject* v = PyObject_GetAttrString(g, cs(kOpen[i]))) {
            if (PyInt_Check(v) && PyInt_AsLong(v) != 0) {
                open |= 1u << i;
            }
            Py_DECREF(v);
        } else {
            PyErr_Clear();
        }
    }
    g_host->world->request_map_screen({sewer, open});
    return none();
}

PyObject* entity_WorldMap(PyObject*, PyObject* args) {
    if (answering()) {
        return nullptr;
    }
    return travel_map(args, false);
}

PyObject* entity_SewerMap(PyObject*, PyObject* args) {
    if (answering()) {
        return nullptr;
    }
    return travel_map(args, true);
}

// Character methods NPCs answer too (the scripts get NPCs as entities).
PyObject* character_IsFollowerOf(PyObject* self, PyObject* args);
PyObject* character_HasWeaponEquipped(PyObject* self, PyObject* args);

PyMethodDef entity_methods[] = {
    {cs("SetExpression"), entity_SetExpression, METH_VARARGS,
     cs("SetExpression(name, delay, fade_in, seconds, fade_out, weight): an expression on its face")},
    {cs("GetName"), entity_GetName, METH_VARARGS, cs("GetName() -> the targetname")},
    {cs("SetName"), entity_SetName, METH_VARARGS, cs("SetName(name): renames the entity")},
    {cs("GetOrigin"), entity_GetOrigin, METH_VARARGS, cs("GetOrigin() -> (x, y, z) where it is now")},
    {cs("GetCenter"), entity_GetCenter, METH_VARARGS, cs("GetCenter() -> (x, y, z) of its middle")},
    {cs("GetAngles"), entity_GetAngles, METH_VARARGS, cs("GetAngles() -> (pitch, yaw, roll)")},
    {cs("GetAngleVectors"), entity_GetAngleVectors, METH_VARARGS,
     cs("GetAngleVectors() -> the unit vector it faces along")},
    {cs("GetModelName"), entity_GetModelName, METH_VARARGS, cs("GetModelName() -> its model's path")},
    {cs("SetModel"), entity_SetModel, METH_VARARGS, cs("SetModel(path): its model, if the model loads")},
    {cs("SetOrigin"), entity_SetOrigin, METH_VARARGS, cs("SetOrigin((x, y, z)): where it is")},
    {cs("SetAngles"), entity_SetAngles, METH_VARARGS, cs("SetAngles((pitch, yaw, roll)): how it is turned")},
    {cs("IsAlive"), entity_IsAlive, METH_VARARGS, cs("IsAlive() -> 1 if the entity is alive, otherwise 0")},
    {cs("StartBarter"), entity_StartBarter, METH_VARARGS,
     cs("StartBarter(stage, restrict_flags=0, vendor_state=0): the barter screen with this vendor")},
    {cs("WorldMap"), entity_WorldMap, METH_VARARGS, cs("WorldMap(state=0): the cab's travel map")},
    {cs("SewerMap"), entity_SewerMap, METH_VARARGS, cs("SewerMap(state=0): the sewers' travel map")},
    {cs("SetDisposition"), entity_SetDisposition, METH_VARARGS,
     cs("SetDisposition(name, level=1): its mood (dispositiontable.txt)")},
    {cs("SetGesture"), entity_SetGesture, METH_VARARGS,
     cs("SetGesture(sequence): plays that sequence of its model once, over what it is doing")},
    {cs("DialogDiscipline"), entity_DialogDiscipline, METH_VARARGS,
     cs("caster.DialogDiscipline(target, power): the caster's power lands on the target")},
    {cs("React"), entity_React, METH_VARARGS,
     cs("npc.React(pc, amount[, reason]): the original's dialogue reaction, which nothing reads")},
    {cs("IsFollowerOf"), character_IsFollowerOf, METH_VARARGS, cs("char1.IsFollowerOf(char2) -> 1 if char2 is char1's boss")},
    {cs("HasWeaponEquipped"), character_HasWeaponEquipped, METH_VARARGS,
     cs("HasWeaponEquipped(weapon_name) -> 1 if that item is in hand")},
    {nullptr, nullptr, 0, nullptr},
};

// An input called as a method: `self` is (entity, input name). Its
// arguments become the parameter, as str() (several are joined by spaces).
PyObject* entity_input(PyObject* self, PyObject* args) {
    if (answering()) {
        return nullptr;
    }
    PyObject* entity = PyTuple_GET_ITEM(self, 0);
    const char* input = PyString_AsString(PyTuple_GET_ITEM(self, 1));
    sim::Entity* e = live(entity);
    if (!e) {
        return nullptr;
    }
    const auto parameter = to_text(args);
    if (!parameter) {
        return nullptr;
    }
    if (!g_host->world->fire_input(e->id(), input, *parameter, sim::kNoEntity, sim::kNoEntity)) {
        ++g_host->stats.unhandled_inputs[e->classname() + "." + input];
    }
    return none();
}

PyMethodDef entity_input_def = {cs("entity_input"), entity_input, METH_VARARGS,
                                cs("Delivers the input to the entity now; the arguments are its parameter.")};

// Inputs are matched without case, as in Source, so `ent.kill()` kills
// (hollywood.py does). Lowercase names are otherwise fields; these are the
// inputs every entity takes.
bool is_common_input(const char* name) {
    for (const char* input : {"kill", "killhierarchy", "scripthide", "scriptunhide", "addoutput", "fireuser1",
                              "fireuser2", "fireuser3", "fireuser4"}) {
        if (sim::iequals(name, input)) {
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// Characters (the player for now): their sheet's methods. The character
// inputs (MoneyAdd, HumanityAdd, ...) go through the input path.

// The live character behind an object, or null with an error set.
sim::Character* live_character(PyObject* self, sim::Entity** entity = nullptr) {
    sim::Entity* e = live(self);
    if (!e) {
        return nullptr;
    }
    sim::Character* c = e->character();
    if (!c) {
        PyErr_SetString(PyExc_TypeError, "invalid combat character");
    }
    if (entity) {
        *entity = e;
    }
    return c;
}

// An item's classname, checked against the game's items.
bool known_item(const sim::Character& c, const char* name) {
    if (!c.rules().item_names.empty() && !c.rules().item_names.contains(name)) {
        PyErr_Format(PyExc_ValueError, "invalid item name: %s", name);
        return false;
    }
    return true;
}

// A container's HasItem and RemoveItem (CItemContainer is a
// CBaseCombatCharacter, whose inventory is what it holds: the temple's
// pedestals ask theirs for the idol, temple.py's InsertIdol).
PyObject* container_HasItem(PyObject* self, PyObject* args) {
    char* item = nullptr;
    if (!PyArg_ParseTuple(args, cs("s:HasItem"), &item)) {
        return nullptr;
    }
    const sim::Entity* e = live(self);
    if (!e) {
        return nullptr;
    }
    const std::vector<std::string>* held = e->contents();
    return PyInt_FromLong(held && std::any_of(held->begin(), held->end(),
                                              [&](const std::string& i) { return formats::iequals(i, item); }));
}

PyObject* container_RemoveItem(PyObject* self, PyObject* args) {
    if (answering()) {
        return nullptr;
    }
    char* item = nullptr;
    if (!PyArg_ParseTuple(args, cs("s:RemoveItem"), &item)) {
        return nullptr;
    }
    sim::Entity* e = live(self);
    if (!e) {
        return nullptr;
    }
    e->remove_item(*g_host->world, item);
    return none();
}

PyMethodDef container_methods[] = {
    {cs("HasItem"), container_HasItem, METH_VARARGS, nullptr},
    {cs("RemoveItem"), container_RemoveItem, METH_VARARGS, nullptr},
    {nullptr, nullptr, 0, nullptr},
};

PyObject* character_HasItem(PyObject* self, PyObject* args) {
    char* item = nullptr;
    if (!PyArg_ParseTuple(args, cs("s:HasItem"), &item)) {
        return nullptr;
    }
    const sim::Character* c = live_character(self);
    if (!c) {
        return nullptr;
    }
    const auto it = c->items.find(item);
    return PyInt_FromLong(it != c->items.end() && it->second > 0);
}

PyObject* character_GiveItem(PyObject* self, PyObject* args) {
    if (answering()) {
        return nullptr;
    }
    char* item = nullptr;
    if (!PyArg_ParseTuple(args, cs("s:GiveItem"), &item)) {
        return nullptr;
    }
    sim::Entity* e = nullptr;
    sim::Character* c = live_character(self, &e);
    if (!c || !known_item(*c, item)) {
        return nullptr;
    }
    const auto had = c->items.find(item);
    const bool gained = had == c->items.end() || had->second <= 0;
    c->add_item(item);
    // The player's: CHL2_Player::GiveNamedItem (vt+0x72c, 0x10171f50) makes
    // the item and puts it through the world pickup (0x10173f90) with the
    // flags that keep its sound and its notice: the item's "pickup" sound,
    // and Item_Gained for one new to them. A second of a stack is silent in
    // the original, and GiveNamedItem then says Inventory_Full_Dropped as
    // the pickup returned false; OpenBL's plays the sound, says nothing more.
    sim::World* world = g_host->world;
    if (world && world->player() && world->player()->id() == e->id()) {
        // Inventory_Insert (0x10334f3c) sets misc flag 0x80, which
        // Obfuscate's cover reads as a moment of using and clears
        // (0x101470ed): an item given breaks its cover below level 5.
        world->perception().note_player_action(sim::kObfuscateUsing);
    }
    if (world && world->player() && world->player()->id() == e->id() && !std::string_view(item).starts_with("item_m_")) {
        sim::play_item_sound(*world, item, "pickup", e->id());
        if (gained) {
            world->item_gained(item);
        }
    }
    return none();
}

PyObject* character_RemoveItem(PyObject* self, PyObject* args) {
    if (answering()) {
        return nullptr;
    }
    char* item = nullptr;
    if (!PyArg_ParseTuple(args, cs("s:RemoveItem"), &item)) {
        return nullptr;
    }
    sim::Character* c = live_character(self);
    if (!c) {
        return nullptr;
    }
    if (const auto it = c->items.find(item); it != c->items.end() && --it->second <= 0) {
        c->items.erase(it);
    }
    return none();
}

PyObject* character_SetQuest(PyObject* self, PyObject* args) {
    if (answering()) {
        return nullptr;
    }
    char* quest = nullptr;
    int state = 0;
    if (!PyArg_ParseTuple(args, cs("si:SetQuest"), &quest, &state)) {
        return nullptr;
    }
    sim::Entity* e = nullptr;
    if (!live_character(self, &e)) {
        return nullptr;
    }
    auto* player = dynamic_cast<sim::Player*>(e);
    if (player && !player->set_quest(*g_host->world, quest, state)) {
        // A warning, and the script goes on (vampire.dll 0x10221a9b); only
        // GetQuestState raises.
        PySys_WriteStderr(cs("Could not find quest: %.200s!\n"), quest);
    }
    return none();
}

PyObject* character_GetQuestState(PyObject* self, PyObject* args) {
    char* quest = nullptr;
    if (!PyArg_ParseTuple(args, cs("s:GetQuestState"), &quest)) {
        return nullptr;
    }
    sim::Entity* e = nullptr;
    const sim::Character* c = live_character(self, &e);
    if (!c) {
        return nullptr;
    }
    if (!c->rules().quest(quest)) {
        PyErr_Format(PyExc_ValueError, "invalid quest name: %s", quest);
        return nullptr;
    }
    const auto* player = dynamic_cast<const sim::Player*>(e);
    return PyInt_FromLong(player ? player->quest_state(quest) : 0); // NPCs have none.
}

PyObject* character_IsMale(PyObject* self, PyObject* args) {
    if (!PyArg_ParseTuple(args, cs(":IsMale"))) {
        return nullptr;
    }
    const sim::Character* c = live_character(self);
    return c ? PyInt_FromLong(c->male()) : nullptr;
}

PyObject* character_CurrentMoney(PyObject* self, PyObject* args) {
    if (!PyArg_ParseTuple(args, cs(":CurrentMoney"))) {
        return nullptr;
    }
    const sim::Character* c = live_character(self);
    return c ? PyInt_FromLong(c->money) : nullptr;
}

PyObject* character_GetMasqueradeLevel(PyObject* self, PyObject* args) {
    if (!PyArg_ParseTuple(args, cs(":GetMasqueradeLevel"))) {
        return nullptr;
    }
    const sim::Character* c = live_character(self);
    return c ? PyInt_FromLong(c->current("Masquerade")) : nullptr;
}

PyObject* character_GiveAmmo(PyObject* self, PyObject* args) {
    if (answering()) {
        return nullptr;
    }
    char* weapon = nullptr;
    int count = 0;
    if (!PyArg_ParseTuple(args, cs("si:GiveAmmo"), &weapon, &count)) {
        return nullptr;
    }
    sim::Character* c = live_character(self);
    if (!c || !known_item(*c, weapon)) {
        return nullptr;
    }
    c->ammo[weapon] += count;
    return none();
}

PyObject* character_AmmoCount(PyObject* self, PyObject* args) {
    char* weapon = nullptr;
    if (!PyArg_ParseTuple(args, cs("s:AmmoCount"), &weapon)) {
        return nullptr;
    }
    const sim::Character* c = live_character(self);
    if (!c) {
        return nullptr;
    }
    const auto it = c->ammo.find(weapon);
    return PyInt_FromLong(it == c->ammo.end() ? 0 : it->second);
}

PyObject* character_SetCamera(PyObject* self, PyObject* args) {
    if (answering()) {
        return nullptr;
    }
    char* shot = nullptr;
    if (!PyArg_ParseTuple(args, cs("s:SetCamera"), &shot)) {
        return nullptr;
    }
    if (!live_character(self)) {
        return nullptr;
    }
    g_host->world->request_camera(shot);
    return none();
}

PyObject* character_CalcFeat(PyObject* self, PyObject* args) {
    char* name = nullptr;
    if (!PyArg_ParseTuple(args, cs("s:CalcFeat"), &name)) {
        return nullptr;
    }
    const sim::Character* c = live_character(self);
    if (!c) {
        return nullptr;
    }
    // The feat's value now (0x10198cc0): what dialogue tests as a trait.
    const auto value = c->trait(name);
    if (!value) {
        PyErr_SetString(PyExc_ValueError, ("invalid feat name: " + std::string(name)).c_str());
        return nullptr;
    }
    return PyInt_FromLong(*value);
}

// (An NPC's own sheet, or the frenzy's shadow, too: any combat character's.)
PyObject* character_BumpStat(PyObject* self, PyObject* args) {
    if (answering()) {
        return nullptr;
    }
    char* name = nullptr;
    int steps = 0;
    if (!PyArg_ParseTuple(args, cs("si:BumpStat"), &name, &steps)) {
        return nullptr;
    }
    sim::Entity* e = live(self);
    if (!e) {
        return nullptr;
    }
    if (e->id() == g_host->world->frenzy().shadow()) {
        // Mods' scripts raise its stats by what the clan's FrenzyEffect gives
        // the player; OpenBL's frenzy has the effect itself in force.
        return none();
    }
    sim::Character* c = e->character() ? e->character() : g_host->world->character(e->id());
    if (!c) {
        PyErr_SetString(PyExc_TypeError, "invalid combat character");
        return nullptr;
    }
    if (!c->stat(name)) {
        PyErr_SetString(PyExc_ValueError, ("invalid stat name: " + std::string(name)).c_str());
        return nullptr;
    }
    // One point a step while below 5 (0x10199a70).
    for (int i = 0; i < steps && c->current(name) < 5; ++i) {
        c->add(name, 1);
    }
    return none();
}

PyObject* character_SeductiveFeed(PyObject* self, PyObject* args) {
    if (answering()) {
        return nullptr;
    }
    PyObject* target = nullptr;
    if (!PyArg_ParseTuple(args, cs("O:SeductiveFeed"), &target)) {
        return nullptr;
    }
    sim::Entity* e = nullptr;
    if (!live_character(self, &e)) {
        return nullptr;
    }
    // (NPCs' sheets are the world's, made from their templates when asked for.)
    sim::Entity* victim = live(target);
    if (!victim || !g_host->world->character(victim->id())) {
        PyErr_Clear();
        PyErr_SetString(PyExc_TypeError, "SeductiveFeed needs to be called by a conbat character, with a combat "
                                         "character as the target");
        return nullptr;
    }
    // The seductive embrace (0x10198150): the player's alone in OpenBL.
    if (auto* player = dynamic_cast<sim::Player*>(e)) {
        sim::seductive_feed(*g_host->world, *player, victim->id());
    }
    return none();
}

// A character's sheet: the player's own, an NPC's the world's (made from
// its template when first asked for).
sim::Character* any_character(sim::Entity* e) {
    return !e ? nullptr : e->character() ? e->character() : g_host->world->character(e->id());
}

// char1.IsFollowerOf(char2) (0x101988c0): 1 when char1's follower boss is
// char2 (docs/scripting/followers.md); the player follows no one.
PyObject* character_IsFollowerOf(PyObject* self, PyObject* args) {
    PyObject* other = nullptr;
    if (!PyArg_ParseTuple(args, cs("O:IsFollowerOf"), &other)) {
        return nullptr;
    }
    // (NPCs' sheets are the world's, made from their templates when asked for.)
    sim::Entity* e = live(self);
    if (!any_character(e)) {
        PyErr_Clear();
        PyErr_SetString(PyExc_TypeError, "bad args to char1.IsFollowerOf(char2)");
        return nullptr;
    }
    sim::Entity* boss = live(other);
    if (!any_character(boss)) {
        PyErr_Clear();
        PyErr_SetString(PyExc_TypeError, "bad args to char1.IsFollowerOf(char2)");
        return nullptr;
    }
    const auto* npc = dynamic_cast<const sim::Npc*>(e);
    return PyInt_FromLong(npc && npc->follower_boss(*g_host->world) == boss->id());
}

// HasWeaponEquipped(name) (0x101984c0): 1 when the item in hand is that
// one, by its classname, case and all (strcmp): the player's readied gun,
// fists or melee weapon, else item_w_unarmed (holstered); an NPC's, the
// weapon it carries (its additionalequipment).
PyObject* character_HasWeaponEquipped(PyObject* self, PyObject* args) {
    char* name = nullptr;
    if (!PyArg_ParseTuple(args, cs("s:HasWeaponEquipped"), &name)) {
        return nullptr;
    }
    sim::Entity* e = live(self);
    if (!any_character(e)) {
        PyErr_Clear();
        PyErr_SetString(PyExc_TypeError, "invalid combat character");
        return nullptr;
    }
    const std::string held =
        dynamic_cast<const sim::Player*>(e) ? dynamic_cast<const sim::Player*>(e)->active_weapon()
                                             : std::string(e->value("additionalequipment"));
    return PyInt_FromLong(!held.empty() && std::strcmp(held.c_str(), name) == 0);
}

PyMethodDef character_methods[] = {
    {cs("HasItem"), character_HasItem, METH_VARARGS, cs("HasItem(item) -> 1 if carried")},
    {cs("GiveItem"), character_GiveItem, METH_VARARGS, cs("GiveItem(item): adds an item to the inventory")},
    {cs("RemoveItem"), character_RemoveItem, METH_VARARGS, cs("RemoveItem(item): takes one away, if carried")},
    {cs("SetQuest"), character_SetQuest, METH_VARARGS, cs("SetQuest(quest, state): moves a quest on")},
    {cs("GetQuestState"), character_GetQuestState, METH_VARARGS, cs("GetQuestState(quest) -> its state, 0 if none")},
    {cs("IsMale"), character_IsMale, METH_VARARGS, cs("IsMale() -> 1 for a male character")},
    {cs("CurrentMoney"), character_CurrentMoney, METH_VARARGS, cs("CurrentMoney() -> the money carried")},
    {cs("GetMasqueradeLevel"), character_GetMasqueradeLevel, METH_VARARGS,
     cs("GetMasqueradeLevel() -> masquerade violations, 0 to 5")},
    {cs("GiveAmmo"), character_GiveAmmo, METH_VARARGS, cs("GiveAmmo(weapon, count): adds ammunition")},
    {cs("AmmoCount"), character_AmmoCount, METH_VARARGS, cs("AmmoCount(weapon) -> ammunition for the weapon")},
    {cs("SetCamera"), character_SetCamera, METH_VARARGS,
     cs("SetCamera(shot): the conversation's camera moves to a camera shot")},
    {cs("CalcFeat"), character_CalcFeat, METH_VARARGS, cs("CalcFeat(feat) -> the character's value for the feat")},
    {cs("BumpStat"), character_BumpStat, METH_VARARGS,
     cs("BumpStat(stat, steps): raises a stat a point a step, up to 5")},
    {cs("SeductiveFeed"), character_SeductiveFeed, METH_VARARGS, cs("begins a seductive feed on the target")},
    {cs("IsFollowerOf"), character_IsFollowerOf, METH_VARARGS, cs("char1.IsFollowerOf(char2) -> 1 if char2 is char1's boss")},
    {cs("HasWeaponEquipped"), character_HasWeaponEquipped, METH_VARARGS,
     cs("HasWeaponEquipped(weapon_name) -> 1 if that item is in hand")},
    {nullptr, nullptr, 0, nullptr},
};

PyObject* entity_getattr(PyObject* self, char* name) {
    for (PyMethodDef* m = entity_methods; m->ml_name; ++m) {
        if (std::strcmp(name, m->ml_name) == 0) {
            return PyCFunction_New(m, self);
        }
    }
    if (name[0] == '_' && name[1] == '_') {
        PyErr_SetString(PyExc_AttributeError, name);
        return nullptr;
    }
    const sim::Entity* e = live(self);
    if (!e) {
        return nullptr;
    }
    if (const sim::Character* c = e->character()) {
        for (PyMethodDef* m = character_methods; m->ml_name; ++m) {
            if (std::strcmp(name, m->ml_name) == 0) {
                return PyCFunction_New(m, self);
            }
        }
        if (const auto v = c->field(name)) {
            return PyInt_FromLong(*v);
        }
    }
    if (e->contents()) {
        for (PyMethodDef* m = container_methods; m->ml_name; ++m) {
            if (std::strcmp(name, m->ml_name) == 0) {
                return PyCFunction_New(m, self);
            }
        }
    }
    if (std::strcmp(name, "skin") == 0 && e->skin() >= 0) {
        return PyInt_FromLong(e->skin());
    }
    if (std::strcmp(name, "health") == 0) {
        if (const sim::Character* c = g_host->world->character(e->id())) {
            return PyInt_FromLong(*c->field(name)); // An NPC's too is what it has left.
        }
    }
    if (has_value(*e, name)) {
        return to_python(e->value(name));
    }
    // m_flPlaybackRate, which every animating entity has: 1 unless set (a
    // frozen NPC's is 0, sim::npc_toggle_freeze: the Antitribu mod finds
    // what the crosshair is on by freezing it and looking for the 0).
    if (std::strcmp(name, "playbackrate") == 0 && (!e->value("model").empty() || g_host->world->character(e->id()))) {
        return PyFloat_FromDouble(1.0);
    }
    // An NPC's sheet: its fields as the player's (base_vhealth, the damage it
    // has taken; base_bloodpool), and BumpStat; the frenzy's shadow's too.
    if (std::strcmp(name, "BumpStat") == 0 &&
        (e->id() == g_host->world->frenzy().shadow() || g_host->world->character(e->id()))) {
        for (PyMethodDef* m = character_methods; m->ml_name; ++m) {
            if (std::strcmp(name, m->ml_name) == 0) {
                return PyCFunction_New(m, self);
            }
        }
    }
    if (std::islower(static_cast<unsigned char>(name[0]))) {
        if (const sim::Character* c = g_host->world->character(e->id())) {
            if (const auto v = c->field(name)) {
                return PyInt_FromLong(*v);
            }
        }
    }
    // Conversations count themselves on the NPC (game::Dialogue); none yet is 0.
    if (e->has_dialogue() && std::strcmp(name, "times_talked") == 0) {
        return PyInt_FromLong(0);
    }
    // What scripts set on the Character class (the Unofficial Patch's
    // vamputil: `Character.Near = _Near`): a function is a method of the entity.
    if (PyObject* attr = PyDict_GetItemString(reinterpret_cast<PyClassObject*>(g_host->character_class)->cl_dict,
                                              name)) {
        if (PyFunction_Check(attr)) {
            return PyMethod_New(attr, self, g_host->character_class);
        }
        Py_INCREF(attr);
        return attr;
    }
    if (std::isupper(static_cast<unsigned char>(name[0])) || is_common_input(name)) {
        PyObject* bound = Py_BuildValue(cs("(Os)"), self, name);
        if (!bound) {
            return nullptr;
        }
        PyObject* f = PyCFunction_New(&entity_input_def, bound);
        Py_DECREF(bound);
        return f;
    }
    PyErr_Format(PyExc_AttributeError, "%s (%s) has no attribute '%s'", e->targetname().c_str(),
                 e->classname().c_str(), name);
    return nullptr;
}

int entity_setattr(PyObject* self, char* name, PyObject* value) {
    if (answering()) {
        return -1;
    }
    sim::Entity* e = live(self);
    if (!e) {
        return -1;
    }
    if (!value) {
        PyErr_Format(PyExc_AttributeError, "cannot delete %s", name);
        return -1;
    }
    if (sim::Character* c = e->character(); c && c->field(name)) {
        const long v = PyInt_AsLong(value);
        if (PyErr_Occurred()) {
            return -1;
        }
        c->set_field(name, static_cast<int>(v));
        return 0;
    }
    const auto text = to_text(value);
    if (!text) {
        return -1;
    }
    if (std::strcmp(name, "skin") == 0 && e->skin() >= 0) {
        // A field set, not an input: a hidden entity's skin changes too.
        g_host->world->call_input(e->id(), "Skin", *text, sim::kNoEntity, sim::kNoEntity);
    } else {
        e->set_value(name, *text);
    }
    return 0;
}

PyObject* entity_repr(PyObject* self) {
    const auto* o = reinterpret_cast<EntityObject*>(self);
    const sim::Entity* e = g_host && g_host->world && o->generation == g_host->generation
                               ? g_host->world->entity(o->id)
                               : nullptr;
    char buf[256];
    if (!e || e->removed()) {
        std::snprintf(buf, sizeof(buf), "<deleted entity #%u>", static_cast<unsigned>(o->id));
    } else {
        std::snprintf(buf, sizeof(buf), "<entity '%.100s' (%.100s) #%u>", e->targetname().c_str(),
                      e->classname().c_str(), static_cast<unsigned>(o->id));
    }
    return PyString_FromString(buf);
}

void entity_dealloc(PyObject* self) {
    PyObject_DEL(self);
}

// ---------------------------------------------------------------------------
// G: the scripts' global variables, kept across maps and saved with the game
// (vampire.dll's PyDataManager, its type at 0x1058fa08, made with InitMode 0
// as __main__.G at 0x1019a4b6). A variable never set reads as 0 (the shipped
// scripts read some 340 names without ever setting them first); `morgue` is
// a dictionary of the dead; `InitMode` a number kept on the object. As the
// original's, it is also a mapping: G["name"] reads and writes as G.name does
// (temple.py's idols, tutorial.py's saved state), len(G) counts the
// variables, and G.keys() lists them.

struct GlobalsObject {
    PyObject_HEAD
    PyObject* vars;
    PyObject* morgue;
    long init_mode;
};

PyTypeObject GlobalsType;
PyMappingMethods globals_mapping;

// ClearAll (0x1019b7b0): the variables, not the morgue.
PyObject* globals_ClearAll(PyObject* self, PyObject*) {
    PyDict_Clear(reinterpret_cast<GlobalsObject*>(self)->vars);
    return none();
}

// keys (0x1019b7e0): the variables' names.
PyObject* globals_keys(PyObject* self, PyObject*) {
    return PyDict_Keys(reinterpret_cast<GlobalsObject*>(self)->vars);
}

PyMethodDef globals_methods[] = {
    {cs("ClearAll"), globals_ClearAll, METH_VARARGS, cs("ClearAll(): forgets every variable")},
    {cs("keys"), globals_keys, METH_VARARGS, cs("keys(): the variables' names")},
    {nullptr, nullptr, 0, nullptr},
};

// The getattr (0x1019b3d0): InitMode, morgue, the methods, a variable, else 0.
PyObject* globals_getattr(PyObject* self, char* name) {
    auto* g = reinterpret_cast<GlobalsObject*>(self);
    if (std::strcmp(name, "InitMode") == 0) {
        return PyInt_FromLong(g->init_mode);
    }
    if (std::strcmp(name, "morgue") == 0) {
        Py_INCREF(g->morgue);
        return g->morgue;
    }
    for (PyMethodDef* m = globals_methods; m->ml_name; ++m) {
        if (std::strcmp(name, m->ml_name) == 0) {
            return PyCFunction_New(m, self);
        }
    }
    if (name[0] == '_' && name[1] == '_') {
        PyErr_SetString(PyExc_AttributeError, name);
        return nullptr;
    }
    if (PyObject* v = PyDict_GetItemString(g->vars, name)) {
        Py_INCREF(v);
        return v;
    }
    return PyInt_FromLong(0);
}

// The setattr (0x1019b570). *OpenBL's:* deleting a variable forgets it (the
// original stores a null in its dictionary, which no shipped script does).
int globals_setattr(PyObject* self, char* name, PyObject* value) {
    auto* g = reinterpret_cast<GlobalsObject*>(self);
    if (std::strcmp(name, "InitMode") == 0) {
        if (!value) {
            PyErr_SetString(PyExc_AttributeError, "InitMode cannot be deleted");
            return -1;
        }
        g->init_mode = PyInt_AsLong(value);
        return 0;
    }
    if (std::strcmp(name, "morgue") == 0) {
        PyErr_SetString(PyExc_AttributeError, "morgue cannot directly modified");
        return -1;
    }
    for (PyMethodDef* m = globals_methods; m->ml_name; ++m) {
        if (std::strcmp(name, m->ml_name) == 0) {
            PyErr_SetString(PyExc_AttributeError, "Cannot set method of PyDataManager");
            return -1;
        }
    }
    if (!value) {
        if (PyDict_DelItemString(g->vars, name) < 0) {
            PyErr_Clear();
        }
        return 0;
    }
    return PyDict_SetItemString(g->vars, name, value);
}

// The mapping (0x1058f9f8): len(G) is the variables' count (0x1019b790);
// G[key] with a string key is G.key (0x1019b4a0), any other key 0; G[key] =
// value with a string key sets G.key (0x1019b720). The original hands any
// other key to PyDict_SetItem on G itself, which fails as a bad call.
int globals_length(PyObject* self) {
    return PyObject_Size(reinterpret_cast<GlobalsObject*>(self)->vars);
}

PyObject* globals_subscript(PyObject* self, PyObject* key) {
    if (!PyString_Check(key)) {
        return PyInt_FromLong(0);
    }
    return globals_getattr(self, PyString_AsString(key));
}

int globals_ass_subscript(PyObject* self, PyObject* key, PyObject* value) {
    if (!PyString_Check(key)) {
        PyErr_SetString(PyExc_SystemError, "bad argument to internal function");
        return -1;
    }
    return globals_setattr(self, PyString_AsString(key), value);
}

// Its repr (0x1019b770): its variables'.
PyObject* globals_repr(PyObject* self) {
    return PyObject_Repr(reinterpret_cast<GlobalsObject*>(self)->vars);
}

void globals_dealloc(PyObject* self) {
    auto* g = reinterpret_cast<GlobalsObject*>(self);
    Py_XDECREF(g->vars);
    Py_XDECREF(g->morgue);
    PyObject_DEL(self);
}

// ---------------------------------------------------------------------------
// sys.stdout and sys.stderr: print statements and tracebacks go to the host's
// output. `softspace` is the attribute print keeps on its file.

struct OutputObject {
    PyObject_HEAD
    int softspace;
};

PyTypeObject OutputType;

PyObject* output_write(PyObject*, PyObject* args) {
    char* text = nullptr;
    int size = 0;
    if (!PyArg_ParseTuple(args, cs("s#:write"), &text, &size)) {
        return nullptr;
    }
    g_host->write(std::string_view(text, static_cast<std::size_t>(size)));
    return none();
}

PyObject* output_flush(PyObject*, PyObject* args) {
    if (!PyArg_ParseTuple(args, cs(":flush"))) {
        return nullptr;
    }
    return none();
}

PyMethodDef output_methods[] = {
    {cs("write"), output_write, METH_VARARGS, nullptr},
    {cs("flush"), output_flush, METH_VARARGS, nullptr},
    {nullptr, nullptr, 0, nullptr},
};

PyObject* output_getattr(PyObject* self, char* name) {
    if (std::strcmp(name, "softspace") == 0) {
        return PyInt_FromLong(reinterpret_cast<OutputObject*>(self)->softspace);
    }
    return Py_FindMethod(output_methods, self, name);
}

int output_setattr(PyObject* self, char* name, PyObject* value) {
    if (std::strcmp(name, "softspace") == 0 && value) {
        reinterpret_cast<OutputObject*>(self)->softspace = PyInt_AsLong(value);
        return PyErr_Occurred() ? -1 : 0;
    }
    PyErr_SetString(PyExc_AttributeError, name);
    return -1;
}

void output_dealloc(PyObject* self) {
    PyObject_DEL(self);
}

// ---------------------------------------------------------------------------
// The console as scripts reach it: `ccmd.NAME = "ARGS"` runs the console
// command NAME with those arguments (`__main__.ccmd.holster = ""`, the
// Unofficial Patch's `c.Lost = ""` for its aliases), and `cvar.NAME` is a
// console variable, read and set (`cvar.sv_runscale = 1.2`,
// `__main__.cvar.name` for the player's). The commands queue for the game to
// take; the variables are a table the game and the scripts fill.

struct ConsoleObject {
    PyObject_HEAD
    bool commands; // ccmd; else cvar.
};

PyTypeObject ConsoleType;

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

std::string text_of(PyObject* value) {
    PyObject* s = PyObject_Str(value);
    std::string out = s && PyString_Check(s) ? PyString_AsString(s) : std::string{};
    Py_XDECREF(s);
    PyErr_Clear();
    return out;
}

PyObject* console_getattr(PyObject* self, char* name) {
    if (reinterpret_cast<ConsoleObject*>(self)->commands) {
        // Read, `ccmd.NAME` runs the command with no arguments (engine.dll's
        // getattr, 0x200da640: sp_genesisdevice_1's trigger runs
        // `ccmd.createplayer`, character creation). The original then
        // returns NULL with no exception set, which Python reports as a
        // SystemError after the command is queued; OpenBL returns None.
        g_host->console_commands.push_back(name);
        return none();
    }
    // A number as a number, whole ones as int (engine.dll's getattr,
    // 0x200da690; a value that only starts with one stays text here).
    if (const auto it = g_host->cvars.find(lower(name)); it != g_host->cvars.end()) {
        const std::string& text = it->second;
        if (!text.empty() && text.find_first_not_of("0123456789+-.eE") == std::string::npos) {
            char* end = nullptr;
            const double value = std::strtod(text.c_str(), &end);
            if (end == text.c_str() + text.size() && std::isfinite(value)) {
                return std::abs(value) < 2147483648.0 && value == std::trunc(value)
                           ? PyInt_FromLong(static_cast<long>(value))
                           : PyFloat_FromDouble(value);
            }
        }
        return PyString_FromString(text.c_str());
    }
    PyErr_SetString(PyExc_AttributeError, name);
    return nullptr;
}

int console_setattr(PyObject* self, char* name, PyObject* value) {
    if (!value) {
        PyErr_SetString(PyExc_TypeError, "the console's names cannot be deleted");
        return -1;
    }
    const std::string text = text_of(value);
    if (reinterpret_cast<ConsoleObject*>(self)->commands) {
        g_host->console_commands.push_back(text.empty() ? std::string(name) : std::string(name) + " " + text);
    } else {
        g_host->cvars[lower(name)] = text;
        // The console's own of that name takes it too.
        g_host->console_commands.push_back(std::string(name) + " \"" + text + "\"");
    }
    return 0;
}

void console_dealloc(PyObject* self) {
    PyObject_DEL(self);
}

void init_type(PyTypeObject& t, const char* name, int size, destructor dealloc, getattrfunc get, setattrfunc set,
               reprfunc repr) {
    std::memset(&t, 0, sizeof(t));
    t.ob_refcnt = 1;
    t.ob_type = &PyType_Type;
    t.tp_name = cs(name);
    t.tp_basicsize = size;
    t.tp_dealloc = dealloc;
    t.tp_getattr = get;
    t.tp_setattr = set;
    t.tp_repr = repr;
    t.tp_flags = Py_TPFLAGS_DEFAULT;
}

// ---------------------------------------------------------------------------
// The `vampire` module: the engine functions scripts call.

sim::World* need_world() {
    if (!g_host->world) {
        PyErr_SetString(PyExc_RuntimeError, "no map is running");
    }
    return g_host->world;
}

PyObject* vampire_FindEntityByName(PyObject*, PyObject* args) {
    char* name = nullptr;
    if (!PyArg_ParseTuple(args, cs("s:FindEntityByName"), &name)) {
        return nullptr;
    }
    if (!g_host->world) {
        return none();
    }
    const auto found = g_host->world->find_by_name(name);
    if (found.empty()) {
        return none();
    }
    if (found.size() > 1) {
        // The original reports this too; the first one is taken.
        g_host->write("multiple entities named '" + std::string(name) + "'\n");
    }
    return wrap(found.front());
}

PyObject* vampire_FindEntitiesByName(PyObject*, PyObject* args) {
    char* name = nullptr;
    if (!PyArg_ParseTuple(args, cs("s:FindEntitiesByName"), &name)) {
        return nullptr;
    }
    return wrap_all(g_host->world ? g_host->world->find_by_name(name) : std::vector<sim::EntityId>{});
}

PyObject* vampire_FindEntitiesByClass(PyObject*, PyObject* args) {
    char* name = nullptr;
    if (!PyArg_ParseTuple(args, cs("s:FindEntitiesByClass"), &name)) {
        return nullptr;
    }
    if (g_host->world && formats::iequals(name, "viewmodel")) {
        g_host->world->make_view_models();
    }
    return wrap_all(g_host->world ? g_host->world->find_by_class(name) : std::vector<sim::EntityId>{});
}

PyObject* vampire_FindPlayer(PyObject*, PyObject* args) {
    if (!PyArg_ParseTuple(args, cs(":FindPlayer"))) {
        return nullptr;
    }
    const sim::Player* player = g_host->world ? g_host->world->player() : nullptr;
    return player ? wrap(player->id()) : none();
}

PyObject* vampire_ScheduleTask(PyObject*, PyObject* args) {
    if (answering()) {
        return nullptr;
    }
    double delay = 0;
    char* statement = nullptr;
    if (!PyArg_ParseTuple(args, cs("ds:ScheduleTask"), &delay, &statement)) {
        return nullptr;
    }
    sim::World* world = need_world();
    if (!world) {
        return nullptr;
    }
    world->queue_script(statement, delay, {});
    return none();
}

PyObject* vampire_ChangeMap(PyObject*, PyObject* args) {
    if (answering()) {
        return nullptr;
    }
    double delay = 0;
    char* landmark = nullptr;
    char* trigger = nullptr;
    if (!PyArg_ParseTuple(args, cs("dss:ChangeMap"), &delay, &landmark, &trigger)) {
        return nullptr;
    }
    // The trigger_changelevel names the map; the player arrives at `landmark`.
    sim::World* world = need_world();
    if (!world) {
        return nullptr;
    }
    // CBasePlayer's side of it (0x1023c760) first finds both by name, the
    // landmark as a CBaseLandmark and the trigger as a CChangeLevel, and
    // without either says so and does nothing: no fade, no change. Prelude
    // II's bp_intro_1 can ask for a trigger only its start map has.
    bool has_trigger = false;
    for (const sim::EntityId id : world->find(trigger)) {
        const sim::Entity* e = world->entity(id);
        has_trigger = has_trigger || (e && sim::iequals(e->classname(), "trigger_changelevel"));
    }
    if (const bool has_landmark = world->landmark(landmark).has_value(); !has_landmark || !has_trigger) {
        g_host->write("FadoutLevelChange could not find teleport point: " +
                      std::string(has_landmark ? trigger : landmark) + "!\n");
        return none();
    }
    // The screen fades to black over the delay, kept within 0.1 and 10 s,
    // and the map changes when it has.
    delay = std::clamp(delay, 0.1, 10.0);
    world->fade_out(static_cast<float>(delay));
    // Then the player finds the trigger by name and calls its ChangeLevelNow
    // (0x1023cb8b), not an input: a hidden one changes the level too.
    // sp_theatre's tutorial_change and sp_ninesintro's trig_to_LA are.
    world->queue_direct_input(trigger, "ChangeLevel", landmark, delay, sim::kNoEntity, sim::kNoEntity);
    return none();
}

PyObject* vampire_CreateEntityNoSpawn(PyObject*, PyObject* args) {
    if (answering()) {
        return nullptr;
    }
    char* classname = nullptr;
    float origin[3], angles[3];
    if (!PyArg_ParseTuple(args, cs("s(fff)(fff):CreateEntityNoSpawn"), &classname, &origin[0], &origin[1],
                          &origin[2], &angles[0], &angles[1], &angles[2])) {
        return nullptr;
    }
    sim::World* world = need_world();
    if (!world) {
        return nullptr;
    }
    return wrap(world->create({{"classname", classname}, {"origin", format_vector(origin)},
                               {"angles", format_vector(angles)}}));
}

PyObject* vampire_CallEntitySpawn(PyObject*, PyObject* args) {
    if (answering()) {
        return nullptr;
    }
    PyObject* entity = nullptr;
    if (!PyArg_ParseTuple(args, cs("O:CallEntitySpawn"), &entity)) {
        return nullptr;
    }
    if (!is_entity(entity)) {
        PyErr_SetString(PyExc_TypeError, "object is not an entity");
        return nullptr;
    }
    const sim::Entity* e = live(entity);
    if (!e) {
        return nullptr;
    }
    g_host->world->spawn(e->id());
    return none();
}

PyObject* vampire_OneOfSet(PyObject*, PyObject* args) {
    int which = 0, of = 0;
    if (!PyArg_ParseTuple(args, cs("ii:OneOfSet"), &which, &of)) {
        return nullptr;
    }
    // 1 for one of `of` choices a frame (0x10196c50: the engine's frame
    // count modulo `of` against which - 1), so of the replies offered
    // together, exactly one of a set shows.
    const bool on = of > 0 && static_cast<long long>(g_host->frame % static_cast<std::uint64_t>(of)) == which - 1;
    return PyInt_FromLong(on ? 1 : 0);
}

PyObject* vampire_IsPCMalk(PyObject*, PyObject*) {
    // 0x10196bb0: None with no player; else 1 if the player's character
    // template (GetCharTemplate, 0x10337860) is Player_Malkavian. OpenBL
    // reads the clan, which that template gives. The news stories and their
    // Malkavian takes test it (Newscaster_Main.txt, Newscaster_Side.txt).
    const sim::Player* player = g_host->world ? g_host->world->player() : nullptr;
    if (!player) {
        return none();
    }
    const sim::Character* pc = player->character();
    return PyInt_FromLong(pc && pc->current("Clan") == *sim::clan_number("Malkavian") ? 1 : 0);
}

// OpenBL's: a setting of a mod's openbl/settings.txt, an int, a float or a
// string by its text, as a cvar.
PyObject* vampire_ModSetting(PyObject*, PyObject* args) {
    char *mod = nullptr, *name = nullptr;
    if (!PyArg_ParseTuple(args, cs("ss:ModSetting"), &mod, &name)) {
        return nullptr;
    }
    const auto value = g_host->mod_settings ? g_host->mod_settings(mod, name) : std::nullopt;
    return value ? to_python(*value) : none();
}

PyObject* vampire_SquadSeesPlayer(PyObject*, PyObject* args) {
    char* name = nullptr;
    if (!PyArg_ParseTuple(args, cs("s:SquadSeesPlayer"), &name)) {
        return nullptr;
    }
    // 0x10196f30: 1 if an NPC within 4096 units of the player, in the squad
    // of that name (without case), has the player in its view cone
    // (FInViewCone: no line of sight is asked for). No shipped script
    // calls it. (The original reads the squad's name of every NPC there, in
    // a squad or not, and so would fault at one in none; OpenBL passes
    // over those.) The cameras are NPCs too.
    sim::World* world = g_host->world;
    const sim::Player* player = world ? world->player() : nullptr;
    if (!player) {
        return PyInt_FromLong(0);
    }
    const formats::Vec3 at = player->feet();
    const auto sees = [&](const std::vector<sim::EntityId>& ids) {
        for (const sim::EntityId id : ids) {
            const sim::Entity* e = world->entity(id);
            if (!e || e->removed()) {
                continue;
            }
            const formats::Vec3 o = e->position();
            const float dx = o[0] - at[0], dy = o[1] - at[1], dz = o[2] - at[2];
            const std::string_view squad = world->squads().squad_of(id);
            if (dx * dx + dy * dy + dz * dz > 4096.0f * 4096.0f || squad.empty() ||
                !sim::iequals(squad, name)) {
                continue;
            }
            if (world->perception().player_in_view_cone(*world, id)) {
                return true;
            }
        }
        return false;
    };
    return PyInt_FromLong(sees(world->ids_of<sim::Npc>()) || sees(world->ids_of<sim::NpcCamera>()) ? 1 : 0);
}

PyMethodDef vampire_functions[] = {
    {cs("FindEntityByName"), vampire_FindEntityByName, METH_VARARGS,
     cs("FindEntityByName(name) -> the entity so named, or None")},
    {cs("FindEntitiesByName"), vampire_FindEntitiesByName, METH_VARARGS,
     cs("FindEntitiesByName(name) -> a list of the entities so named")},
    {cs("FindEntitiesByClass"), vampire_FindEntitiesByClass, METH_VARARGS,
     cs("FindEntitiesByClass(classname) -> a list of the entities of that class")},
    {cs("FindPlayer"), vampire_FindPlayer, METH_VARARGS, cs("FindPlayer() -> the player, or None")},
    {cs("ScheduleTask"), vampire_ScheduleTask, METH_VARARGS,
     cs("ScheduleTask(delay, statement): runs the statement after delay seconds")},
    {cs("ChangeMap"), vampire_ChangeMap, METH_VARARGS,
     cs("ChangeMap(delay, landmark, trigger): goes to the trigger's map, arriving at the landmark")},
    {cs("CreateEntityNoSpawn"), vampire_CreateEntityNoSpawn, METH_VARARGS,
     cs("CreateEntityNoSpawn(classname, origin, angles) -> a new entity, not yet spawned")},
    {cs("CallEntitySpawn"), vampire_CallEntitySpawn, METH_VARARGS,
     cs("CallEntitySpawn(entity): spawns an entity made by CreateEntityNoSpawn")},
    {cs("OneOfSet"), vampire_OneOfSet, METH_VARARGS,
     cs("OneOfSet(which, of) -> 1 for one of `of` choices, changing each frame")},
    {cs("IsPCMalk"), vampire_IsPCMalk, METH_VARARGS, cs("Returns 1 if the player is Malkavian, otherwise returns 0.")},
    {cs("ModSetting"), vampire_ModSetting, METH_VARARGS,
     cs("ModSetting(mod, name): what the player has set of a mod for OpenBL, None if it has no such setting.")},
    {cs("SquadSeesPlayer"), vampire_SquadSeesPlayer, METH_VARARGS,
     cs("Returns 1 if NPCs in the squad can see the player.")},
    {nullptr, nullptr, 0, nullptr},
};

// ---------------------------------------------------------------------------
// Imports: __import__ is wrapped so that modules not yet loaded are looked
// for in the game's file system (each search directory's NAME.py, else
// NAME.pyc) before Python's own import runs; sys.path stays empty, so Python
// never reads the disk itself. Built-in modules go straight through.

bool is_builtin_module(const std::string& name) {
    for (const _inittab* p = PyImport_Inittab; p->name; ++p) {
        if (name == p->name) {
            return true;
        }
    }
    return false;
}

bool module_loaded(const std::string& name) {
    return PyDict_GetItemString(PyImport_GetModuleDict(), cs(name.c_str())) != nullptr;
}

// Loads into sys.modules what Python's own import then finds there: the
// dotted name part by part, packages (a directory with __init__.py) and
// their submodules, and the names of `fromlist` that are submodules. As
// Python 2 resolves a bare name from inside a package, the importing
// package's own submodule of that name comes first (the Unofficial Patch's
// zvtool modules import each other so). False with the exception set.
bool load_for_import(const std::string& name, PyObject* globals, PyObject* fromlist) {
    std::vector<std::string> parts;
    for (std::size_t start = 0;;) {
        const auto dot = name.find('.', start);
        parts.push_back(name.substr(start, dot == std::string::npos ? std::string::npos : dot - start));
        if (dot == std::string::npos) {
            break;
        }
        start = dot + 1;
    }
    // The importing module's package (Python's get_parent): itself if it is
    // one (__path__ among its globals), else its name before the last dot.
    std::string package;
    if (globals && PyDict_Check(globals)) {
        if (PyObject* n = PyDict_GetItemString(globals, cs("__name__")); n && PyString_Check(n)) {
            package = PyString_AsString(n);
            if (!PyDict_GetItemString(globals, cs("__path__"))) {
                const auto dot = package.rfind('.');
                package = dot == std::string::npos ? std::string{} : package.substr(0, dot);
            }
        }
    }
    std::string full;
    if (!package.empty()) {
        const std::string relative = package + "." + parts[0];
        if (!module_loaded(relative) && g_host->load_submodule(package, parts[0]) < 0) {
            return false;
        }
        if (module_loaded(relative)) {
            full = relative;
        }
    }
    if (full.empty()) {
        full = parts[0];
        if (!full.empty() && !module_loaded(full) && !is_builtin_module(full) && g_host->load_module(full) < 0) {
            return false;
        }
    }
    for (std::size_t i = 1; i < parts.size() && module_loaded(full); ++i) {
        if (!module_loaded(full + "." + parts[i]) && g_host->load_submodule(full, parts[i]) < 0) {
            return false;
        }
        full += "." + parts[i];
    }
    if (fromlist && PySequence_Check(fromlist) && module_loaded(full)) {
        const int count = PySequence_Size(fromlist);
        for (int i = 0; i < count; ++i) {
            PyObject* item = PySequence_GetItem(fromlist, i);
            bool ok = true;
            if (item && PyString_Check(item)) {
                const std::string child = PyString_AsString(item);
                ok = child == "*" || module_loaded(full + "." + child) || g_host->load_submodule(full, child) >= 0;
            }
            Py_XDECREF(item);
            if (!ok) {
                return false;
            }
        }
    }
    return true;
}

PyObject* host_import(PyObject*, PyObject* args) {
    char* name = nullptr;
    PyObject *globals = nullptr, *locals = nullptr, *fromlist = nullptr;
    if (!PyArg_ParseTuple(args, cs("s|OOO:__import__"), &name, &globals, &locals, &fromlist)) {
        return nullptr;
    }
    if (!load_for_import(name, globals, fromlist)) {
        return nullptr;
    }
    return PyObject_CallObject(g_host->builtin_import, args);
}

// ---------------------------------------------------------------------------
// The module `openbl`, for mods' scripts (docs/MODS.md#events).

// A mod's module's __name__, which no import can say. (Not with the id's
// dots, by which Python would take it for one in a package.)
std::string mod_module(std::string id) {
    std::replace(id.begin(), id.end(), '.', '/');
    return "mod:" + id;
}

std::optional<std::string> literal_of(PyObject* value, PyObject* scope);

sim::Entity* live_argument(PyObject* args, const char* format, char** text = nullptr) {
    PyObject* o = nullptr;
    if (!(text ? PyArg_ParseTuple(args, cs(format), &o, text) : PyArg_ParseTuple(args, cs(format), &o))) {
        return nullptr;
    }
    if (!is_entity(o)) {
        PyErr_SetString(PyExc_TypeError, "an entity is needed");
        return nullptr;
    }
    return live(o);
}

sim::Character* character_of(sim::Entity& e) {
    return e.character() ? e.character() : g_host->world->character(e.id());
}

formats::CharTemplate stats_of(const sim::Entity& e) {
    const auto& templates = g_host->world->rules()->templates;
    if (const sim::Character* c = e.character()) {
        return formats::resolve_char_template(templates, c->clan_template());
    }
    auto t = formats::resolve_char_template(templates, e.value("stattemplate"));
    return t.template_name.empty() ? formats::resolve_char_template(templates, "NPCGeneric") : t;
}

// The entity, if it is a character; else an error is set.
sim::Entity* character_argument(PyObject* args, const char* format, char** text = nullptr) {
    sim::Entity* e = live_argument(args, format, text);
    if (e && (!g_host->world->rules() || !character_of(*e))) {
        PyErr_SetString(PyExc_TypeError, "an NPC or the player is needed");
        return nullptr;
    }
    return e;
}

PyObject* openbl_clan_of(PyObject*, PyObject* args) {
    const sim::Entity* e = character_argument(args, "O:clan_of");
    if (!e) {
        return nullptr;
    }
    const std::string clan = e->character() ? e->character()->clan() : std::string(formats::vdata_field(stats_of(*e).general, "Clan"));
    return PyString_FromString(clan.empty() ? "None" : clan.c_str());
}

PyObject* openbl_template_of(PyObject*, PyObject* args) {
    const sim::Entity* e = character_argument(args, "O:template_of");
    return e ? PyString_FromString(stats_of(*e).template_name.c_str()) : nullptr;
}

PyObject* openbl_is_vampire(PyObject*, PyObject* args) {
    const sim::Entity* e = character_argument(args, "O:is_vampire");
    return e ? PyInt_FromLong(std::atoi(std::string(formats::vdata_field(stats_of(*e).general, "Kindred")).c_str()) != 0) : nullptr;
}

PyObject* openbl_stat_of(PyObject*, PyObject* args) {
    char* name = nullptr;
    sim::Entity* e = character_argument(args, "Os:stat_of", &name);
    if (!e) {
        return nullptr;
    }
    if (!g_host->world->rules()->stat(name)) {
        PyErr_Format(PyExc_ValueError, "there is no stat %.100s", name);
        return nullptr;
    }
    return PyInt_FromLong(character_of(*e)->current(name));
}

PyObject* openbl_notice(PyObject*, PyObject* args) {
    char* text = nullptr;
    if (!PyArg_ParseTuple(args, cs("s:notice"), &text)) {
        return nullptr;
    }
    sim::World* world = need_world();
    if (!world) {
        return nullptr;
    }
    world->notice(text);
    return none();
}

PyObject* openbl_map_name(PyObject*, PyObject* args) {
    return PyArg_ParseTuple(args, cs(":map_name")) ? PyString_FromString(g_host->map_name.c_str()) : nullptr;
}

PyObject* openbl_mod_played(PyObject*, PyObject* args) {
    char* id = nullptr;
    if (!PyArg_ParseTuple(args, cs("s:mod_played"), &id)) {
        return nullptr;
    }
    const auto& ids = g_host->mods_played;
    return PyInt_FromLong(std::any_of(ids.begin(), ids.end(), [&](const std::string& s) { return sim::iequals(s, id); }));
}

// after(seconds, function, ...): a function of the script's top level, by
// its name, so that a save can keep the call; its arguments so too.
PyObject* openbl_after(PyObject*, PyObject* args) {
    const int count = PyTuple_Size(args);
    PyObject* function = count >= 2 ? PyTuple_GetItem(args, 1) : nullptr;
    const double seconds = count >= 1 ? PyFloat_AsDouble(PyTuple_GetItem(args, 0)) : 0;
    if (PyErr_Occurred()) {
        return nullptr;
    }
    if (!function || !PyFunction_Check(function)) {
        PyErr_SetString(PyExc_TypeError, "after(seconds, function, ...): a function of the script's own is needed");
        return nullptr;
    }
    PyObject* globals = PyFunction_GetGlobals(function);
    const auto mod = std::find_if(g_host->mods.begin(), g_host->mods.end(), [&](const auto& m) { return m.second.dict == globals; });
    const std::string name = PyString_AsString(reinterpret_cast<PyFunctionObject*>(function)->func_name);
    if (mod == g_host->mods.end() || PyDict_GetItemString(globals, cs(name.c_str())) != function) {
        PyErr_Format(PyExc_TypeError, "after: %.100s is no function of the top level of the mod's script", name.c_str());
        return nullptr;
    }
    PyObject* rest = PyTuple_GetSlice(args, 2, count);
    if (!rest) {
        return nullptr;
    }
    const auto literal = literal_of(rest, g_host->main_dict);
    Py_DECREF(rest);
    if (!literal) {
        PyErr_SetString(PyExc_ValueError,
                        "after: its arguments can be numbers, texts, and lists of them; for an entity give its name");
        return nullptr;
    }
    if (g_host->mod_timers.size() < 1000) {
        g_host->mod_timers.push_back({mod->first, std::max(seconds, 0.0), name, *literal});
    }
    return none();
}

// A number or a text as the interface shows it; nothing for anything else.
std::optional<std::string> shown_text(PyObject* value) {
    if (value == Py_None) {
        return std::string();
    }
    if (PyString_Check(value)) {
        return std::string(PyString_AsString(value), static_cast<std::size_t>(PyString_Size(value)));
    }
    if (PyInt_Check(value)) {
        return std::to_string(PyInt_AsLong(value));
    }
    if (PyLong_Check(value) || PyFloat_Check(value)) {
        PyObject* real = PyNumber_Float(value);
        if (!real) {
            return std::nullopt;
        }
        char buf[40];
        std::snprintf(buf, sizeof(buf), "%.6g", PyFloat_AsDouble(real));
        Py_DECREF(real);
        return std::string(buf);
    }
    return std::nullopt;
}

std::string lower_key(std::string key) {
    for (char& c : key) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return key;
}

// The mod whose script calls, and that it has an element of this name.
bool of_caller(const char* function, const char* element, PythonHost::ModShow& out) {
    PyObject* globals = PyEval_GetGlobals();
    const auto mod = std::find_if(g_host->mods.begin(), g_host->mods.end(), [&](const auto& m) { return m.second.dict == globals; });
    if (mod == g_host->mods.end()) {
        PyErr_Format(PyExc_RuntimeError, "%.20s is for a mod's own script, openbl/main.py", function);
        return false;
    }
    out.mod = mod->first;
    out.element = lower_key(element);
    const auto& names = g_host->mod_elements[mod->first];
    if (std::find(names.begin(), names.end(), out.element) == names.end()) {
        PyErr_Format(PyExc_ValueError, "%.20s: there is no element %.100s in openbl/interface.txt", function, element);
        return false;
    }
    return true;
}

PyObject* openbl_show(PyObject*, PyObject* args, PyObject* keywords) {
    char* element = nullptr;
    PythonHost::ModShow show;
    if (!PyArg_ParseTuple(args, cs("s:show"), &element) || !of_caller("show", element, show)) {
        return nullptr;
    }
    PyObject *key = nullptr, *value = nullptr;
    int pos = 0;
    const auto refuse = [&](const char* why) -> PyObject* {
        PyErr_Format(PyExc_TypeError, "show: %.100s %.200s", PyString_AsString(key), why);
        return nullptr;
    };
    while (keywords && PyDict_Next(keywords, &pos, &key, &value)) {
        PythonHost::ShownValue shown;
        if (const auto text = shown_text(value)) {
            shown.text = *text;
        } else if (PyList_Check(value) || PyTuple_Check(value)) {
            shown.list = true;
            const int count = std::min(PySequence_Length(value), 1000);
            for (int i = 0; i < count; ++i) {
                PyObject* entry = PyList_Check(value) ? PyList_GetItem(value, i) : PyTuple_GetItem(value, i);
                std::map<std::string, std::string> row;
                if (const auto text = shown_text(entry)) {
                    row["item"] = *text;
                } else if (PyDict_Check(entry)) {
                    PyObject *k = nullptr, *v = nullptr;
                    for (int at = 0; PyDict_Next(entry, &at, &k, &v);) {
                        const auto field = shown_text(v);
                        if (!PyString_Check(k) || !field) {
                            return refuse("has an entry whose names are not texts, or whose values are not texts and numbers");
                        }
                        row[lower_key(PyString_AsString(k))] = *field;
                    }
                } else {
                    return refuse("is a list, whose entries can be texts, numbers and dictionaries of them");
                }
                shown.rows.push_back(std::move(row));
            }
        } else {
            return refuse("can be a number, a text or a list; for an entity give its name");
        }
        show.values[lower_key(PyString_AsString(key))] = std::move(shown);
    }
    if (g_host->mod_shows.size() < 1000) {
        g_host->mod_shows.push_back(std::move(show));
    }
    return none();
}

PyObject* openbl_hide(PyObject*, PyObject* args) {
    char* element = nullptr;
    PythonHost::ModShow show;
    if (!PyArg_ParseTuple(args, cs("s:hide"), &element) || !of_caller("hide", element, show)) {
        return nullptr;
    }
    show.on = false;
    if (g_host->mod_shows.size() < 1000) {
        g_host->mod_shows.push_back(std::move(show));
    }
    return none();
}

PyMethodDef openbl_functions[] = {
    {cs("show"), reinterpret_cast<PyCFunction>(openbl_show), METH_VARARGS | METH_KEYWORDS,
     cs("show(element, key=value, ...): shows an element of openbl/interface.txt, with these values")},
    {cs("hide"), openbl_hide, METH_VARARGS, cs("hide(element): takes it away again")},
    {cs("after"), openbl_after, METH_VARARGS, cs("after(seconds, function, ...): calls the function after that time")},
    {cs("notice"), openbl_notice, METH_VARARGS, cs("notice(text): a line for the player at the top left")},
    {cs("clan_of"), openbl_clan_of, METH_VARARGS, cs("clan_of(character) -> \"Brujah\"; \"None\" for a mortal")},
    {cs("is_vampire"), openbl_is_vampire, METH_VARARGS, cs("is_vampire(character) -> 1 or 0")},
    {cs("template_of"), openbl_template_of, METH_VARARGS, cs("template_of(character) -> its TemplateName")},
    {cs("stat_of"), openbl_stat_of, METH_VARARGS, cs("stat_of(character, name) -> the stat, ability or discipline now")},
    {cs("map_name"), openbl_map_name, METH_VARARGS, cs("map_name() -> \"sm_hub_1\"")},
    {cs("mod_played"), openbl_mod_played, METH_VARARGS, cs("mod_played(id) -> 1 if that mod is played")},
    {nullptr, nullptr, 0, nullptr},
};

PyMethodDef host_import_def = {cs("__import__"), host_import, METH_VARARGS, nullptr};

bool is_identifier(std::string_view name) {
    if (name.empty() || std::isdigit(static_cast<unsigned char>(name[0]))) {
        return false;
    }
    for (char c : name) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_') {
            return false;
        }
    }
    return true;
}

} // namespace

// Compiles DIR/NAME.py (else DIR/NAME.pyc) into the module `full_name`
// in sys.modules; as a `package`, DIR/NAME/__init__.py (else .pyc) into a
// package whose __path__ is that directory. 1 if loaded, 0 if no such
// file, -1 if it raised (the exception is set).
int PythonHost::Impl::load_from(const std::string& dir, const std::string& name, const std::string& full_name,
                                bool package) {
    const std::string base = dir + "/" + name;
    const std::string stem = package ? base + "/__init__" : base;
    PyObject* code = nullptr;
    std::string path;
    if (auto source = read(stem + ".py")) {
        path = stem + ".py";
        code = Py_CompileString(cs(unix_lines(*source).c_str()), cs(path.c_str()), Py_file_input);
        if (!code) {
            return -1;
        }
    } else if (auto compiled = read(stem + ".pyc")) {
        path = stem + ".pyc";
        const auto magic = static_cast<unsigned long>(PyImport_GetMagicNumber());
        const auto* bytes = reinterpret_cast<const unsigned char*>(compiled->data());
        if (compiled->size() < 8 ||
            (bytes[0] | bytes[1] << 8 | static_cast<unsigned long>(bytes[2]) << 16 |
             static_cast<unsigned long>(bytes[3]) << 24) != magic) {
            PyErr_Format(PyExc_ImportError, "Bad magic number in %s", path.c_str());
            return -1;
        }
        code = PyMarshal_ReadObjectFromString(cs(compiled->data() + 8), static_cast<int>(compiled->size() - 8));
        if (!code) {
            return -1;
        }
        if (!PyCode_Check(code)) {
            Py_DECREF(code);
            PyErr_Format(PyExc_ImportError, "Non-code object in %s", path.c_str());
            return -1;
        }
    } else {
        return 0;
    }
    if (package) {
        // Made before it runs, so that its __init__ can import its own
        // submodules; PyImport_ExecCodeModuleEx then fills the same module.
        PyObject* module = PyImport_AddModule(cs(full_name.c_str()));
        PyObject* dirs = Py_BuildValue(cs("[s]"), base.c_str());
        if (!module || !dirs || PyDict_SetItemString(PyModule_GetDict(module), cs("__path__"), dirs) < 0) {
            Py_XDECREF(dirs);
            Py_DECREF(code);
            return -1;
        }
        Py_DECREF(dirs);
    }
    PyObject* module = PyImport_ExecCodeModuleEx(cs(full_name.c_str()), code, cs(path.c_str()));
    Py_DECREF(code);
    if (!module) {
        return -1;
    }
    Py_DECREF(module);
    ++stats.imports;
    return 1;
}

// Loads NAME from the search path into sys.modules: a module from any
// directory before a package from any (the level scripts' directories hold
// no __init__.py, but a mod's could). 1 if loaded, 0 if no such file, -1 if
// it raised.
int PythonHost::Impl::load_module(const std::string& name) {
    for (const bool package : {false, true}) {
        for (const std::string& dir : search_path) {
            if (const int loaded = load_from(dir, name, name, package)) {
                return loaded;
            }
        }
    }
    return 0;
}

// Loads a package's submodule from the directories of its __path__, as
// PARENT.CHILD in sys.modules and the package's attribute CHILD. 1 if
// loaded, 0 if the parent is no package or has no such file, -1 if it
// raised.
int PythonHost::Impl::load_submodule(const std::string& parent_name, const std::string& child) {
    PyObject* parent = PyDict_GetItemString(PyImport_GetModuleDict(), cs(parent_name.c_str()));
    if (!parent || !PyModule_Check(parent)) {
        return 0;
    }
    PyObject* dirs = PyDict_GetItemString(PyModule_GetDict(parent), cs("__path__"));
    if (!dirs || !PyList_Check(dirs)) {
        return 0;
    }
    const std::string full_name = parent_name + "." + child;
    for (const bool package : {false, true}) {
        for (int i = 0; i < PyList_Size(dirs); ++i) {
            PyObject* dir = PyList_GetItem(dirs, i);
            if (!dir || !PyString_Check(dir)) {
                continue;
            }
            const int loaded = load_from(PyString_AsString(dir), child, full_name, package);
            if (loaded < 0) {
                return -1;
            }
            if (loaded > 0) {
                if (PyObject* module = PyDict_GetItemString(PyImport_GetModuleDict(), cs(full_name.c_str()))) {
                    PyObject_SetAttrString(parent, cs(child.c_str()), module);
                }
                return 1;
            }
        }
    }
    return 0;
}

void PythonHost::Impl::report_error(std::string_view what) {
    ++stats.errors;
    write("Python error in " + std::string(what) + ":\n");
    // SystemExit would end the process (PyErr_Print calls exit).
    if (PyErr_ExceptionMatches(PyExc_SystemExit)) {
        PyErr_Clear();
        write("SystemExit ignored\n");
        return;
    }
    PyErr_Print();
}

void PythonHost::Impl::clear_entities() {
    for (auto& [id, object] : entities) {
        Py_DECREF(object);
    }
    entities.clear();
}

PythonHost::PythonHost(FileReader read, OutputSink output, const std::string& mod_dir,
                       std::unique_ptr<vfs::ScriptFiles> files)
    : impl_(std::make_unique<Impl>()) {
    if (g_host) {
        throw std::logic_error("only one Python host may exist at a time");
    }
    impl_->read = std::move(read);
    impl_->files = std::move(files);
    impl_->output = output ? std::move(output) : [](std::string_view text) {
        std::fwrite(text.data(), 1, text.size(), stdout);
    };
    g_host = impl_.get();

    static bool types_ready = false;
    if (!types_ready) {
        init_type(EntityType, "Entity", sizeof(EntityObject), entity_dealloc, entity_getattr, entity_setattr,
                  entity_repr);
        init_type(GlobalsType, "PyDataManager", sizeof(GlobalsObject), globals_dealloc, globals_getattr,
                  globals_setattr, globals_repr);
        globals_mapping.mp_length = globals_length;
        globals_mapping.mp_subscript = globals_subscript;
        globals_mapping.mp_ass_subscript = globals_ass_subscript;
        GlobalsType.tp_as_mapping = &globals_mapping;
        init_type(OutputType, "output", sizeof(OutputObject), output_dealloc, output_getattr, output_setattr,
                  nullptr);
        init_type(ConsoleType, "console", sizeof(ConsoleObject), console_dealloc, console_getattr, console_setattr,
                  nullptr);
        types_ready = true;
    }

    Py_NoSiteFlag = 1;
    Py_Initialize();

    PyObject* out = reinterpret_cast<PyObject*>(PyObject_NEW(OutputObject, &OutputType));
    reinterpret_cast<OutputObject*>(out)->softspace = 0;
    PySys_SetObject(cs("stdout"), out);
    PySys_SetObject(cs("stderr"), out);
    Py_DECREF(out);
    PyObject* path = PyList_New(0);
    PySys_SetObject(cs("path"), path);
    Py_DECREF(path);
    PyObject* argv = Py_BuildValue(cs("[s]"), "");
    PySys_SetObject(cs("argv"), argv);
    Py_DECREF(argv);
    PyObject* moddir = PyString_FromString(mod_dir.c_str());
    PySys_SetObject(cs("moddir"), moddir);
    Py_DECREF(moddir);

    PyObject* builtins = PyImport_ImportModule(cs("__builtin__"));
    PyObject* builtins_dict = PyModule_GetDict(builtins);
    impl_->builtin_import = PyDict_GetItemString(builtins_dict, cs("__import__"));
    Py_INCREF(impl_->builtin_import);
    PyObject* hook = PyCFunction_New(&host_import_def, nullptr);
    PyDict_SetItemString(builtins_dict, cs("__import__"), hook);
    Py_DECREF(hook);
    Py_DECREF(builtins);

    PyObject* vampire = Py_InitModule4(cs("vampire"), vampire_functions,
                                       cs("The engine's functions for game scripts."), nullptr, PYTHON_API_VERSION);
    for (const bool commands : {true, false}) {
        auto* console = PyObject_NEW(ConsoleObject, &ConsoleType);
        console->commands = commands;
        PyModule_AddObject(vampire, cs(commands ? "ccmd" : "cvar"), reinterpret_cast<PyObject*>(console));
    }
    {
        PyObject* dict = PyDict_New();
        PyObject* name = PyString_FromString(cs("Character"));
        impl_->character_class = PyClass_New(nullptr, dict, name);
        Py_DECREF(dict);
        Py_DECREF(name);
        Py_INCREF(impl_->character_class);
        PyModule_AddObject(vampire, cs("Character"), impl_->character_class);
    }
    Py_InitModule4(cs("openbl"), openbl_functions, cs("For the scripts of mods for OpenBL."), nullptr, PYTHON_API_VERSION);
    install_files(impl_->files.get());

    impl_->main_dict = PyModule_GetDict(PyImport_AddModule(cs("__main__")));
    auto* g = PyObject_NEW(GlobalsObject, &GlobalsType);
    g->vars = PyDict_New();
    g->morgue = PyDict_New();
    g->init_mode = 0;
    PyDict_SetItemString(impl_->main_dict, cs("G"), reinterpret_cast<PyObject*>(g));
    Py_DECREF(g);

    if (PyErr_Occurred()) {
        impl_->report_error("the interpreter's start");
    }
    exec("import __main__");
    exec("from vampire import *");
    if (impl_->read("python/vamputil.py") || impl_->read("python/vamputil.pyc")) {
        exec("from vamputil import *");
    }
}

PythonHost::~PythonHost() {
    openbl_script_check = nullptr;
    impl_->clear_entities();
    Py_XDECREF(impl_->builtin_import);
    Py_XDECREF(impl_->character_class);
    impl_->builtin_import = nullptr;
    Py_Finalize();
    g_host = nullptr;
}

void PythonHost::bind(sim::World* world) {
    impl_->clear_entities();
    impl_->world = world;
    ++impl_->generation;
}

bool PythonHost::load_level(std::string_view name) {
    if (!is_identifier(name)) {
        impl_->write("level script name is not a module name: " + std::string(name) + "\n");
        ++impl_->stats.errors;
        return false;
    }
    const std::string dir = "python/" + std::string(name);
    if (std::find(impl_->search_path.begin(), impl_->search_path.end(), dir) == impl_->search_path.end()) {
        impl_->search_path.push_back(dir);
    }
    return exec("from " + std::string(name) + " import *");
}

void PythonHost::run(std::string_view statement, const sim::ScriptContext&) {
    exec(statement);
}

bool PythonHost::exec(std::string_view source) {
    const Unlimited unlimited;
    ++impl_->stats.statements;
    PyObject* result =
        PyRun_String(cs(unix_lines(source).c_str()), Py_file_input, impl_->main_dict, impl_->main_dict);
    if (!result) {
        impl_->report_error("'" + std::string(source) + "'");
        return false;
    }
    Py_DECREF(result);
    return true;
}

bool PythonHost::exec_single(std::string_view source) {
    const Unlimited unlimited;
    ++impl_->stats.statements;
    PyObject* result =
        PyRun_String(cs(unix_lines(source).c_str()), Py_single_input, impl_->main_dict, impl_->main_dict);
    if (!result) {
        impl_->report_error("'" + std::string(source) + "'");
        return false;
    }
    Py_DECREF(result);
    return true;
}

bool PythonHost::exec_console(std::string_view source) {
    const Unlimited unlimited;
    ++impl_->stats.statements;
    PyObject* result =
        PyRun_String(cs(unix_lines(source).c_str()), Py_single_input, impl_->main_dict, impl_->main_dict);
    if (!result) {
        ++impl_->stats.errors;
        if (PyErr_ExceptionMatches(PyExc_SystemExit)) {
            PyErr_Clear(); // PyErr_Print would end the process.
            impl_->write("SystemExit ignored\n");
        } else {
            PyErr_Print();
        }
        return false;
    }
    Py_DECREF(result);
    return true;
}

std::optional<PythonHost::SyntaxMistake> PythonHost::syntax(std::string_view source, Syntax kind) {
    std::string code;
    code.reserve(source.size() + 1);
    std::copy_if(source.begin(), source.end(), std::back_inserter(code), [](char c) { return c != '\r'; });
    if (kind != Syntax::Expression) {
        code += '\n';
    }
    PyObject* compiled = Py_CompileString(cs(code.c_str()), cs("script"),
                                          kind == Syntax::File        ? Py_file_input
                                          : kind == Syntax::Statement ? Py_single_input
                                                                      : Py_eval_input);
    if (compiled) {
        Py_DECREF(compiled);
        return std::nullopt;
    }
    PyObject *type = nullptr, *value = nullptr, *trace = nullptr;
    PyErr_Fetch(&type, &value, &trace);
    PyErr_NormalizeException(&type, &value, &trace);
    SyntaxMistake out{0, "cannot be read"};
    if (value) {
        if (PyObject* line = PyObject_GetAttrString(value, cs("lineno"))) {
            out.line = PyInt_Check(line) ? static_cast<std::size_t>(std::max(0L, PyInt_AsLong(line))) : 0;
            Py_DECREF(line);
        }
        PyErr_Clear();
        PyObject* message = PyObject_GetAttrString(value, cs("msg"));
        PyErr_Clear();
        if (PyObject* text = PyObject_Str(message ? message : value)) {
            out.message = PyString_AsString(text);
            Py_DECREF(text);
        }
        Py_XDECREF(message);
    }
    Py_XDECREF(type);
    Py_XDECREF(value);
    Py_XDECREF(trace);
    PyErr_Clear();
    return out;
}

std::optional<std::string> PythonHost::eval(std::string_view expression) {
    const Unlimited unlimited;
    ++impl_->stats.statements;
    const std::string code(expression);
    PyObject* result = PyRun_String(cs(code.c_str()), Py_eval_input, impl_->main_dict, impl_->main_dict);
    std::optional<std::string> text;
    if (result) {
        if (PyObject* str = PyObject_Str(result)) {
            text.emplace(PyString_AsString(str), static_cast<std::size_t>(PyString_Size(str)));
            Py_DECREF(str);
        }
        Py_DECREF(result);
    }
    if (!text) {
        impl_->report_error("'" + code + "'");
    }
    return text;
}

namespace {

// repr(value) if it evaluates back to an equal value in `scope`.
std::optional<std::string> literal_of(PyObject* value, PyObject* scope) {
    PyObject* repr = PyObject_Repr(value);
    if (!repr) {
        PyErr_Clear();
        return std::nullopt;
    }
    std::string text(PyString_AsString(repr), static_cast<std::size_t>(PyString_Size(repr)));
    Py_DECREF(repr);
    PyObject* back = PyRun_String(cs(text.c_str()), Py_eval_input, scope, scope);
    bool same = false;
    if (back) {
        same = PyObject_Compare(back, value) == 0 && !PyErr_Occurred();
        Py_DECREF(back);
    }
    PyErr_Clear();
    return same ? std::optional<std::string>(std::move(text)) : std::nullopt;
}

} // namespace

std::vector<std::pair<std::string, std::string>> PythonHost::saved_globals() {
    std::vector<std::pair<std::string, std::string>> out;
    auto* g = reinterpret_cast<GlobalsObject*>(PyDict_GetItemString(impl_->main_dict, cs("G")));
    if (!g) {
        return out;
    }
    PyObject* key = nullptr;
    PyObject* value = nullptr;
    int pos = 0;
    while (PyDict_Next(g->vars, &pos, &key, &value)) {
        if (PyString_Check(key)) {
            if (auto literal = literal_of(value, impl_->main_dict)) {
                out.emplace_back(PyString_AsString(key), std::move(*literal));
            }
        }
    }
    std::sort(out.begin(), out.end());
    if (auto morgue = literal_of(g->morgue, impl_->main_dict)) {
        out.emplace_back("morgue", std::move(*morgue));
    }
    return out;
}

void PythonHost::restore_globals(const std::vector<std::pair<std::string, std::string>>& literals) {
    exec("G.ClearAll()");
    if (auto* g = reinterpret_cast<GlobalsObject*>(PyDict_GetItemString(impl_->main_dict, cs("G")))) {
        PyDict_Clear(g->morgue); // ClearAll keeps the morgue: a game restored has its own.
    }
    for (const auto& [name, literal] : literals) {
        exec(name == "morgue" ? "G.morgue.update(" + literal + ")" : "G." + name + " = " + literal);
    }
}

FileReader read_from(const vfs::GameFileSystem& files) {
    return [&files](std::string_view path) -> std::optional<std::string> {
        auto data = files.read(path);
        if (!data) {
            return std::nullopt;
        }
        return std::string(reinterpret_cast<const char*>(data->data()), data->size());
    };
}

std::optional<bool> PythonHost::test(std::string_view expression) {
    const Unlimited unlimited;
    ++impl_->stats.statements;
    const std::string code(expression);
    PyObject* result = PyRun_String(cs(code.c_str()), Py_eval_input, impl_->main_dict, impl_->main_dict);
    if (!result) {
        impl_->report_error("'" + code + "'");
        return std::nullopt;
    }
    const int truth = PyObject_IsTrue(result);
    Py_DECREF(result);
    if (truth < 0) {
        impl_->report_error("'" + code + "'");
        return std::nullopt;
    }
    return truth != 0;
}

namespace {

PyObject* value_of(const PythonHost::ModValue& v) {
    if (const auto* i = std::get_if<long>(&v)) {
        return PyInt_FromLong(*i);
    }
    if (const auto* d = std::get_if<double>(&v)) {
        return PyFloat_FromDouble(*d);
    }
    if (const auto* s = std::get_if<std::string>(&v)) {
        return PyString_FromStringAndSize(s->data(), static_cast<int>(s->size()));
    }
    if (const auto* e = std::get_if<PythonHost::ModEntity>(&v); e && g_host->world) {
        const sim::Entity* there = g_host->world->entity(e->id);
        return there && !there->removed() ? wrap(e->id) : none();
    }
    return none();
}

PyObject* tuple_of(const std::vector<PythonHost::ModValue>& values) {
    PyObject* tuple = PyTuple_New(static_cast<int>(values.size()));
    for (std::size_t i = 0; tuple && i < values.size(); ++i) {
        PyTuple_SetItem(tuple, static_cast<int>(i), value_of(values[i]));
    }
    return tuple;
}

// Calls `function` of a mod's with `args` (whose reference it takes), and
// puts what it gives back into `answer` if it is asked for.
PythonHost::ModCall run_mod(const std::string& id, const std::string& function, PyObject* args, double seconds,
                            PythonHost::ModValue* answer = nullptr) {
    const auto it = g_host->mods.find(id);
    PyObject* f = it != g_host->mods.end() ? PyDict_GetItemString(it->second.dict, cs(function.c_str())) : nullptr;
    PythonHost::ModCall out = PythonHost::ModCall::Fine;
    if (f && args) {
        Py_INCREF(f); // The call may put another in its place.
        PyObject* result = nullptr;
        {
            const Limited limit(seconds);
            result = PyObject_CallObject(f, args);
            // (One that ended by itself just as its time ran out is fine.)
            out = result ? PythonHost::ModCall::Fine : g_limit.over ? PythonHost::ModCall::TooLong : PythonHost::ModCall::Raised;
        }
        Py_DECREF(f);
        if (result && answer) {
            if (PyInt_Check(result)) {
                *answer = PyInt_AsLong(result);
            } else if (PyFloat_Check(result)) {
                *answer = PyFloat_AsDouble(result);
            } else if (PyString_Check(result)) {
                *answer = std::string(PyString_AsString(result));
            } else if (result != Py_None) {
                out = PythonHost::ModCall::Raised;
                g_host->write("the mod " + id + "'s " + function + ": it can give back a number, a text or None\n");
            }
        }
        Py_XDECREF(result);
        if (!result) {
            g_host->report_error("the mod " + id + "'s " + function);
        }
    } else if (!args) {
        out = PythonHost::ModCall::Raised;
        g_host->report_error("the mod " + id + "'s " + function);
    }
    Py_XDECREF(args);
    return out;
}

} // namespace

bool PythonHost::load_mod(const std::string& id, std::string_view source, std::string_view path,
                          const ModSettingValues& settings) {
    const std::string name = mod_module(id);
    PyObject* module = PyImport_AddModule(cs(name.c_str()));
    if (!module) {
        impl_->report_error("the mod " + id);
        return false;
    }
    Impl::Mod& mod = impl_->mods[id];
    mod = {};
    mod.dict = PyModule_GetDict(module);
    PyDict_Clear(mod.dict);
    const auto put = [&](const char* name, PyObject* value) {
        PyDict_SetItemString(mod.dict, cs(name), value);
        Py_XDECREF(value);
    };
    put("__name__", PyString_FromString(name.c_str()));
    PyDict_SetItemString(mod.dict, cs("__builtins__"), PyDict_GetItemString(impl_->main_dict, cs("__builtins__")));
    std::string names = "from vampire import *\n";
    if (impl_->read("python/vamputil.py") || impl_->read("python/vamputil.pyc")) {
        names += "from vamputil import *\n";
    }
    names += "from openbl import *\n";
    PyObject* done = PyRun_String(cs(names.c_str()), Py_file_input, mod.dict, mod.dict);
    if (!done) {
        impl_->report_error("the mod " + id);
    }
    Py_XDECREF(done);
    PyDict_SetItemString(mod.dict, cs("G"), PyDict_GetItemString(impl_->main_dict, cs("G")));
    put("data", PyDict_New());
    set_mod_values(id, settings);
    PyObject* code = Py_CompileString(cs(unix_lines(source).c_str()), cs(std::string(path).c_str()), Py_file_input);
    PyObject* result = nullptr;
    if (code) {
        const Limited limit(2.0);
        result = PyEval_EvalCode(reinterpret_cast<PyCodeObject*>(code), mod.dict, mod.dict);
    }
    Py_XDECREF(code);
    if (!result) {
        impl_->report_error("the mod " + id);
        return false;
    }
    Py_DECREF(result);
    mod.first_data = mod_data(id);
    return true;
}

std::vector<PythonHost::ModFunction> PythonHost::mod_functions(const std::string& id) const {
    std::vector<ModFunction> out;
    const auto it = impl_->mods.find(id);
    if (it == impl_->mods.end()) {
        return out;
    }
    PyObject *key = nullptr, *value = nullptr;
    int pos = 0;
    while (PyDict_Next(it->second.dict, &pos, &key, &value)) {
        if (!PyString_Check(key) || !PyFunction_Check(value) || PyFunction_GetGlobals(value) != it->second.dict) {
            continue;
        }
        const std::string name = PyString_AsString(key);
        const auto* code = reinterpret_cast<PyCodeObject*>(PyFunction_GetCode(value));
        PyObject* defaults = reinterpret_cast<PyFunctionObject*>(value)->func_defaults;
        const int most = code->co_argcount, spare = defaults ? PyTuple_Size(defaults) : 0;
        out.push_back({name, most - spare, code->co_flags & CO_VARARGS ? 255 : most});
    }
    std::sort(out.begin(), out.end(), [](const ModFunction& a, const ModFunction& b) { return a.name < b.name; });
    return out;
}

PythonHost::ModCall PythonHost::call_mod(const std::string& id, const std::string& function, const std::vector<ModValue>& args,
                                         double seconds) {
    return run_mod(id, function, tuple_of(args), seconds);
}

PythonHost::ModAnswer PythonHost::ask_mod(const std::string& id, const std::string& function, const std::vector<ModValue>& args,
                                          double seconds) {
    ModAnswer out;
    const bool was = std::exchange(g_answering, true);
    out.call = run_mod(id, function, tuple_of(args), seconds, &out.value);
    g_answering = was;
    return out;
}

std::vector<PythonHost::ModTimer> PythonHost::take_mod_timers() {
    return std::exchange(impl_->mod_timers, {});
}

void PythonHost::set_mod_elements(const std::string& id, std::vector<std::string> names) {
    impl_->mod_elements[id] = std::move(names);
}

std::vector<PythonHost::ModShow> PythonHost::take_mod_shows() {
    return std::exchange(impl_->mod_shows, {});
}

PythonHost::ModCall PythonHost::call_mod_timer(const ModTimer& timer, double seconds) {
    PyObject* args = PyRun_String(cs(timer.args.c_str()), Py_eval_input, impl_->main_dict, impl_->main_dict);
    if (args && !PyTuple_Check(args)) {
        Py_DECREF(args);
        args = nullptr;
        PyErr_SetString(PyExc_ValueError, "the save's arguments are no tuple");
    }
    return run_mod(timer.mod, timer.function, args, seconds);
}

std::vector<std::string> PythonHost::mod_data(const std::string& id) {
    std::vector<std::string> out;
    const auto it = impl_->mods.find(id);
    PyObject* data = it != impl_->mods.end() ? PyDict_GetItemString(it->second.dict, cs("data")) : nullptr;
    if (!data || !PyDict_Check(data)) {
        return out;
    }
    PyObject *key = nullptr, *value = nullptr;
    int pos = 0;
    while (PyDict_Next(data, &pos, &key, &value)) {
        PyObject* pair = Py_BuildValue(cs("(OO)"), key, value);
        if (auto literal = pair ? literal_of(pair, impl_->main_dict) : std::nullopt) {
            out.push_back(std::move(*literal));
        } else {
            PyObject* name = PyObject_Repr(key);
            const std::string shown = name && PyString_Check(name) ? PyString_AsString(name) : "?";
            Py_XDECREF(name);
            if (it->second.told.insert(shown).second) {
                impl_->write("the mod " + id + ": data[" + shown +
                             "] cannot be saved: only numbers, texts, and lists, tuples and dictionaries of them can\n");
            }
        }
        Py_XDECREF(pair);
        PyErr_Clear();
    }
    std::sort(out.begin(), out.end());
    return out;
}

void PythonHost::set_mod_data(const std::string& id, const std::vector<std::string>& entries) {
    const auto it = impl_->mods.find(id);
    if (it == impl_->mods.end()) {
        return;
    }
    PyObject* data = PyDict_GetItemString(it->second.dict, cs("data"));
    if (!data || !PyDict_Check(data)) {
        data = PyDict_New();
        PyDict_SetItemString(it->second.dict, cs("data"), data);
        Py_DECREF(data); // The module's.
    }
    PyDict_Clear(data);
    const std::vector<std::string>& first = it->second.first_data;
    for (const auto* list : {&first, &entries}) {
        for (const std::string& entry : *list) {
            PyObject* pair = PyRun_String(cs(entry.c_str()), Py_eval_input, impl_->main_dict, impl_->main_dict);
            if (pair && PyTuple_Check(pair) && PyTuple_Size(pair) == 2) {
                PyDict_SetItem(data, PyTuple_GetItem(pair, 0), PyTuple_GetItem(pair, 1));
            }
            Py_XDECREF(pair);
            PyErr_Clear();
        }
    }
}

void PythonHost::set_mod_values(const std::string& id, const ModSettingValues& values) {
    const auto it = impl_->mods.find(id);
    if (it == impl_->mods.end()) {
        return;
    }
    PyObject* dict = it->second.dict;
    PyObject* settings = PyDict_GetItemString(dict, cs("settings"));
    if (!settings || !PyDict_Check(settings)) {
        settings = PyDict_New();
        PyDict_SetItemString(dict, cs("settings"), settings);
        Py_DECREF(settings);
    }
    PyDict_Clear(settings);
    for (const auto& [key, value] : values) {
        PyObject* v = to_python(value);
        PyDict_SetItemString(settings, cs(key.c_str()), v);
        Py_XDECREF(v);
    }
}

void PythonHost::set_map_name(std::string name) {
    impl_->map_name = std::move(name);
}

const std::string& PythonHost::map_name() const {
    return impl_->map_name;
}

void PythonHost::set_mods_played(std::vector<std::string> ids) {
    impl_->mods_played = std::move(ids);
}

void PythonHost::set_entity(std::string_view name, sim::EntityId id) {
    PyObject* object = impl_->world && impl_->world->entity(id) ? wrap(id) : none();
    if (object) {
        PyDict_SetItemString(impl_->main_dict, cs(std::string(name).c_str()), object);
        Py_DECREF(object);
    } else {
        PyErr_Clear();
    }
}

std::vector<std::string> PythonHost::take_console_commands() {
    return std::exchange(impl_->console_commands, {});
}

void PythonHost::set_cvar(std::string_view name, std::string value) {
    impl_->cvars[lower(name)] = std::move(value);
}

void PythonHost::set_mod_settings(std::function<std::optional<std::string>(std::string_view, std::string_view)> find) {
    impl_->mod_settings = std::move(find);
}

std::optional<std::string> PythonHost::cvar(std::string_view name) const {
    const auto it = impl_->cvars.find(lower(name));
    return it == impl_->cvars.end() ? std::nullopt : std::optional(it->second);
}

void PythonHost::next_frame() {
    ++impl_->frame;
}

const ScriptStats& PythonHost::stats() const {
    return impl_->stats;
}

} // namespace openbl::script
