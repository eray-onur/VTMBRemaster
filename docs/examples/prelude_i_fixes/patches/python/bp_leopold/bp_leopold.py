# Loading a game saved in a fight left G.InCombat set, and praying refused
# for good. This runs as a map is entered or a save loaded in it; a fight
# still going on sets it again.
def bp_soc_1_patch():
    __main__.G.InCombat = 0

def bp_soc_2_patch():
    __main__.G.InCombat = 0

def bp_soc_3_patch():
    __main__.G.InCombat = 0

def bp_soc_4_patch():
    __main__.G.InCombat = 0

# The boulder of the crypt, five seconds after it was struck loose, no longer
# hurts what touches it. The game's own Society of Leopold does the same.
def TurnOffBoulder():
    boulder = Find("boulder")
    if boulder: boulder.SetCausesImpactDamage(0)
