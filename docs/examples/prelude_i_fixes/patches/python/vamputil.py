# A prayer refused beside someone was already counted as begun, so the next
# press ended it and only the one after that prayed. Now it is refused first.
Prayer_Start_Allowed = Prayer_Start

def Prayer_Start():
    G = __main__.G
    if G.IsPraying == 0 and G.InCombat == 0:
        pos = __main__.FindPlayer().GetOrigin()
        for npc in FindClass("npc_V*"):
            if distanceSquared(pos, npc.GetOrigin()) < 3200: # As the mod's own check.
                print "no praying, pc near npc"
                return
    Prayer_Start_Allowed()

# Called at each use of Holy Sight, and nowhere to be found.
def Inspection():
    pass
