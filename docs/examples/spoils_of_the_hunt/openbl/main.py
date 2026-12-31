# Every few kills give the player back some blood: docs/MODS.md#events.
# Python 2.1, as the game's own scripts are.

# What the save keeps. What is put in here is there in a new game, and in one
# saved before the mod was added.
data["kills"] = 0
data["all"] = 0
data["prey"] = []     # The last of them, the newest first.


# How far the hunt has come, at the top right: openbl/interface.txt says how it
# looks, docs/MODS.md#interface what can be in there.
def tell_count():
    if settings["count"]:
        show("count", kills=data["kills"], needed=settings["kills"])
    else:
        hide("count")


# What is on the screen is not kept in the save, so it is shown again.
def on_loaded(version):
    tell_count()


def on_character():
    tell_count()


# The player has changed something in Options > Mods.
def on_settings():
    tell_count()


# An NPC has died. killer is None if nobody did it.
def on_npc_died(npc, killer, kind):
    if killer != FindPlayer() or kind == "feeding":
        return
    data["kills"] = data["kills"] + 1
    data["all"] = data["all"] + 1
    write_down(npc, kind)
    if data["kills"] >= settings["kills"]:
        data["kills"] = 0
        after(1, reward, settings["blood"])  # In a second. A save made before then keeps it.
    tell_count()


# The journal, a window (openbl/interface.txt): the key in the settings opens
# and closes it. The game is paused meanwhile.
HOW = {"bullet": "shot", "blade": "cut down", "blunt": "beaten to death", "claws": "torn apart", "fire": "burnt",
       "blast": "blown up", "fall": "fell", "sunlight": "left to the sun", "faith": "struck down by faith"}


def write_down(npc, kind):
    who = "A mortal"
    if npc and is_vampire(npc):  # (Some are gone by now: blown apart.)
        who = "A vampire, " + clan_of(npc)
    entry = {"who": who, "how": HOW.get(kind, "killed"), "number": data["all"]}
    data["prey"] = [entry] + data["prey"][:49]


def fill_journal():
    show("journal", all=data["all"], left=settings["kills"] - data["kills"], prey=data["prey"])


def on_opened(window):
    fill_journal()


# A button of the journal's was pressed.
def on_pressed(window, button, value):
    if button == "forget":
        data["prey"] = []
        fill_journal()


def reward(blood):
    FindPlayer().Bloodgain(blood)
    if settings["tell"]:
        notice("The hunt gives you back %d blood" % blood)
