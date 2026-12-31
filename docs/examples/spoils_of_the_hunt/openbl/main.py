# Every few kills give the player back some blood: docs/MODS.md#events.
# Python 2.1, as the game's own scripts are.

# What the save keeps. What is put in here is there in a new game, and in one
# saved before the mod was added.
data["kills"] = 0


# An NPC has died. killer is None if nobody did it.
def on_npc_died(npc, killer, kind):
    if killer != FindPlayer() or kind == "feeding":
        return
    data["kills"] = data["kills"] + 1
    if data["kills"] >= settings["kills"]:
        data["kills"] = 0
        after(1, reward, settings["blood"])  # In a second. A save made before then keeps it.


def reward(blood):
    FindPlayer().Bloodgain(blood)
    if settings["tell"]:
        notice("The hunt gives you back %d blood" % blood)
