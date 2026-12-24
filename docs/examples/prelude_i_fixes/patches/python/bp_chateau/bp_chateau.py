# Loading a game saved in a fight left G.InCombat set, and praying refused
# for good. This runs as a map is entered or a save loaded in it; a fight
# still going on sets it again.
def bp_chateau_1_patch():
    __main__.G.InCombat = 0
