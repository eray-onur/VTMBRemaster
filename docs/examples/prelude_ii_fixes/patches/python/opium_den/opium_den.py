# The mod's own stops at a slip (cross for key) once her blade is laid down:
# no key to her trunk, and Bakerman's quest did not go on.
def ScheherazadeDeath():
    center = Find("Scheherazade_combat").GetCenter()
    point = (center[0], center[1], center[2] + 20)
    for item, name in [("item_w_occultblade", "blade"), ("item_k_oh_front_key", "key")]:
        dropped = __main__.CreateEntityNoSpawn(item, point, (0,0,0))
        dropped.SetName(name)
        sparklies = __main__.CreateEntityNoSpawn("inspection_node", point, (0,0,0))
        sparklies.SetParent(name)
        __main__.CallEntitySpawn(dropped)
        __main__.CallEntitySpawn(sparklies)
    __main__.FindPlayer().SetQuest("BakermanAgent", 4)
