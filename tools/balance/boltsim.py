"""boltsim.py VDATA_SYSTEM_DIR BASE MULT [THAUM_WEIGHT]

Blood Strike's damage on real NPC templates: the original's rule, OpenBL's alternative
((BASE + Intelligence + THAUM_WEIGHT * Thaumaturgy - soak - stratum / 2) * MULT) at three investments,
and two guns for comparison. Prints the mean damage per bolt or shot and the mean bolts or shots to kill.
See docs/ALTERNATIVE_SCALING.md. VDATA_SYSTEM_DIR is vdata/system as `openbl-cli fs extract OUT vdata` gives it.

Dice as the original rolls them: d10, successes at or over the difficulty less ones, never below 0.
Assumed: NPCs' Fortitude is not active (no automatic soak) and their Soak_Pool is 0."""
import glob
import os
import random
import re
import sys

root = sys.argv[1]
KEYS = ["DisciplineStrata", "Boss", "Supernatural", "Kindred", "Max_Health", "Armor_Rating", "Stamina", "Dodge",
        "Wits"]
tpl = {}
for path in sorted(glob.glob(os.path.join(root, "npctemplate*.txt"))):
    cur = None
    for line in open(path, encoding="latin-1"):
        line = line.split("//")[0]
        m = re.match(r'\s*"(\w+)"\s+"([^"]*)"', line)
        if not m:
            continue
        k, v = m.group(1), m.group(2)
        if k == "TemplateName":
            cur = {}
            tpl[v] = cur
        elif cur is not None and (k in KEYS or k == "ParentTemplateName") and k not in cur:
            cur[k] = v


def get(name, key, default):
    seen = set()
    while name in tpl and name not in seen:
        seen.add(name)
        t = tpl[name]
        if key in t:
            return int(t[key])
        name = t.get("ParentTemplateName", "")
    return default


R = random.Random(7)


def roll(dice, diff):
    s = ones = 0
    for _ in range(max(dice, 0)):
        d = R.randint(1, 10)
        if d >= diff:
            s += 1
        elif d == 1:
            ones += 1
    return max(s - ones, 0)


# The original's Blood Strike percents by stratum (-1: unstratified, Hit_Human/Hit_Supernatural).
ORIG = {-1: (35, 35), 0: (35, 35), 1: (25, 39), 2: (19, 35), 3: (25, 39), 4: (19, 35), 5: (4, 4), 6: (2, 2),
        7: None}


def orig_bolt(e, mod=100):
    span = ORIG[e["strata"]]
    if span is None:
        return 0
    pct = R.randint(*span) * mod // 100
    hits = e["hp"] * pct // 100
    if hits <= 0:
        return 0
    soak = min(roll(e["armor"], 7), hits)
    return hits - soak


def resist(strata):
    return max(strata, 0) // 2


def prop_bolt(e, intel, thaum, base, mult, w_thaum=1):
    if e["strata"] == 7:
        return 0
    hits = base + intel + w_thaum * thaum
    soak = min(roll(e["armor"], 7) + resist(e["strata"]), hits)
    return (hits - soak) * mult


def gun_shot(e, base_leth, skill_req, dmg, ranged):
    leth = max(base_leth + ranged - skill_req, 1)
    super_ = e["kindred"] or e["sup"]
    soak_dice = e["armor"] + (e["stamina"] if super_ else 0)  # Lethal becomes bashing on the supernatural.
    soak = min(roll(soak_dice, 7), leth)
    through = leth - soak
    if e["kindred"]:
        through = max(through - roll(e["dodge"] + e["wits"], 7), 0)
    return through * dmg


def stats(fn, e, n=4000):
    per = [fn(e) for _ in range(n)]
    mean = sum(per) / n
    kills = []
    for _ in range(600):
        hp, k = e["hp"], 0
        while hp > 0 and k < 400:
            hp -= fn(e)
            k += 1
        kills.append(k)
    return mean, sum(kills) / len(kills)


ENEMIES = ["DowntownThug", "OfficerGeneric", "SWAT", "SabbatCelerityGlock", "SabbatFortitudeShottie",
           "VampireLasombra", "TzimisceCreation1", "SabbatFireMage", "SheriffMan", "Hengeyokai", "MingXiao"]
es = []
for n in ENEMIES:
    es.append({"name": n, "strata": get(n, "DisciplineStrata", -1), "hp": get(n, "Max_Health", 0),
               "armor": get(n, "Armor_Rating", 0), "stamina": get(n, "Stamina", 1), "dodge": get(n, "Dodge", 0),
               "wits": get(n, "Wits", 1), "kindred": get(n, "Kindred", 0), "sup": get(n, "Supernatural", 0)})

base, mult = int(sys.argv[2]), int(sys.argv[3])
w = int(sys.argv[4]) if len(sys.argv) > 4 else 1
cols = [
    ("orig", lambda e: orig_bolt(e)),
    ("I2T1", lambda e: prop_bolt(e, 2, 1, base, mult, w)),
    ("I3T3", lambda e: prop_bolt(e, 3, 3, base, mult, w)),
    ("I5T5", lambda e: prop_bolt(e, 5, 5, base, mult, w)),
    (".38 R2", lambda e: gun_shot(e, 7, 4, 2, 2)),
    ("Anac R6", lambda e: gun_shot(e, 14, 5, 3, 6)),
    ("Anac R10", lambda e: gun_shot(e, 14, 5, 3, 10)),
]
print(f"proposal: (base {base} + Int + {w}*Thaum - soak - strata/2) x {mult}")
print(f"{'enemy':24}{'str':>4}{'hp':>5}{'arm':>4} " + "".join(f"{c[0]:>13}" for c in cols))
for e in es:
    row = f"{e['name']:24}{e['strata']:>4}{e['hp']:>5}{e['armor']:>4} "
    for _, fn in cols:
        m, k = stats(fn, e)
        row += f"{m:>7.1f}/{k:>5.1f}"
    print(row)
print("cells: mean damage per bolt or shot / mean bolts or shots to kill")
