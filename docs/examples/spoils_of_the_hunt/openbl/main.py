# Every few kills give the player back some blood: docs/MODS.md#events.
# Python 2.1, as the game's own scripts are.

# What the save keeps. What is put in here is there in a new game, and in one
# saved before the mod was added.
data["kills"] = 0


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
    if data["kills"] >= settings["kills"]:
        data["kills"] = 0
        after(1, reward, settings["blood"])  # In a second. A save made before then keeps it.
    tell_count()


def reward(blood):
    FindPlayer().Bloodgain(blood)
    if settings["tell"]:
        notice("The hunt gives you back %d blood" % blood)
