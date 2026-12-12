#!/usr/bin/env python3
"""Generate KX Trainer resource-node map files from a local TacO marker pack.

Only the gathering categories listed in NODE_CATEGORIES and the map-specific
rich-vein categories are exported. Coordinates in TacO/Mumble are metres with
Y up; KX Trainer native coordinates are those values multiplied by 1.23 with
no axis swap (the same conversion used by the Lamplighter data).

Usage:
    python -I tools/generate_node_maps.py --tekkit-zip <Tekkit zip> \
        --assumine-zip <Assumine pack zip>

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
}

# Names returned by https://api.guildwars2.com/v2/maps/<id>.
MAP_NAMES = {
    17: "Harathi Hinterlands",
    20: "Blazeridge Steppes",
    21: "Fields of Ruin",
    22: "Fireheart Rise",
    23: "Kessex Hills",
    24: "Gendarran Fields",
    25: "Iron Marches",
    26: "Dredgehaunt Cliffs",
    27: "Lornar's Pass",
    29: "Timberline Falls",
    30: "Frostgorge Sound",
    31: "Snowden Drifts",
    32: "Diessa Plateau",
    39: "Mount Maelstrom",
    51: "Straits of Devastation",
    53: "Sparkfly Fen",
    54: "Brisban Wildlands",
    62: "Cursed Shore",
    65: "Malchor's Leap",
    73: "Bloodtide Coast",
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
    1550: "Lowland Shore",
    1575: "Mistburned Barrens",
}

TEKKIT_FILES = (
    "tw_core_gatheringnodes.xml",
    "tw_exp01_hot01_verdantbrink.xml",
    "tw_lws04e04_jahaibluffs.xml",
)
ASSUMINE_FILES = (
    "Assumine_caijifamu.xml",
    "Assumine_caijikuangshi.xml",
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
                info = NODE_CATEGORIES.get(category) or RICH_VEIN_CATEGORIES.get(category)
                if info is None:
                    continue

                map_id_text = poi.get("MapID", "")
                try:
                    map_id = int(map_id_text)
                except ValueError:
                    continue
                if map_id <= 0:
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
        unique.sort(key=lambda item: (TYPE_ORDER.get(item["type"], 99), item["sourceOrder"], item["id"]))
        for order, node in enumerate(unique, start=1):
            node["order"] = order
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
                "categories": sorted({node["sourceType"].rsplit(".", 1)[-1] for node in nodes}),
                "note": "Candidate spawn points, not live node detection. Verify landing points in game.",
            },
            "nodes": nodes,
        }
        path = maps_dir / f"{map_id}.json"
        path.write_text(json.dumps(document, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

    archives = sorted({archive for map_sources in sources_by_map.values() for archive, _ in map_sources})
    files = sorted({entry for map_sources in sources_by_map.values() for _, entry in map_sources})
    readme = out_root / "README.txt"
    readme.write_text(
        "KX Trainer resource node data\n"
        "=============================\n\n"
        "Sources:\n"
        + "".join(f"- {archive}\n" for archive in archives)
        + "\nFiles:\n"
        + "".join(f"- {entry}\n" for entry in files)
        + "\nCategories: flax and rich ore from the Tekkit pack; Janthir Wilds\n"
          "gathering routes from the Assumine pack.\n\n"
          "Coordinates: TacO/Mumble metres (Y up). Each axis is multiplied by 1.23 to\n"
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