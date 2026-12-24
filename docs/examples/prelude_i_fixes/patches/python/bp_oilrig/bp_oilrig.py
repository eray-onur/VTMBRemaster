# Loading a game saved in a fight left G.InCombat set, and praying refused
# for good. This runs as a map is entered or a save loaded in it; a fight
# still going on sets it again.
def bp_oil_rig_1_patch():
    __main__.G.InCombat = 0

# FireInTheHole_PartTwo names this without having it: a ghoul bursting beside
# the player stopped there, so it neither killed them nor came back.
ccmd = __main__.ccmd
