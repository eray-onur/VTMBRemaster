# Every map's scripts take vamputil's functions, so a statement of a table
# (stats.txt's OnActivate) finds one here. Conditions in dialogue can test
# what it writes down: G.Example_Warding == 2.

def ExampleWarding(level):
    __main__.G.Example_Warding = level
    if level > 0:
        print "Warding at level", level
    else:
        print "Warding is over"
