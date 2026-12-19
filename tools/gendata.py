"""Generate src/game/generated/data.c (the native menu's tables) and flagnames.c (the flag log's names) from data/'s JSON.

    python tools/gendata.py

Run it after changing data/field_hashes.json, extra_fields.json, story.json or warps.json and commit
the result: the native build itself doesn't need Python. The lists below mirror ootmenu.pyw.
"""
import json
import re
import sys
from pathlib import Path

from binblob import BlobWriter
from byml import murmur3

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

# --- same lists as ootmenu.pyw -----------------------------------------------------------------
# The item screen, in order: (kind, field title). "owned" items have an owned flag; "acquired" ones only an
# acquisition-history entry; "trade" and "ocarina" are the special slots (their title is just a label).
ITEM_SCREEN = ([("acquired", "Deku sticks"), ("owned", "Fairy Slingshot"), ("owned", "Boomerang"),
                ("acquired", "Deku nuts"), ("acquired", "Bombs"), ("acquired", "Bombchus"), ("owned", "Hammer"),
                ("owned", "Hookshot"), ("owned", "Longshot"), ("owned", "Fairy Bow"), ("owned", "Arrow Fire"),
                ("owned", "Arrow Ice"), ("owned", "Arrow Light"), ("acquired", "Magic Bean"),
                ("owned", "Din’s Fire"), ("owned", "Farore’s Wind"), ("owned", "Nayru’s Love")]
               + [("trade", "child"), ("trade", "adult")]
               + [("owned", "Lens of Truth"), ("owned", "Gerudo membership card"), ("ocarina", "ocarina")])
GEAR = ["Kokiri Sword", "Master Sword", "Giant’s Knife", "Broken Giant’s Knife", "Biggoron’s Sword",
        "Deku Shield", "Hylian Shield", "Mirror Shield", "Goron Tunic", "Zora Tunic", "Iron Boots", "Hover Boots",
        # owned flags only (inventory > collection); giving one for real is the ocarina switch
        "Fairy Ocarina", "Ocarina of Time"]
# (label, item name, button item); the first N_CHILD_TRADE_ITEMS are the child's, the rest the adult's
TRADE_ITEMS = [("weird egg", "Item_WeirdEgg", "WeirdEgg"), ("cucco", "Item_AlarmCucco", "AlarmCucco"),
               ("zelda's letter", "Item_ZeldaLetter", "ZeldaLetter"), ("pocket egg", "Item_PocketEgg", "PocketEgg"),
               ("pocket cucco", "Item_PocketCucco", "PocketCucco"), ("cojiro", "Item_CojiroCucco", "CojiroCucco"),
               ("odd mushroom", "Item_OddMushroom", "OddMushroom"), ("odd potion", "Item_OddPowder", "OddPowder"),
               ("poacher's saw", "Item_PoacherSaw", "PoacherSaw"), ("broken sword", "Item_BrokenSword", "BrokenSword"),
               ("prescription", "Item_Prescription", "Prescription"),
               ("eyeball frog", "Item_EyeballFrog", "EyeballFrog"), ("eye drops", "Item_EyeDrop", "EyeDrop"),
               ("claim check", "Item_ClaimCheck", "ClaimCheck")]
N_CHILD_TRADE_ITEMS = 3  # weird egg, cucco, Zelda's letter


def _mask_row(mask):
    """(label, item name, button item) for a mask, in the same shape as TRADE_ITEMS."""
    label = "bunny hood" if mask == "Bunny" else f"{mask.lower()} mask"
    return (label, f"Armor_Child_Mask_{mask}", f"{mask}Mask")


MASKS = [_mask_row(mask) for mask in ("Keaton", "Skull", "Spooky", "Bunny", "Goron", "Zora", "Gerudo", "Truth")]
# the amiibo masks (Link's and Zelda's amiibo): one slot of their own on the equipment screen (PouchTable's
# Pa_HeadEquip_03), worn from there, never put on a button (the item buttons have no choice for them)
AMIIBO_MASKS = [("fairy-kid mask", "Armor_Child_Mask_Amiibo0", None),
                ("princess mask", "Armor_Child_Mask_Amiibo1", None)]
# item title -> the item name the game uses when it is put on a button
BUTTON_ITEM = {"Fairy Slingshot": "SlingShot", "Fairy Bow": "Bow", "Arrow Fire": "FireArrow",
               "Arrow Ice": "IceArrow", "Arrow Light": "LightArrow", "Boomerang": "Boomerang",
               "Hookshot": "Hookshot", "Longshot": "Longshot", "Hammer": "Hammer",
               "Lens of Truth": "GlassTruth", "Din’s Fire": "DinFire", "Farore’s Wind": "FaroreWind",
               "Nayru’s Love": "NayruLove", "Iron Boots": "HeavyBoot", "Hover Boots": "HoverBoot"}
# equipment slot -> the name (game/generated/data.h) of the String64 save field hash that holds what is worn there
GD_STR = {"sword": "GD_STR_SWORD", "shield": "GD_STR_SHIELD", "tunic": "GD_STR_TUNIC", "boots": "GD_STR_BOOTS"}
# gear title -> (equipment slot, the value that slot holds when it is worn)
WORN_GEAR = {"Kokiri Sword": ("sword", "Weapon_Sword_Kokiri"), "Master Sword": ("sword", "Weapon_Sword_Master"),
             "Giant’s Knife": ("sword", "Weapon_Sword_Giant"),
             "Broken Giant’s Knife": ("sword", "Weapon_Sword_BrokenGiant"),
             "Biggoron’s Sword": ("sword", "Weapon_Sword_Biggoron"), "Deku Shield": ("shield", "Weapon_Shield_Deku"),
             "Hylian Shield": ("shield", "Weapon_Shield_Hylian"), "Mirror Shield": ("shield", "Weapon_Shield_Mirror"),
             "Goron Tunic": ("tunic", "Armor_Adult_Goron"), "Zora Tunic": ("tunic", "Armor_Adult_Zora"),
             "Iron Boots": ("boots", "Armor_Adult_HeavyBoot"), "Hover Boots": ("boots", "Armor_Adult_HoverBoot")}
# (label, count field title, capacity field title or a fixed capacity, acquisition-history title)
AMMO = [("deku sticks", "Deku sticks", "Deku Stick capacity", "Deku sticks"),
        ("deku nuts", "Deku nuts", "Deku Nut capacity", "Deku nuts"),
        ("deku seeds", "Deku seeds", "Deku Seed capacity", "Deku Seed"),
        ("bombs", "Bombs", "Bomb capacity", "Bombs"), ("arrows", "Arrows", "Arrow capacity", "Arrows"),
        ("bombchus", "Bombchus", 50, "Bombchus"), ("magic beans", "Magic Bean", 10, "Magic Bean")]
SONGS = ["Zelda's Lullaby", "Epona's Song", "Saria's Song", "Sun's Song", "Song of Time", "Song of Storms",
         "Scarecrow's Song", "Minuet of Forest", "Bolero of Fire", "Serenade of Water", "Requiem of Spirit",
         "Nocturne of Shadow", "Prelude of Light"]
# the spiritual stones as the menu names them (the save's titles have "Kokiri's", "Goron's", "Zora's")
QUEST_ITEM_LABELS = {"Kokiri's Emerald": "kokiri emerald", "Goron's Ruby": "goron ruby",
                     "Zora's Sapphire": "zora sapphire"}
QUEST_ITEMS = ["Kokiri's Emerald", "Goron's Ruby", "Zora's Sapphire", "Forest Medallion", "Fire Medallion",
               "Water Medallion", "Spirit Medallion", "Shadow Medallion", "Light Medallion"]
# (dungeon name in the save fields, label)
DUNGEON_LIST = [("Inside The Deku Tree", "deku tree"), ("Dodongo Cavern", "dodongo's cavern"),
                ("Inside Jabu Jabu Belly", "jabu-jabu"), ("Forest Temple", "forest temple"),
                ("Fire Temple", "fire temple"), ("Water Temple", "water temple"),
                ("Shadow Temple", "shadow temple"), ("Spirit Temple", "spirit temple"),
                ("Bottom Of The Well", "bottom of well"), ("Ice Cavern", "ice cavern"),
                ("Gerudo Training Ground", "gerudo training"), ("Gerudo Fortress", "gerudo fortress"),
                ("Inside Ganon Castle", "ganon's castle"), ("Final Battle Field", "final battle")]
# (field under dungeons/<dungeon>/, label, acquisition-history title)
DUNGEON_ITEMS = [("Map", "map", "Dungeon Map"), ("Compass", "compass", "Dungeon Compass"),
                 ("Boss key", "boss key", "Dungeon Boss Key")]
# bottle contents -> acquisition-history title
BOTTLE_ACQ = {"Red Potion": "Bottle Red Potion", "Green Potion": "Bottle Green Potion",
              "Blue Potion": "Bottle Blue Potion", "Blue Fire": "Bottle Blue Fire", "Fish": "Bottle Fish",
              "Letter": "Bottle Letter", "Big Poe": "Bottle Big Poe", "Poe": "Bottle Poe", "Bug": "Bottle Bug",
              "Fairy": "Bottle Fairy", "Max Milk": "Bottle Milk", "Half Milk": "Bottle Half Milk"}
DUNGEON_KEYS = ["Forest Temple", "Fire Temple", "Water Temple", "Shadow Temple", "Spirit Temple",
                "Bottom Of The Well", "Gerudo Training Ground", "Inside Ganon Castle"]
# quest field name -> label, where the name made readable (quest_label) isn't clear enough
QUEST_NAMES = {"Step_Get_StoneOfForest": "deku tree", "Step_Get_StoneOfFire": "dodongo's cavern",
               "Step_Get_StoneOfWater": "jabu-jabu", "Step_SageOfForest": "forest temple",
               "Step_SageOfFire": "fire temple", "Step_SageOfWater": "water temple",
               "Step_SageOfShadow": "shadow temple", "Step_SageOfSpirit": "spirit temple",
               "Step_EscapeFromCrumblingGanonCastle": "castle escape", "Step_GatheringTokenGold": "skulltulas",
               "Step_SubEvent_GetSwordBigGoron": "biggoron sword", "Step_SubEvent_AllBossBattle": "boss rush",
               "Step_Goto_HyruleCastle": "zelda / castle", "Step_Meet_DekuTree": "kokiri sword",
               "Step_Minigame_SkullKidSession": "skull kid song"}
# spawns that only work once something in the world has been done
GATED_SPAWNS = {"MountainTrail_DodongoCavernSide": "boulder bombed",
                "GoronCity_LostWoodSide_before": "lost woods wall bombed",
                "GoronCity_LostWoodSide_after": "lost woods wall bombed",
                "LostWood_GoronCitySide_before": "goron city wall bombed",
                "LostWood_GoronCitySide_after": "goron city wall bombed"}
# maps that count as dungeons (warp category and the warp_map_t dungeon flag)
DUNGEONS = {"InsideTheDekuTree", "DodongoCavern", "InsideJabuJabuBelly", "ForestTemple", "FireTemple",
            "WaterTemple", "ShadowTemple", "SpiritTemple", "BottomOfTheWell", "IceCavern",
            "GerudoTrainingGround", "InsideGanonCastle", "CrumblingGanonCastle"}
# typos in the game's map and spawn names
NAME_FIXES = {"hounted": "haunted", "musuem": "museum", "caslte": "castle", "wateland": "wasteland",
              "caven": "cavern", "grave yard": "graveyard", "ganon castle": "ganon's castle",
              "link bed": "link's bed", "enemy museum": "hall of fallen foes"}  # after 'musuem' above
# whole words: abbreviations spelled out, the game's 'Lear' (rear), and place names as the
# game says them ('LostWood': lost woods, 'ZoraDomain': zora's domain)
WORD_FIXES = {"pos": "position", "lear": "rear", "lost wood": "lost woods",
              "zora domain": "zora's domain", "zora river": "zora's river", "zora fountain": "zora's fountain"}
# spawns whose label no rule below gets right (by spawn name, in whichever map has it)
SPAWN_LABELS = {"GanonCastleEntrance_FromInside": "from inside ganon's castle",
                "Market_Entrance_FromCastle": "from ganon's castle",
                "KakarikoWindmill_GraveYardSide": "windmill (from graveyard)",
                "GraveYard_KakarikoWindmillSide": "from kakariko windmill",
                "Graveyard_Adult/4": "in front of dampe"}
# spawns left out of the menu ('<map>/<spawn>'): the same place as another, or a start point the map's layout
# doesn't have (the map named in the comment has it, and lists it too)
HIDDEN_SPAWNS = {"Graveyard_Adult/5", "Graveyard_Adult/6",  # as 4: in front of dampe
                 "HyruleCastle/GanonCastleEntrance",  # GanonCastle
                 "GanonCastle/HyruleCastle_Entrance",  # HyruleCastle
                 "GerudoValley_Child/GerudoValley_FromGerudoFortress",  # GerudoValley_Adult
                 "Graveyard_Child/GraveYard_KakarikoWindmillSide",  # Graveyard_Adult
                 "HountedWasteland_Child/HountedWasteland_FromGerudoFortress",  # HountedWasteland_Adult
                 "HyruleField_Adult/Market_FrontOfHyruleCastle",  # Market_Child
                 "HyruleField_Child/GerudoFortress_FromGerudoValley",  # GerudoFortress_Adult
                 "HyruleField_Child/GerudoFortress_FromHountedWasteland",  # GerudoFortress_Adult
                 "KakarikoVillage_Child/KakarikoWindmill_GraveYardSide",  # KakarikoVillage_Adult(_Alternative)
                 "ZoraFountain_Adult/ZoraFountain_FromInsideJabuJabuBelly",  # ZoraFountain_Child
                 "ZoraFountain_Child/ZoraFountain_FromIceCavern",  # ZoraFountain_Adult
                 "ZoraFountain_Child/ZoraFountain_FromIceCavern_Backdoor"}  # ZoraFountain_Adult
# warp menu categories, indexed like data.h's WC_* enum
CATEGORIES = ["overworld (child)", "overworld (adult)", "dungeons", "boss & battle rooms", "other"]
WC_CHILD, WC_ADULT, WC_DUNGEON, WC_BOSS, WC_OTHER = range(len(CATEGORIES))

# air walls: airshape_t type, and airwall_t kind (what it does to Link: airwalls.json "link", tools/airwalls.py)
SHAPE_BOX, SHAPE_CYLINDER = 0, 1
WALL_BLOCKS, WALL_OTHER, WALL_PUSHES, WALL_VOIDS = 0, 1, 2, 3
WALL_KINDS = {"block": WALL_BLOCKS, "push": WALL_PUSHES, None: WALL_OTHER, "void": WALL_VOIDS}

NO_FIELD = "{ 0, FT_NONE }"
FIELD_TYPES = {"Int": "FT_INT", "Bool": "FT_BOOL", "Enum": "FT_ENUM", "Float": "FT_FLOAT"}


def pretty(name):
    """A game name made readable: 'KokiriForest_Child' -> 'kokiri forest (child)'."""
    parts = name.split("_")
    tags = [part.lower() for part in parts[1:] if part in ("Child", "Adult", "Alternative")]
    words = " ".join(part for part in parts if part.lower() not in tags)
    # split CamelCase and letter/digit runs into words
    words = re.sub(r"(?<=[a-z])(?=[A-Z0-9])|(?<=[A-Z])(?=[A-Z][a-z])", " ", words).lower()
    for typo, fixed in NAME_FIXES.items():
        words = words.replace(typo, fixed)
    for word, fixed in WORD_FIXES.items():
        words = re.sub(rf"\b{word}\b", fixed, words)
    words = re.sub(r"\bstart position\b", "starting position", words)  # not 'restart position'
    if tags:
        return f"{words} ({' '.join(tags)})"
    return words


def map_label(name):
    """pretty() without the (child) / (adult) tag: the warps menu's category (breadcrumb) says it."""
    label = re.sub(r" \((child|adult) ", " (", pretty(name))
    return re.sub(r" \((child|adult)\)$", "", label)


def quest_label(name):
    """A quest field name as a menu label: 'Step_SubEvent_GetSwordBigGoron' -> 'biggoron sword'."""
    if name in QUEST_NAMES:
        return QUEST_NAMES[name]
    words = re.sub(r"^Step_(Get_|Goto_|SubEvent_|Mini[Gg]ame_)?", "", name).replace("_", " ")
    return re.sub(r"(?<=[a-z])(?=[A-Z])", " ", words).lower()


def label_of(title):
    return title.lower().replace("’", "'")


def category(name):
    """The warp menu category (WC_*) of a map."""
    if name in DUNGEONS:
        return WC_DUNGEON
    if name.endswith("Stage") or name in ("BossRushIntervalRoom", "FinalBattleField"):
        return WC_BOSS
    if name.endswith("_Child") or name == "HyruleCastle":  # HyruleCastle makes Link a child on entry
        return WC_CHILD
    if "_Adult" in name or name == "GanonCastle":
        return WC_ADULT
    return WC_OTHER


class StringPool:
    """The strings of one generated file, packed into one char array (`name`). A string is its offset there; offset 0
    is NULL."""

    def __init__(self, name):
        self.name = name
        self.offsets = {}
        self.parts = []
        self.size = 1

    def ref(self, text):
        if text is None:
            return 0
        text = text.replace("’", "'")  # the menu font has no curly apostrophe
        if text not in self.offsets:
            self.offsets[text] = self.size
            self.parts.append(text)
            self.size += len(text.encode("utf-8")) + 1
        return self.offsets[text]

    def lines(self):
        """The definition of the char array."""
        return [f"const char {self.name}[] ="] + ['  "\\0"'] + [f'  {json.dumps(t)[:-1]}\\0"' for t in self.parts] + [";"]

    def bytes(self):
        """The raw NUL-terminated string pool bytes."""
        out = bytearray(b"\x00")
        for t in self.parts:
            out.extend(t.encode("utf-8"))
            out.append(0)
        out.append(0)
        return bytes(out)


STRS = None

FIELD_TYPE_ID = {"None": 0, "Int": 1, "Bool": 2, "Enum": 3, "Float": 4}
ITEM_KIND_ID = {"IK_ACQUIRED": 0, "IK_OWNED": 1, "IK_TRADE_CHILD": 2, "IK_TRADE_ADULT": 3, "IK_OCARINA": 4}
PLACE_KIND_ID = {"room": 0, "grotto": 1, "interior": 2}
GD_STR_HASH = {
    "sword": 0xA95A3521,
    "shield": 0xEE463235,
    "tunic": 0x008D7F0C,
    "boots": 0xD107A85D,
}


def s_ref(text):
    return STRS.ref(text)


def c_string(text):
    """The offset of a string (0 for None) in the string array of the file being written."""
    return f"{STRS.ref(text)}u"


def c_float(value):
    """A C float literal: 1 -> '1.0f', 0.25 -> '0.25f', 1e-05 -> '1e-05f'."""
    text = f"{value:g}"
    if not any(ch in text for ch in ".en"):  # an integer: make it a float literal
        text += ".0"
    return text + "f"


def c_vec3(vector):
    return f"{{ {c_float(vector[0])}, {c_float(vector[1])}, {c_float(vector[2])} }}"


def read_json(name):
    return json.loads((ROOT / "data" / name).read_text(encoding="utf-8"))


class DataWriter:
    """Writes data.bin/data.S and looks up save fields by title."""

    def __init__(self, field_hashes, extra_fields):
        self.blob = BlobWriter(
            "data",
            "Generated by tools/gendata.py from field_hashes.json, extra_fields.json, story.json,\n"
            "warps.json, airwalls.json, exits.json, places.json, rails.json and interactions.json. Don't edit by hand.",
        )
        self.extra = extra_fields
        # title -> (hash, type) of the save fields, leaving out the two bookkeeping groups
        self.fields = {}
        # title -> hash of its "Acquisition history" entry (the game's record that an item was ever got)
        self.acquired = {}
        for hash_hex, meta in field_hashes.items():
            group = meta.get("group")
            if group not in ("Acquisition history", "Assignment order"):
                self.fields[meta["title"]] = (int(hash_hex, 16), meta.get("type", "Int"))
            if group == "Acquisition history":
                self.acquired[meta["title"]] = int(hash_hex, 16)

    def field_hash(self, title):
        return self.fields[title][0]

    def extra_hash(self, key):
        return int(self.extra[key]["hash"], 16)

    def acquired_val(self, title):
        return self.acquired.get(title, 0)

    @staticmethod
    def field_pair(field_hash, field_type):
        return (field_hash, FIELD_TYPE_ID[field_type])

    def extra_field_pair(self, key):
        if key not in self.extra:
            return (0, 0)
        return self.field_pair(self.extra_hash(key), self.extra[key]["type"])

    def inv_item_row(self, title, kind):
        field_hash, field_type = self.fields.get(title, (0, "Int"))
        slot, worn = WORN_GEAR.get(title, (None, None))
        slot_hash = GD_STR_HASH[slot] if slot else 0
        return (s_ref(label_of(title)), ITEM_KIND_ID[kind], field_hash, FIELD_TYPE_ID[field_type],
                self.acquired_val(title), s_ref(BUTTON_ITEM.get(title)), slot_hash, s_ref(worn))

    def flag_tuple(self, label, keys, acquired_title=None):
        pairs = [self.extra_field_pair(key) for key in keys] + [(0, 0)] * (2 - len(keys))
        acquired = self.acquired_val(acquired_title) if acquired_title else 0
        return (s_ref(label), pairs[0][0], pairs[0][1], pairs[1][0], pairs[1][1], acquired)

    def pouch_table(self, name, rows):
        items = [(s_ref(label), s_ref(item), s_ref(button)) for label, item, button in rows]
        self.blob.add_array(name, "<III", items, align=4, count_symbol=name.replace("data_", "data_n_"))


def write_items(out):
    """The item screen, the gear, the pouches and the ammo."""
    items = []
    for kind, title in ITEM_SCREEN:
        if kind == "trade":
            trade_kind = "IK_TRADE_CHILD" if title == "child" else "IK_TRADE_ADULT"
            items.append((s_ref(title + " trade"), ITEM_KIND_ID[trade_kind], 0, 0, 0, 0, 0, 0))
        elif kind == "ocarina":
            items.append((s_ref("ocarina"), ITEM_KIND_ID["IK_OCARINA"], 0, 0, 0, 0, 0, 0))
        elif kind == "acquired":
            items.append((s_ref(label_of(title)), ITEM_KIND_ID["IK_ACQUIRED"], 0, 0, out.acquired_val(title), 0, 0, 0))
        else:
            items.append(out.inv_item_row(title, "IK_OWNED"))
    out.blob.add_array("data_items", "<IB3xIB3xIIII", items, align=4, count_symbol="data_n_items")

    gear = [out.inv_item_row(title, "IK_OWNED") for title in GEAR]
    out.blob.add_array("data_gear", "<IB3xIB3xIIII", gear, align=4, count_symbol="data_n_gear")

    out.pouch_table("data_masks", MASKS)
    out.pouch_table("data_amiibo_masks", AMIIBO_MASKS)
    out.pouch_table("data_trade_child", TRADE_ITEMS[:N_CHILD_TRADE_ITEMS])
    out.pouch_table("data_trade_adult", TRADE_ITEMS[N_CHILD_TRADE_ITEMS:])

    ammo = []
    for label, count_title, capacity, acquired_title in AMMO:
        capacity_field = out.field_hash(capacity) if isinstance(capacity, str) else 0
        fixed_capacity = capacity if isinstance(capacity, int) else 0
        ammo.append((s_ref(label), out.field_hash(count_title), capacity_field, fixed_capacity, out.acquired_val(acquired_title)))
    out.blob.add_array("data_ammo", "<IIIiI", ammo, align=4, count_symbol="data_n_ammo")


def write_quest_status(out):
    """Quest items, songs, dungeon items and keys, and the single flags and counters."""
    quest_items = [
        out.flag_tuple(QUEST_ITEM_LABELS.get(title, label_of(title)),
                       [f"quests/Quest items/{title}", f"inventory/Items/{title}"])
        for title in QUEST_ITEMS
    ]
    out.blob.add_array("data_quest_items", "<IIB3xIB3xI", quest_items, align=4, count_symbol="data_n_quest_items")

    songs = [out.flag_tuple(label_of(title), [f"quests/Songs/{title}"]) for title in SONGS]
    out.blob.add_array("data_songs", "<IIB3xIB3xI", songs, align=4, count_symbol="data_n_songs")

    dungeons = []
    for dungeon, label in DUNGEON_LIST:
        row = [s_ref(label)]
        for item, item_label, acquired_title in DUNGEON_ITEMS:
            row.extend(out.flag_tuple(item_label, [f"dungeons/{dungeon}/{item}"], acquired_title))
        dungeons.append(tuple(row))
    out.blob.add_array("data_dungeons", "<I" + "IIB3xIB3xI" * 3, dungeons, align=4, count_symbol="data_n_dungeons")

    keys = [
        (s_ref(label_of(dungeon).replace("ganon castle", "ganon's castle")), out.field_hash(f"{dungeon} small keys"))
        for dungeon in DUNGEON_KEYS
    ]
    out.blob.add_array("data_small_keys", "<II", keys, align=4, count_symbol="data_n_small_keys")
    out.blob.add_raw_struct("data_skulltulas", "<II", (s_ref("skulltulas"), out.field_hash("Gold Skulltula tokens")))
    out.blob.add_raw_struct("data_double_defense", "<IIB3xIB3xI", out.flag_tuple("double defense", ["link/Abilities/Double defense"]))
    out.blob.add_raw_struct("data_agony", "<IIB3xIB3xI", out.flag_tuple("stone of agony", ["equipment/Effects & appearance/Stone of Agony equipped"], "Agony Stone"))


def write_bottles_and_abilities(out):
    bottles = []
    for bottle in "ABCDE":
        h, t = out.extra_field_pair(f"inventory/Items/Bottle {bottle}")
        available = out.extra_hash(f"inventory/Bottles/Bottle {bottle} available")
        contents = out.extra_hash(f"inventory/Bottles/Bottle {bottle} contents")
        bottles.append((h, t, available, contents))
    out.blob.add_array("data_bottles", "<IB3xII", bottles, align=4)

    choices = out.extra["inventory/Bottles/Bottle A contents"]["choices"]
    out.blob.add_array("data_bottle_names", "<I", [(s_ref(name.lower()),) for _, name in choices], align=4)
    out.blob.add_array("data_bottle_values", "<I", [(value,) for value, _ in choices], align=4)
    out.blob.add_array("data_bottle_acquired", "<I", [(out.acquired_val(BOTTLE_ACQ.get(name, "")),) for _, name in choices], align=4)
    out.blob.add_i32("data_n_bottle_contents", len(choices))
    out.blob.add_u32("data_acquired_bottle", out.acquired_val("Bottle"))

    strength = out.extra["link/Abilities/Strength"]
    out.blob.add_raw_struct("data_strength", "<IB3x", out.extra_field_pair("link/Abilities/Strength"))
    out.blob.add_array("data_strength_values", "<I", [(value,) for value, _ in strength["choices"]], align=4)
    out.blob.add_raw_struct("data_diving_depth", "<IB3x", out.extra_field_pair("link/Abilities/Diving depth"))
    out.blob.add_array("data_scale_depths", "<f", [(3.0,), (6.0,), (9.0,)], align=4)


def write_story(out, story):
    """The quests (sorted by label) with their stages, and the tutorial (action guide) fields. Returns the quests."""
    quests = sorted(story["quests"].items(), key=lambda item: quest_label(item[1]["name"]))
    stages = [(s_ref(stage),) for _, quest in quests for stage in quest["stages"]]
    out.blob.add_array("data_quest_stages", "<I", stages, align=4)
    qrows = []
    first = 0
    for hash_hex, quest in quests:
        key = murmur3(quest["name"].removeprefix("Step_"))
        qrows.append((s_ref(quest_label(quest["name"])), int(hash_hex, 16), key, len(quest["stages"]), first))
        first += len(quest["stages"])
    out.blob.add_array("data_quests", "<IIIBxH", qrows, align=4, count_symbol="data_n_quests")
    guides = story["action_guides"]
    guide_hashes = [(int(hash_hex, 16),) for hash_hex in guides.values()]
    out.blob.add_array("data_action_guides", "<I", guide_hashes, align=4, count_symbol="data_n_action_guides")
    out.blob.add_u32("data_action_guide_navi", int(guides["Navi"], 16))
    return quests


def name_parts(name):
    """The ways a place's name can be shortened in a spawn's name, without spaces: its whole name,
    or its start or end ('death mountain crater' -> 'crater', 'kakariko village' -> 'kakariko')."""
    words = name.split(" (")[0].split()
    return ({"".join(words[i:]) for i in range(len(words))}
            | {"".join(words[:i]) for i in range(1, len(words) + 1)})


def without_map_name(label, map_name):
    """A spawn's label without the words at its start that name its own map, which the breadcrumb
    already shows: in death mountain crater 'crater goron city side' -> 'goron city side', in
    kakariko village 'kakariko well side' -> 'well side' (spaces don't count). A label that is just
    the map's name is its entrance."""
    parts = name_parts(map_label(map_name))
    words = label.split()
    for n in range(len(words), 0, -1):
        if "".join(words[:n]) in parts:
            return " ".join(words[n:]) or "entrance"
    return label


def spawn_label(position, source, map_name):
    """A spawn's menu label: where it is, in words that make sense under its map's breadcrumb, plus
    where it's entered from and what it needs.

    'goron city crater side' (from death mountain crater), in goron city -> 'from death mountain
    crater'; 'start pos sage of fire' -> 'starting position (sage of fire)'; 'front of market' -> 'in
    front of market'; 'ShadowNocturne' -> 'from playing nocturne of shadow'. A spawn whose name is just
    a number is 'unnamed spawn <n>'."""
    origin = ""
    if source.startswith("from "):
        origin = pretty(source[len("from "):]).split(" (")[0]
    fixed = SPAWN_LABELS.get(f"{map_name}/{position}", SPAWN_LABELS.get(position))
    if fixed:
        return fixed
    # a warp song's pad ('ShadowNocturne'): by the song menu's name for the song
    words = pretty(position).split()
    song = len(words) == 2 and f"{words[1]} of {words[0]}"
    if song in {label_of(title) for title in SONGS}:
        return f"from playing {song}"
    if position.isdigit():
        label = f"unnamed spawn {position}"
    else:
        label = without_map_name(pretty(position), map_name)
        label = re.sub(r"\bfront of\b", "in front of", label)
        label = label.replace("sub event all boss battle", "boss rush").replace("sub event ", "")
        # '<kind> position <story step or place>' -> '<kind> position (<...>)'
        label = re.sub(r"^(starting position|restart position|entrance position) (?!\d)(.+)$", r"\1 (\2)", label)
        # '<place> side': the way in from that place
        side = re.fullmatch(r"(.+?) side\b(.*)", label)
        if side and (not origin or "".join(side[1].split()) in name_parts(origin)):
            label = f"from {origin or side[1]}{side[2]}"
    if origin and origin != label and not re.match(rf"from {re.escape(origin)}\b", label) \
            and f"(from {origin})" not in label:
        label = f"{label} (from {origin})"
    if position in GATED_SPAWNS:
        label = f"{label} [needs {GATED_SPAWNS[position]}]"
    return label


def write_warps(out, warps, starters):
    """The warp menu: maps by category then label, each with its spawns. Returns (maps, spawns)."""
    out.blob.add_array("data_warp_categories", "<I", [(s_ref(name),) for name in CATEGORIES], align=4)
    spawns, maps = [], []
    for map_category in range(len(CATEGORIES)):
        names = sorted((name for name in warps["spawns"] if category(name) == map_category), key=pretty)
        for name in names:
            first = len(spawns)
            for position, event, source in warps["spawns"][name]:
                if f"{name}/{position}" in HIDDEN_SPAWNS:
                    continue
                has_starter = int(bool(starters.get(name, {}).get(position)))
                spawns.append((s_ref(spawn_label(position, source, name)), s_ref(position), s_ref(event), has_starter))
            maps.append((s_ref(name), s_ref(map_label(name)), map_category, int(name in DUNGEONS), first, len(spawns) - first))
    out.blob.add_array("data_warp_maps", "<IIBBHH2x", maps, align=4, count_symbol="data_n_warp_maps")
    out.blob.add_array("data_spawns", "<IIIB3x", spawns, align=4, count_symbol="data_n_spawns")
    return maps, spawns


def write_airwalls(out, airwall_maps, prefix="air", what="walls"):
    names = {"air": ("data_airshapes", "data_airwalls", "data_airmaps"),
             "exit": ("data_exitshapes", "data_exits", "data_exitmaps")}[prefix]
    shapes, walls, maps = [], [], []
    for name in sorted(airwall_maps):
        first_wall = len(walls)
        for wall in airwall_maps[name]:
            first_shape = len(shapes)
            for shape in wall["shapes"]:
                if shape["type"] == "box":
                    shape_type = SHAPE_BOX
                    a, b, radius = shape["center"], shape["half"], 0.0
                else:
                    shape_type = SHAPE_CYLINDER
                    a, b, radius = shape["a"], shape["b"], shape["radius"]
                shapes.append((shape_type, a[0], a[1], a[2], b[0], b[1], b[2], radius))
            kind = WALL_KINDS[wall["link"]] if "link" in wall else 0
            t, r, s = wall["t"], wall["r"], wall["s"]
            walls.append((t[0], t[1], t[2], r[0], r[1], r[2], s[0], s[1], s[2], first_shape, len(shapes) - first_shape, kind))
        maps.append((s_ref(name), first_wall, len(walls) - first_wall))
    out.blob.add_array(names[0], "<B3x3f3ff", shapes, align=4)
    out.blob.add_array(names[1], "<3f3f3fHBB", walls, align=4)
    out.blob.add_array(names[2], "<IHH", maps, align=4, count_symbol=names[2].replace("data_", "data_n_"))
    return walls, maps


def write_rails(out, rail_maps):
    points, rails, maps, all_rails = [], [], [], []
    for name in sorted(rail_maps):
        first_rail = len(rails)
        for rail in rail_maps[name]:
            all_rails.append(rail)
            first = len(points)
            for x, y, z, yaw, wait in rail["points"]:
                points.append((x, y, z, yaw, wait))
            rails.append((first, len(points) - first, 1 if rail["closed"] else 0))
        maps.append((s_ref(name), first_rail, len(rails) - first_rail))
    out.blob.add_array("data_rail_points", "<3fff", points, align=4)
    out.blob.add_array("data_rails", "<HHBx", rails, align=2)
    out.blob.add_array("data_railmaps", "<IHH", maps, align=4, count_symbol="data_n_railmaps")
    owners = sorted((int(instance), index) for index, rail in enumerate(all_rails)
                    for instance, _name in rail.get("owners", []))
    out.blob.add_array("data_rail_owners", "<QH6x", owners, align=8, count_symbol="data_n_rail_owners")
    return rails, maps


INTERACT_SHAPES = {"fan": 0, "cylinderfan": 1, "sphere": 2, "box": 3}  # interact_area_t shape (data.h)


def write_interactions(out, actors, doors):
    areas, clients, rows = [], [], []
    for name in sorted(actors):
        first_client = len(clients)
        for client in actors[name]:
            first_area = len(areas)
            for area in client["areas"]:
                lo, hi = area.get("min", [0, 0, 0]), area.get("max", [0, 0, 0])
                areas.append((INTERACT_SHAPES[area["shape"]], 1 if area["from_link"] else 0,
                              1 if area.get("sized") else 0,
                              area.get("radius", 0), area.get("margin", 0), area.get("angle", 0),
                              area.get("top", 0), area.get("bottom", 0),
                              lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]))
            clients.append((s_ref(client["action"]), 1 if client["lock_on"] else 0, first_area, len(areas) - first_area))
        door = (doors or {}).get(name) or {}
        rows.append((s_ref(name), first_client, len(clients) - first_client, door.get("radius", 0), int(door.get("wait", 0))))
    out.blob.add_array("data_interact_areas", "<BBBx5f3f3f", areas, align=4)
    out.blob.add_array("data_interact_clients", "<IBxHB3x", clients, align=4)
    out.blob.add_array("data_interact_actors", "<IHBxfH2x", rows, align=4, count_symbol="data_n_interact_actors")
    return rows


PLACE_KINDS = {"room": "PLACE_ROOM", "grotto": "PLACE_GROTTO", "interior": "PLACE_INTERIOR"}


def write_places(out, place_maps):
    places, maps = [], []
    for name in sorted(place_maps):
        first = len(places)
        for place in place_maps[name]:
            pos = place["pos"]
            places.append((s_ref(place["label"]), PLACE_KIND_ID[place["kind"]], pos[0], pos[1], pos[2]))
        maps.append((s_ref(name), first, len(places) - first))
    out.blob.add_array("data_places", "<IB3x3f", places, align=4)
    out.blob.add_array("data_placemaps", "<IHH", maps, align=4, count_symbol="data_n_placemaps")
    return places, maps


FLAG_TYPES = ("Bool", "Int", "Enum", "Float")


def write_flag_names():
    """src/game/generated/flagnames.{bin,S}: the names of the fields the flag log records and of their Enum choices, sorted by hash for a binary search (flagnames.h)."""
    fields = [f for f in read_json("gamedata_fields.json") if f.get("n") and (
              (f["t"] in FLAG_TYPES and f.get("s") == 0 and not f.get("r", 0) & 1) or f["t"] == "String64")]
    named = {int(f["h"], 16): f["n"] for f in fields}
    choices = {(int(f["h"], 16), murmur3(c), c) for f in fields if f["t"] == "Enum" for c in f.get("v", [])}
    for key, quest in read_json("story.json")["quests"].items():
        named.setdefault(int(key, 16), quest["name"])
        choices |= {(int(key, 16), murmur3(stage), stage) for stage in quest.get("stages", [])}
    names = sorted(named.items())
    choices = sorted(choices)
    global STRS
    STRS = StringPool("flagnames_strs")
    blob = BlobWriter("flagnames", "Generated by tools/gendata.py from gamedata_fields.json and story.json. Don't edit by hand.")
    blob.add_array("flagnames", "<II", [(h, s_ref(n)) for h, n in names], align=4, count_symbol="flagnames_count")
    blob.add_array("flagchoices", "<III", [(f, c, s_ref(n)) for f, c, n in choices], align=4, count_symbol="flagchoices_count")
    blob.add_bytes("flagnames_strs", STRS.bytes(), align=1)
    blob.write(ROOT / "src/game/generated")
    print(f"src/game/generated/flagnames.bin: {len(names)} flag names, {len(choices)} Enum choices")


SESSION_TYPES = ("Bool", "Int", "UInt", "Float", "Enum", "String64", "Vector3")
SESSION_SKIP_PREFIXES = ("Sequence_", "System_", "UI_", "DebugParam", "ActionGuide_", "Shop_", "Scrub_Business_Temp",
                         "SelectedSaveDataListBtnIndex", "IsSkipRetrySequence", "SkipChangeSceneGameDataReset",
                         "IsUnvisiblePlayerStatusScreen", "IsEnableUseAmiibo", "WaitEquip_", "IsOcarinaEvent_",
                         "PlayerStatus.HasToSetInvincibleAfterLoad", "GameOver", "Event_", "Test_", "UIApp",
                         "DontShowLocation", "IsPlayerDead", "PlayerDeadReason", "IsGameOver", "IsBossBattle")
SESSION_SKIP_WORDS = ("ForMessage", "Request", "PlayingEvent", "EventFlowTerminate", "Temporary", "TempTime", "Demo")


def write_session_fields():
    """src/game/generated/memfilefields.{bin,S}: the unsaved fields a memfile also restores."""
    fields = [f for f in read_json("gamedata_fields.json")
              if f.get("n") and f["t"] in SESSION_TYPES and f.get("s") == -1
              and not f["n"].startswith(SESSION_SKIP_PREFIXES) and not any(w in f["n"] for w in SESSION_SKIP_WORDS)]
    names = sorted({int(f["h"], 16): f["n"] for f in fields}.items())
    global STRS
    STRS = StringPool("memfilefields_strs")
    blob = BlobWriter("memfilefields", "Generated by tools/gendata.py from gamedata_fields.json. Don't edit by hand.")
    blob.add_array("memfilefields", "<II", [(h, s_ref(n)) for h, n in names], align=4, count_symbol="memfilefields_count")
    blob.add_bytes("memfilefields_strs", STRS.bytes(), align=1)
    blob.write(ROOT / "src/game/generated")
    print(f"src/game/generated/memfilefields.bin: {len(names)} session fields")


def main():
    field_hashes = read_json("field_hashes.json")
    extra = read_json("extra_fields.json")
    story = read_json("story.json")
    warps = read_json("warps.json")
    starters = read_json("spawn_starters.json")
    out = DataWriter(field_hashes, extra)
    global STRS
    STRS = StringPool("data_strs")

    write_items(out)
    write_quest_status(out)
    write_bottles_and_abilities(out)
    quests = write_story(out, story)
    maps, spawns = write_warps(out, warps, starters)
    walls, airwall_maps = write_airwalls(out, read_json("airwalls.json")["maps"])
    exits, exit_maps = write_airwalls(out, read_json("exits.json")["maps"], prefix="exit")
    places, place_maps = write_places(out, read_json("places.json")["maps"])
    rails, rail_maps = write_rails(out, read_json("rails.json")["maps"])
    interactions = read_json("interactions.json")
    interacting = write_interactions(out, interactions["actors"], interactions.get("doors"))

    missing = [title for kind, title in ITEM_SCREEN if kind in ("owned",) and title not in out.fields]
    missing += [title for title in GEAR if title not in out.fields]
    if missing:
        sys.exit(f"missing fields: {missing}")
    out.blob.add_bytes("data_strs", STRS.bytes(), align=1)
    out.blob.write(ROOT / "src/game/generated")
    print(f"src/game/generated/data.bin: {len(maps)} maps, {len(spawns)} spawns, {len(quests)} quests, "
          f"{len(walls)} air walls in {len(airwall_maps)} maps, {len(exits)} loading zones in {len(exit_maps)} maps, "
          f"{len(places)} places in {len(place_maps)} maps, {len(rails)} paths in {len(rail_maps)} maps, "
          f"{len(interacting)} actors with interactions")
    write_flag_names()
    write_session_fields()


if __name__ == "__main__":
    main()
