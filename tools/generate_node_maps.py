#!/usr/bin/env python3
"""Generate KX Trainer resource-node map files from a local TacO marker pack.

Exports gathering nodes, Greater Arcane Chests in the three SotO zones,
Visions of Eternity magic mirrors plus medium/large obscured chests, Bjora
Marches essence chests, Eternal Ice and Norn chests, and Pact Supply Network
agents. Coordinates in TacO/Mumble are metres with
Y up; KX Trainer native coordinates are those values multiplied by 1.23 with
no axis swap (the same conversion used by the Lamplighter data).

Usage:
    python -I tools/generate_node_maps.py --tekkit-zip <Tekkit zip> \
        --assumine-zip <Assumine pack zip> --lady-elyssa-zip <Lady Elyssa pack zip>

The output is written to data/nodes/maps/<mapId>.json plus data/nodes/README.txt.
"""

from __future__ import annotations

import argparse
import json
import math
import sys
import zipfile
import xml.etree.ElementTree as ET
from pathlib import Path

SCALE = 1.23
SCHEMA_VERSION = 1
COORDINATE_SYSTEM = "kx-trainer-native"

# Tekkit spells "arcane" as "archane" in these keys. Exclude minor chests.
CHEST_TYPE = "greater_arcane_chest"
CHEST_MAPS = {1510: "skywatcharchipelago", 1517: "amnytas", 1526: "innernayos"}
ELYSSA_CHEST = "legs.chests.arcane.greater"

# Visions of Eternity magic mirrors and obscured chests. Lady Elyssa classifies
# the chests by size; Tekkit and Assumine supply the mirror positions and the
# unclassified Leyspring Hollows chests.
MIRROR_TYPE = "magic_mirror"
LARGE_CHEST_TYPE = "hidden_chest_large"
MEDIUM_CHEST_TYPE = "hidden_chest_medium"
UNCLASSIFIED_CHEST_TYPE = "hidden_chest"
VOE_MAPS = {1593, 1595, 1622, 1633}
VOE_LABELS = {
    MIRROR_TYPE: "魔镜",
    LARGE_CHEST_TYPE: "大型隐秘宝箱",
    MEDIUM_CHEST_TYPE: "中型隐秘宝箱",
    UNCLASSIFIED_CHEST_TYPE: "隐秘宝箱",
}
VOE_MERGE_RADIUS = 5 * SCALE

# Bjora Marches essence chests and Eternal Ice nodes from the Tekkit pack.
BJORA_MAP = 1343
BJORA_CHEST_TYPES = {
    "resilience": ("essence_chest_resilience", "坚韧宝箱"),
    "valor": ("essence_chest_valor", "勇气宝箱"),
    "vigilance": ("essence_chest_vigilance", "警惕宝箱"),
}
ETERNAL_ICE_TYPE = "eternal_ice"
BJORA_LABELS = {
    "essence_chest_resilience": "坚韧宝箱",
    "essence_chest_valor": "勇气宝箱",
    "essence_chest_vigilance": "警惕宝箱",
    ETERNAL_ICE_TYPE: "永恒之冰节点",
}

# Bjora Marches Norn chests from the Tekkit treasure-hunter category. The
# eleven named chests have fixed positions; the E2 entry contributes 52
# candidate spawn points for the eastern Norn chest.
NORN_CHEST_TYPE = "norn_chest"
NORN_LABELS = {NORN_CHEST_TYPE: "诺恩宝箱"}

# Pact Supply Network agents from the Tekkit pack. The pack also contains route
# start signs and "next agent" teleport markers; only the actual vendor POIs are
# exported so the map files do not fill up with navigation aids.
PACT_AGENT_TYPE = "pact_supply_agent"
PACT_LABELS = {PACT_AGENT_TYPE: "契约团探员"}
PACT_WEEKDAYS = {
    "monday": "周一",
    "tuesday": "周二",
    "wednesday": "周三",
    "thursday": "周四",
    "friday": "周五",
    "saturday": "周六",
    "sunday": "周日",
}

# Marker category name -> (type key, display name).
NODE_CATEGORIES = {
    # Tekkit: flax and rich ore.
    "tw_gatheringnodes_flax_node": ("flax", "亚麻"),
    "tw_gatheringnodes_iron_node": ("rich_iron", "富铁矿"),
    "tw_gatheringnodes_platinum_node": ("rich_platinum", "富铂矿"),
    "tw_gatheringnodes_mithril_node": ("rich_mithril", "富秘银矿"),
    "tw_gatheringnodes_orichalcum_node": ("rich_orichalcum", "富奥里卡铜矿"),
    "tw_gatheringnodes_silver_node": ("rich_silver", "富银矿"),
    # Assumine: Janthir Wilds gathering routes.
    "cjfm_lowlandshore_gatheringnodes_honeyflower": ("honeyflower", "蜜花"),
    "cjfm_lowlandshore_gatheringnodes_lowlandpinesapling": ("lowland_pine_sapling", "低地松树树苗"),
    "cjks_mistburnedbarrens_gatheringnodes_titanheatstones": ("titan_heatstone", "泰坦热力石"),
    "cjks_mistburnedbarrens_gatheringnodes_mursaatobsidianchunk": ("mursaat_obsidian", "末世魔黑曜石"),
}

# Map-specific categories whose POIs are all rich veins.
RICH_VEIN_CATEGORIES = {
    "tw_hot_vb_richveins": ("rich_vein", "富矿"),
    "tw_lws4_jahaibluffs_richveins": ("rich_vein", "富矿"),
}

TYPE_ORDER = {
    "flax": 0,
    "rich_iron": 1,
    "rich_platinum": 2,
    "rich_mithril": 3,
    "rich_orichalcum": 4,
    "rich_silver": 5,
    "rich_vein": 6,
    "honeyflower": 10,
    "lowland_pine_sapling": 11,
    "titan_heatstone": 12,
    "mursaat_obsidian": 13,
    "magic_mirror": 20,
    "hidden_chest_large": 21,
    "hidden_chest_medium": 22,
    "hidden_chest": 23,
    "essence_chest_resilience": 30,
    "essence_chest_valor": 31,
    "essence_chest_vigilance": 32,
    "eternal_ice": 33,
    "pact_supply_agent": 40,
    "norn_chest": 41,
}

# Names returned by https://api.guildwars2.com/v2/maps/<id>.
MAP_NAMES = {
    15: "Queensdale",
    17: "Harathi Hinterlands",
    19: "Plains of Ashford",
    20: "Blazeridge Steppes",
    21: "Fields of Ruin",
    22: "Fireheart Rise",
    23: "Kessex Hills",
    24: "Gendarran Fields",
    25: "Iron Marches",
    26: "Dredgehaunt Cliffs",
    27: "Lornar's Pass",
    28: "Wayfarer Foothills",
    29: "Timberline Falls",
    30: "Frostgorge Sound",
    31: "Snowden Drifts",
    32: "Diessa Plateau",
    34: "Caledon Forest",
    35: "Metrica Province",
    39: "Mount Maelstrom",
    51: "Straits of Devastation",
    53: "Sparkfly Fen",
    54: "Brisban Wildlands",
    62: "Cursed Shore",
    65: "Malchor's Leap",
    73: "Bloodtide Coast",
    873: "Southsun Cove",
    988: "Dry Top",
    1015: "The Silverwastes",
    1045: "Tangled Depths",
    1052: "Verdant Brink",
    1165: "Bloodstone Fen",
    1178: "Bitterfrost Frontier",
    1195: "Draconis Mons",
    1210: "Crystal Oasis",
    1211: "Desert Highlands",
    1226: "The Desolation",
    1228: "Elon Riverlands",
    1248: "Domain of Vabbi",
    1301: "Jahai Bluffs",
    1343: "Bjora Marches",
    1510: "Skywatch Archipelago",
    1517: "Amnytas",
    1526: "Inner Nayos",
    1550: "Lowland Shore",
    1575: "Mistburned Barrens",
    1593: "Starlit Weald",
    1595: "Shipwreck Strand",
    1622: "Eternity's Garden",
    1633: "Leyspring Hollows",
}

TEKKIT_FILES = (
    "tw_core_gatheringnodes.xml",
    "tw_core_pact_supply_network.xml",
    "tw_exp01_hot01_verdantbrink.xml",
    "tw_lws04e04_jahaibluffs.xml",
    "tw_exp06_voe.xml",
    "tw_lws05e0102_bjoramarches.xml",
)
ASSUMINE_FILES = (
    "Assumine_caijifamu.xml",
    "Assumine_caijikuangshi.xml",
    "Assumine_MirroAndChest.xml",
)


def read_pack_entry(zip_path: Path, entry_name: str) -> ET.Element:
    """Reads one XML entry from the marker pack without extracting the archive."""
    with zipfile.ZipFile(zip_path) as archive:
        try:
            raw = archive.read(entry_name)
        except KeyError as error:
            raise SystemExit(f"Marker pack entry not found: {entry_name}") from error
    try:
        return ET.fromstring(raw)
    except ET.ParseError as error:
        raise SystemExit(f"Could not parse {entry_name}: {error}") from error


def category_names(root: ET.Element) -> dict[str, str]:
    """Returns category name -> tip-name/display-name for tooltips."""
    names: dict[str, str] = {}
    for element in root.iter("MarkerCategory"):
        name = element.get("name")
        label = element.get("tip-name") or element.get("DisplayName")
        if name and label:
            names[name] = label
    return names


def finite_float(value: str | None) -> float | None:
    """Parses a finite float, returning None for missing or invalid values."""
    if value is None:
        return None
    try:
        number = float(value)
    except ValueError:
        return None
    return number if math.isfinite(number) else None


def voe_info(map_id: int, poi_type: str) -> tuple[str, str] | None:
    """Returns the mirror or obscured-chest type for a VoE POI, or None.

    Lady Elyssa stores the size class in the category path. Assumine uses
    map-specific paths with a trailing ``chest.l``/``chest.m``. Tekkit only
    marks generic chests, so they stay unclassified and are used only for
    Leyspring Hollows, where no size-classified source exists.
    """
    if map_id not in VOE_MAPS:
        return None

    if poi_type == "legs.chests.magic.mirror":
        return (MIRROR_TYPE, VOE_LABELS[MIRROR_TYPE])
    if poi_type == "legs.chests.magic.large":
        return (LARGE_CHEST_TYPE, VOE_LABELS[LARGE_CHEST_TYPE])
    if poi_type == "legs.chests.magic.medium":
        return (MEDIUM_CHEST_TYPE, VOE_LABELS[MEDIUM_CHEST_TYPE])

    parts = poi_type.split(".")
    if parts[:2] == ["Assumine", "mirroandchest"]:
        if parts[-1] == "magicmirrors":
            return (MIRROR_TYPE, VOE_LABELS[MIRROR_TYPE])
        if len(parts) >= 2 and parts[-2] == "chest":
            if parts[-1] == "l":
                return (LARGE_CHEST_TYPE, VOE_LABELS[LARGE_CHEST_TYPE])
            if parts[-1] == "m":
                return (MEDIUM_CHEST_TYPE, VOE_LABELS[MEDIUM_CHEST_TYPE])
        return None

    if "_mirrorsandobscuredchests_mirror" in poi_type:
        return (MIRROR_TYPE, VOE_LABELS[MIRROR_TYPE])
    if map_id == 1633 and "_mirrorsandobscuredchests_chest" in poi_type:
        return (UNCLASSIFIED_CHEST_TYPE, VOE_LABELS[UNCLASSIFIED_CHEST_TYPE])
    return None


def bjora_info(map_id: int, poi_type: str) -> tuple[str, str] | None:
    """Returns the Bjora Marches essence-chest or Eternal Ice type, or None.

    Tekkit groups the resilience, valor and vigilance chests under
    ``essencelooter`` and the harvestable ice under ``eternalicenodes``.
    """
    if map_id != BJORA_MAP:
        return None
    if "essencelooter_" in poi_type:
        for key, info in BJORA_CHEST_TYPES.items():
            if f"essencelooter_{key}" in poi_type:
                return info
        return None
    if "eternalicenodes_eternalicenode" in poi_type:
        return (ETERNAL_ICE_TYPE, BJORA_LABELS[ETERNAL_ICE_TYPE])
    return None


def norn_info(map_id: int, poi_type: str) -> tuple[str, str] | None:
    """Returns the Bjora Marches Norn-chest type, or None.

    Tekkit groups the eleven named chests and 52 eastern candidate markers
    under ``bjoramarchestreasurehunter_chest*``.
    """
    if map_id != BJORA_MAP:
        return None
    if "bjoramarchestreasurehunter_chest" in poi_type:
        return (NORN_CHEST_TYPE, NORN_LABELS[NORN_CHEST_TYPE])
    return None


def pact_info(_map_id: int, poi_type: str) -> tuple[str, str] | None:
    """Returns the Pact Supply Network agent type, or None.

    Only the vendor POIs are exported. The pack's route start signs and
    ``sign_teleport*`` navigation markers are deliberately ignored.
    """
    if poi_type.endswith("pactsupplyagents"):
        return (PACT_AGENT_TYPE, PACT_LABELS[PACT_AGENT_TYPE])
    return None


def pact_weekday(poi_type: str) -> str:
    """Returns the Chinese weekday encoded in a Pact agent category path."""
    for key, label in PACT_WEEKDAYS.items():
        if f"_{key}_" in poi_type:
            return label
    return ""


def merge_nearby(nodes: list[dict]) -> list[dict]:
    """Merges same-type markers within five metres across packs.

    The first marker keeps its coordinates and any duplicate GUID is recorded
    in ``alsoMarkedBy`` so the source provenance is not lost.
    """
    kept: list[dict] = []
    for node in nodes:
        match = next(
            (candidate for candidate in kept
             if candidate["type"] == node["type"] and
             math.dist([candidate[k] for k in "xyz"], [node[k] for k in "xyz"]) <= VOE_MERGE_RADIUS),
            None,
        )
        if match is None:
            kept.append(node)
        elif node["id"]:
            existing = match.get("alsoMarkedBy", "")
            match["alsoMarkedBy"] = f"{existing},{node['id']}" if existing else node["id"]
    return kept


def merge_chests(nodes: list[dict]) -> list[dict]:
    """Keep Tekkit coordinates when both packs mark a chest within five metres."""
    primary = [n for n in nodes if n["sourceType"] != ELYSSA_CHEST]
    extra = []
    for point in nodes:
        if point["sourceType"] != ELYSSA_CHEST:
            continue
        match = next((n for n in primary if n["type"] == CHEST_TYPE and
                      math.dist([n[k] for k in "xyz"], [point[k] for k in "xyz"]) <= 5 * SCALE), None)
        if match is None:
            extra.append(point)
        else:
            match["alsoMarkedBy"] = point["id"]
    return primary + extra


def collect_nodes(packs: list[tuple[Path, tuple[str, ...]]]) -> tuple[dict[int, list[dict]], dict[int, set[tuple[str, str]]]]:
    """Collects selected node POIs grouped by map ID and the archive/file pairs that supplied them."""
    grouped: dict[int, list[dict]] = {}
    sources: dict[int, set[tuple[str, str]]] = {}

    for zip_path, entry_names in packs:
        for entry_name in entry_names:
            root = read_pack_entry(zip_path, entry_name)
            tip_names = category_names(root)
            source_index = 0
            for poi in root.iter("POI"):
                source_index += 1
                poi_type = poi.get("type", "")
                category = poi_type.rsplit(".", 1)[-1]
                map_id_text = poi.get("MapID", "")
                try:
                    map_id = int(map_id_text)
                except ValueError:
                    continue
                if map_id <= 0:
                    continue
                info = NODE_CATEGORIES.get(category) or RICH_VEIN_CATEGORIES.get(category)
                region = CHEST_MAPS.get(map_id)
                if region and (poi_type == ELYSSA_CHEST or
                               category == f"tw_soto_{region}_archanechests_majorarchanechest"):
                    info = (CHEST_TYPE, "大型秘法宝箱")
                if info is None:
                    info = voe_info(map_id, poi_type)
                if info is None:
                    info = bjora_info(map_id, poi_type)
                if info is None:
                    info = norn_info(map_id, poi_type)
                if info is None:
                    info = pact_info(map_id, poi_type)
                if info is None:
                    continue

                x = finite_float(poi.get("xpos"))
                y = finite_float(poi.get("ypos"))
                z = finite_float(poi.get("zpos"))
                if x is None or y is None or z is None:
                    print(f"WARN: skipped a POI without finite coordinates in {entry_name}", file=sys.stderr)
                    continue

                node_type, display_name = info
                name = tip_names.get(category, display_name)
                guid = poi.get("GUID", "").strip()
                node = {
                    "id": guid,
                    "type": node_type,
                    "name": name,
                    "x": round(x * SCALE, 5),
                    "y": round(y * SCALE, 5),
                    "z": round(z * SCALE, 5),
                    "sourceType": poi_type,
                    "sourceOrder": source_index,
                }
                grouped.setdefault(map_id, []).append(node)
                sources.setdefault(map_id, set()).add((zip_path.name, entry_name))

    # Deduplicate by GUID when present, otherwise by type and exact coordinates.
    result: dict[int, list[dict]] = {}
    for map_id, nodes in grouped.items():
        seen: set[tuple] = set()
        unique: list[dict] = []
        for node in nodes:
            key = node["id"] if node["id"] else (node["type"], node["x"], node["y"], node["z"])
            if key in seen:
                continue
            seen.add(key)
            unique.append(node)
        if map_id in CHEST_MAPS:
            unique = merge_chests(unique)
        if map_id in VOE_MAPS or map_id == BJORA_MAP or any(
                node["type"] == PACT_AGENT_TYPE for node in unique
            ):
            unique = merge_nearby(unique)
        unique.sort(key=lambda item: (TYPE_ORDER.get(item["type"], 99), item["sourceType"] == ELYSSA_CHEST,
                                     item["sourceOrder"], item["id"]))
        bjora_counts: dict[str, int] = {}
        norn_totals: dict[str, int] = {}
        norn_counts: dict[str, int] = {}
        pact_counts: dict[tuple[str, str], int] = {}
        for node in unique:
            if node["type"] == NORN_CHEST_TYPE:
                norn_totals[node["sourceType"]] = norn_totals.get(node["sourceType"], 0) + 1
        for order, node in enumerate(unique, start=1):
            node["order"] = order
            if node["type"] == CHEST_TYPE:
                node["name"] = f"大型秘法宝箱 {order:02d}" + ("" if "alsoMarkedBy" in node else " *")
            elif node["type"] in VOE_LABELS:
                node["name"] = f"{VOE_LABELS[node['type']]} {order:02d}"
            elif node["type"] in BJORA_LABELS:
                count = bjora_counts.get(node["type"], 0) + 1
                bjora_counts[node["type"]] = count
                node["name"] = f"{BJORA_LABELS[node['type']]} {count:02d}"
            elif node["type"] == NORN_CHEST_TYPE:
                base_name = node["name"] or NORN_LABELS[NORN_CHEST_TYPE]
                if norn_totals.get(node["sourceType"], 1) > 1:
                    count = norn_counts.get(node["sourceType"], 0) + 1
                    norn_counts[node["sourceType"]] = count
                    node["name"] = f"{base_name} {count:02d}"
                else:
                    node["name"] = base_name
            elif node["type"] == PACT_AGENT_TYPE:
                weekday = pact_weekday(node["sourceType"])
                key = (node["type"], weekday)
                count = pact_counts.get(key, 0) + 1
                pact_counts[key] = count
                prefix = f"{PACT_LABELS[node['type']]}（{weekday}）" if weekday else PACT_LABELS[node["type"]]
                node["name"] = f"{prefix}{count:02d}"
            if not node["id"]:
                node["id"] = f"{map_id}-{node['type']}-{order}"
        result[map_id] = unique

    return result, sources


def write_map_files(nodes_by_map: dict[int, list[dict]], sources_by_map: dict[int, set[tuple[str, str]]],
                    out_root: Path) -> None:
    """Writes one JSON file per map and a shared README."""
    maps_dir = out_root / "maps"
    maps_dir.mkdir(parents=True, exist_ok=True)

    for map_id in sorted(nodes_by_map):
        nodes = nodes_by_map[map_id]
        map_sources = sources_by_map.get(map_id, set())
        categories = {node["sourceType"].rsplit(".", 1)[-1] for node in nodes}
        if any("alsoMarkedBy" in node for node in nodes):
            categories.add(ELYSSA_CHEST.rsplit(".", 1)[-1])
        document = {
            "schemaVersion": SCHEMA_VERSION,
            "mapId": map_id,
            "mapName": MAP_NAMES.get(map_id, f"Map {map_id}"),
            "coordinateSystem": COORDINATE_SYSTEM,
            "coordinateConversion": {
                "from": "taco-mumble-metres-y-up",
                "scale": SCALE,
                "axisOrder": ["x", "y", "z"],
                "note": "x, y and z are each multiplied by 1.23; no axis swap.",
            },
            "source": {
                "packs": sorted({archive for archive, _ in map_sources}),
                "files": sorted({entry for _, entry in map_sources}),
                "categories": sorted(categories),
                "note": "Candidate spawn points, not live node detection. Verify landing points in game.",
            },
            "nodes": nodes,
        }
        path = maps_dir / f"{map_id}.json"
        path.write_text(json.dumps(document, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

    archives = sorted({archive for map_sources in sources_by_map.values() for archive, _ in map_sources})
    files = sorted({entry for map_sources in sources_by_map.values() for _, entry in map_sources})
    chest_notes = ""
    if "LadyElyssa-Chests.xml" in files:
        chest_notes = (
            "Greater Arcane Chests in Skywatch Archipelago, Amnytas and Inner Nayos\n"
            "are from Tekkit and Lady Elyssa. Markers within 5 metres across packs\n"
            "use the Tekkit position and store Lady Elyssa's GUID in alsoMarkedBy.\n"
            "* indicates a single-source location.\n\n"
        )
    voe_notes = ""
    if any(map_id in VOE_MAPS for map_id in nodes_by_map):
        voe_notes = (
            "Visions of Eternity magic mirrors and obscured chests in Starlit Weald,\n"
            "Shipwreck Strand, Eternity's Garden and Leyspring Hollows are from\n"
            "Assumine, Lady Elyssa and Tekkit. Medium and large chests are the size\n"
            "classes used by Lady Elyssa; Leyspring Hollows chests are unclassified\n"
            "because no source labels their size. Markers within 5 metres across\n"
            "packs are merged by type. Mirrors and chests appear only after solving\n"
            "the in-game mirror minigame, and chests may fail to spawn.\n\n"
        )
    bjora_notes = ""
    if BJORA_MAP in nodes_by_map:
        bjora_notes = (
            "Bjora Marches resilience, valor and vigilance essence chests and\n"
            "Eternal Ice nodes are from the Tekkit pack. Essence chests require the\n"
            "matching essence to open; the ice nodes are harvestable. Markers within\n"
            "5 metres are merged by type.\n\n"
        )
    norn_notes = ""
    if any(node["type"] == NORN_CHEST_TYPE for node in nodes_by_map.get(BJORA_MAP, [])):
        norn_notes = (
            "Bjora Marches Norn chests are from Tekkit's treasure-hunter category.\n"
            "Eleven named chests are fixed locations; the E2 entry has 52 candidate\n"
            "markers, one pair within 5 metres is merged, leaving 51 spawn points\n"
            "for the eastern Norn chest. A candidate may be empty.\n\n"
        )
    pact_notes = ""
    if any(node["type"] == PACT_AGENT_TYPE for nodes in nodes_by_map.values() for node in nodes):
        pact_notes = (
            "Pact Supply Network agents are from the Tekkit pack. Each agent is\n"
            "available only on its weekday. The pack's route start signs and\n"
            "navigation markers are not exported as separate points.\n\n"
        )
    readme = out_root / "README.txt"
    readme.write_text(
        "KX Trainer resource node data\n"
        "=============================\n\n"
        "Sources:\n"
        + "".join(f"- {archive}\n" for archive in archives)
        + "\nFiles:\n"
        + "".join(f"- {entry}\n" for entry in files)
        + "\nCategories: flax and rich ore from the Tekkit pack; Janthir Wilds\n"
          "gathering routes from the Assumine pack; SotO Greater Arcane Chests,\n"
          "VoE magic mirrors and obscured chests, Bjora Marches essence chests,\n"
          "Eternal Ice and Norn chests, and Pact Supply Network agents from\n"
          "Tekkit, Lady Elyssa and the Assumine route pack.\n\n"
        + chest_notes
        + voe_notes
        + bjora_notes
        + norn_notes
        + pact_notes
        + "Coordinates: TacO/Mumble metres (Y up). Each axis is multiplied by 1.23 to\n"
          "match KX Trainer native units. No axis swap is performed.\n\n"
          "Caveats: these are candidate spawn points, not live node detection. Nodes may\n"
          "be absent, on a respawn timer, or already harvested by the current character.\n"
          "The landing points have not been verified in game; raise the landing offset\n"
          "if a teleport ends inside terrain.\n\n"
          "License: the marker packs do not include license files. Confirm the original\n"
          "authors' terms before redistributing a public build.\n",
        encoding="utf-8",
    )


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--tekkit-zip",
        type=Path,
        default=Path(r"D:\TacO_20260930\POIs\星岬岛路线包_Tekkit_20260930.zip"),
        help="Path to the Tekkit marker pack zip.",
    )
    parser.add_argument(
        "--assumine-zip",
        type=Path,
        default=Path(r"D:\TacO_20260930\POIs\星岬岛路线包_其他路线包_20251218.zip"),
        help="Path to the Assumine marker pack zip (optional).",
    )
    parser.add_argument(
        "--lady-elyssa-zip",
        type=Path,
        help="Also generate SotO and VoE chest data from Tekkit and the Lady Elyssa marker pack (not the AP pack).",
    )
    parser.add_argument(
        "--out",
        type=Path,
        default=Path(__file__).resolve().parents[1] / "data" / "nodes",
        help="Output directory (default: <repo>/data/nodes).",
    )
    args = parser.parse_args()

    if not args.tekkit_zip.is_file():
        print(f"Marker pack not found: {args.tekkit_zip}", file=sys.stderr)
        return 1

    packs: list[tuple[Path, tuple[str, ...]]] = [(args.tekkit_zip, TEKKIT_FILES)]
    if args.lady_elyssa_zip is not None:
        if not args.lady_elyssa_zip.is_file():
            parser.error(f"Lady Elyssa marker pack not found: {args.lady_elyssa_zip}")
        packs.append((args.tekkit_zip, ("tw_exp04_soto.xml",)))
        packs.append((args.lady_elyssa_zip, ("LadyElyssa-Chests.xml",)))
    if args.assumine_zip.is_file():
        packs.append((args.assumine_zip, ASSUMINE_FILES))
    else:
        print(f"WARN: Assumine pack not found; skipping: {args.assumine_zip}", file=sys.stderr)

    nodes_by_map, sources_by_map = collect_nodes(packs)
    if not nodes_by_map:
        print("No node POIs were found in the selected categories.", file=sys.stderr)
        return 1

    write_map_files(nodes_by_map, sources_by_map, args.out)

    total = sum(len(nodes) for nodes in nodes_by_map.values())
    print(f"Wrote {len(nodes_by_map)} map files with {total} nodes to {args.out}")
    for map_id in sorted(nodes_by_map):
        counts: dict[str, int] = {}
        for node in nodes_by_map[map_id]:
            counts[node["type"]] = counts.get(node["type"], 0) + 1
        summary = ", ".join(f"{node_type}={count}" for node_type, count in sorted(counts.items()))
        print(f"  {map_id:>5} {MAP_NAMES.get(map_id, 'Map'):<22} {summary}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
