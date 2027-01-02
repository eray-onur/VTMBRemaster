#pragma once

// A conversation with an NPC, run from its dialogue file (.dlg, the NPC's
// "dialogname" key) as the original runs it (docs/formats/dialogue.md):
//
// - It opens at the NPC line the first "(Starting Condition)" row that holds
//   names; the NPC's times_talked already counts this conversation.
// - An NPC line's replies are the unbroken run of records after it, up to the
//   first empty row, that the player may choose: their conditions hold
//   (Python, with "Trait N" for at least N and "Trait -N" for at most N),
//   and F_/M_ traits match the player's gender.
// - An NPC line's condition column runs as statements when it is said
//   (npc.SetDisposition, pc.SetCamera), then its action column; a chosen
//   reply's action runs, then its link: an NPC line, 0 to end, or a script
//   expression giving the line.
// - "(Auto-End)" and "(Auto-Link)" replies are not offered: the NPC line
//   waits for the player to continue, then ends or follows the link.
//
// Scripts see the NPC and the player as `npc` and `pc` in __main__.
//
// While it runs the player is talking (sim::Player::talking), so a Malkavian
// whisper is held, and given with each NPC line, timed to its voice.

#include "openbl/formats/dlg.hpp"
#include "openbl/formats/vcd.hpp"
#include "openbl/script/python_host.hpp"
#include "openbl/sim/world.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace openbl::game {

// How a reply is shown: the discipline or feat it rests on picks its font
// and colour in the original's UI scheme (Dlg_Persuasion, ...).
enum class ReplyKind { Normal, Persuasion, Seduction, Intimidate, Dominate, Dementation };

struct DialogueReply {
    std::string text;
    ReplyKind kind = ReplyKind::Normal;
    std::size_t record = 0; // Index into the file's records.
    // A discipline reply ("Dominate 2"): its discipline and the blood it
    // costs as it is picked; its text starts with that many blood drops.
    std::string discipline;
    int blood = 0;
};

class Dialogue {
public:
    // Starts talking with `npc` (the player is the world's player). Ends at
    // once (active() false) if no starting condition holds and the file has
    // no line 1 to open on instead. `voices`: where
    // the NPC's voice lines are ("sound/character/dlg/santa monica/doris").
    Dialogue(formats::DlgFile file, sim::World& world, script::PythonHost& scripts, sim::EntityId npc,
             std::string voices = {});
    ~Dialogue();
    Dialogue(const Dialogue&) = delete;
    Dialogue& operator=(const Dialogue&) = delete;

    bool active() const { return active_; }
    sim::EntityId npc() const { return npc_; }
    // What the NPC is saying (its acting directions, such as "[Tortured]",
    // left out), and its line's index in the file.
    const std::string& npc_text() const { return npc_text_; }
    int npc_line() const { return npc_line_; }
    // The replies offered; empty while the NPC line waits to be continued.
    const std::vector<DialogueReply>& replies() const { return replies_; }
    // A reply's line number in the file (DialogueReply::record's).
    std::optional<int> line_number(std::size_t record) const { return file_.lines.at(record).number(); }
    // The NPC line has no replies to offer: continue() ends or follows it.
    bool waits() const { return active_ && replies_.empty(); }
    // The NPC line's only reply is (Auto-End): the conversation is over as
    // the line is given, and the line is said after it (the original closes
    // the conversation on the frame the reply leading to it is picked:
    // footage of Doris's and the Chang brothers' last lines).
    bool auto_ends() const;
    // The reply the player chose last, and its number as it was offered (1-based).
    const std::string& last_pick() const { return last_pick_; }
    std::size_t last_pick_number() const { return last_pick_number_; }
    // Counts the NPC lines said so far: changes when a new line starts.
    std::uint64_t said() const { return said_; }
    // Counts the replies given so far, and the last one's text as the
    // dialogue box's history keeps it (client.dll's AddHistory kind 3, the
    // reply as displayed: an auto reply's "....", 0x10054929).
    std::uint64_t picks() const { return picks_; }
    const std::string& history_pick() const { return history_pick_; }
    // Which conversation this is: a number new to each (the history is
    // cleared as one starts, client.dll 0x100553c6).
    std::uint64_t serial() const { return serial_; }
    // The current line's voice file: line<N>_col_n.mp3 for a Malkavian
    // where the line has a Malkavian text, _col_f for a woman where it has
    // a female text of its own, else _col_e (none to fall back on). Empty
    // with no line.
    std::vector<std::string> voice_files() const;

    // Picks reply `i` (0-based); out of range does nothing.
    void choose(std::size_t i);
    // After an NPC line with nothing to reply (auto-end, auto-link).
    void continue_();
    // The NPC has finished saying its line, or was cut short
    // (NPCNotifyDoneTalking, 0x100e4780): the line's action runs now
    // (CallPendingNPCEventScript, 0x100e5c70), once. A line no voice was
    // played for leaves it pending: the next line with an action of its own
    // replaces it, and a plain end of the conversation drops it.
    void npc_done_talking();
    void end();

    // A script cell's statements, as the original runs them one by one (run()).
    static std::vector<std::string> statements(const std::string& cell);
    // The sides of a condition cell that are Python, not tests of a stat or feat.
    static std::vector<std::string> python_sides(const sim::Rules& rules, const std::string& condition);
    // What of a condition the game leaves out, or why it never holds, for
    // whoever writes one; empty if it is read as it stands.
    static std::string condition_trap(const sim::Rules& rules, const std::string& condition);
    // A field as the game reads it: without "[...]", tabs or the spaces round it.
    static std::string field(std::string_view raw);
    // What a row is to the game.
    enum class Row {
        None, // No line: fewer than two characters of text.
        Npc,
        Reply,
        AutoLink, // Followed once the NPC's line is said, if no reply is offered.
        AutoEnd,  // Ends the conversation as the NPC's line is given.
        Start,    // A starting condition.
    };
    static Row row_of(const formats::DlgLine& line);

private:
    void say(int line);
    void follow(const formats::DlgLine& reply);
    std::optional<std::size_t> find_said_line(int line) const; // The NPC's, else any.
    std::optional<std::size_t> find_line(int line) const; // Of any kind.
    // A condition cell as CDialogDependency reads it (Parse, 0x100e8fc0):
    // split once at the first '|' (either), else '&' (both), into at most
    // one stat test and one Python text (ParseDep, 0x100e9290).
    struct Dependency {
        int type = 0;       // 0: no condition; 1: one side; 2: '&'; 3: '|'.
        int precedence = 0; // Which came first: 1 the stat test, 2 the Python.
        struct Stat {
            std::string name;
            int value = 0;
            bool at_most = false; // "Trait -N": below N.
            int gender = -1;      // 0 female, 1 male ("F_", "M_"); -1 either.
            enum class Kind { Other, Feat, Discipline } kind = Kind::Other;
        };
        std::optional<Stat> stat;
        std::string python; // The last side that was no stat test.
    };
    Dependency parse(const std::string& condition) const;
    static std::vector<std::string> split_condition(const std::string& text, int& type);
    static std::optional<Dependency::Stat> parse_stat(const sim::Rules& rules, const std::string& side);
    bool test(const Dependency& d);
    bool test_simple(const Dependency& d) const;
    // Parses and tests; `reply`, if given, gets the reply's kind (its font)
    // and, for a discipline test, its blood.
    bool holds(const std::string& condition, DialogueReply* reply = nullptr);
    std::string text_of(const formats::DlgLine& line) const;
    // A statement cell, split at ';' and '&', each statement run.
    void run(const std::string& cell);
    // A script cell as the original reads it: curly quotes straight, tabs spaces.
    static std::string script_text(std::string text);

    formats::DlgFile file_;
    // The file's lines as the original keeps them (CDialog::read_dialog_data,
    // vampire.dll 0x100e5f38): the rows with a text in their first text
    // column (a row without is no line at all), by their numbers. Each is a
    // row of file_.lines.
    std::vector<std::size_t> lines_;
    sim::World& world_;
    script::PythonHost& scripts_;
    sim::EntityId npc_;
    bool active_ = true;
    int npc_line_ = 0;
    std::string npc_text_;
    std::vector<DialogueReply> replies_;
    std::optional<std::size_t> pending_; // The auto-end or auto-link reply to follow on continue_().
    std::string pending_action_;         // The NPC line's action, until it has been said (CDialog+0x30ea).
    std::string last_pick_;
    std::size_t last_pick_number_ = 0;
    std::string voices_;
    std::uint64_t said_ = 0;
    std::uint64_t picks_ = 0;
    std::string history_pick_;
    std::uint64_t serial_ = 0;
};

// A line is played as its scene, the .vcd beside its voice: the talker makes
// a scripted_scene of it (0x102c0520), whose actors are found by name. The
// actor whose speak event names the line's sound (its .wav for the .mp3,
// under sound/) says it. Johnny's lines 151 and 161 have the Mandarin say
// them, and Johnny ellipses.mp3; 171 and 181 the Mandarin alone. Null where
// no speak event names it.
const formats::VcdActor* line_speaker(const formats::VcdScene& scene, std::string_view voice);

// Who says a line that `actor` says in its scene, found as the scene finds
// its actors (FindNamedEntity, 0x10083cd0): "!dialogpartner" and "!target1"
// are the talker (the scene's +0x454 and +0x458), "Player" and "!player" the
// player, anything else the first entity of that name (FindEntityByName,
// 0x100f7770: case aside, a trailing '*' any ending). The talker where
// `actor` is empty. *OpenBL's:* also the talker where no entity has the
// name; the original skips such an actor (0x10082ee0), so its line is not
// heard (the prostitutes' "Prostitute", Mira's "partygoer_bathroom").
sim::EntityId line_speaker_entity(const sim::World& world, std::string_view actor, sim::EntityId talker);

} // namespace openbl::game
