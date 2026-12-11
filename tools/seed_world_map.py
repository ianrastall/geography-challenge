"""Prepare the starter world topology from Natural Earth country and place archives."""

import argparse
from collections import defaultdict
from pathlib import Path

import shapefile
from shapely import coverage_clean, coverage_is_valid, coverage_simplify, make_valid, set_precision, union_all
from shapely.geometry import Point, box, shape

from map_topology import ROOT, pack_layers, read_json, validate, write_topology


DISPLAY_NAMES = {
    "BHS": "Bahamas", "COD": "Democratic Republic of the Congo", "COG": "Republic of the Congo",
    "CZE": "Czechia", "FSM": "Federated States of Micronesia", "GMB": "Gambia",
    "KOR": "South Korea", "KOS": "Kosovo", "MMR": "Myanmar", "PSX": "Palestine",
    "PRK": "North Korea", "TLS": "Timor-Leste", "TUR": "Türkiye", "VAT": "Vatican City",
}


def polygonal(geometry):
    if geometry.geom_type in {"Polygon", "MultiPolygon"}:
        return geometry
    return union_all([g for g in geometry.geoms if g.geom_type in {"Polygon", "MultiPolygon"}])


def find_capitals(file):
    capitals = defaultdict(list)
    with shapefile.Reader(str(file)) as reader:
        for item in reader.iterShapeRecords():
            record = item.record.as_dict()
            if record["ADM0CAP"] or "capital" in record["FEATURECLA"].lower() and "admin-0" in record["FEATURECLA"].lower():
                capitals[record["ADM0_A3"]].append((
                    record["ADM0CAP"], record["POP_MAX"], record["NAME"],
                    tuple(item.shape.points[0]),
                ))
    return capitals


def build(countries, places):
    capitals = find_capitals(places)
    curated = {
        properties["name"]: (properties, geometry)
        for properties, geometry in validate(read_json(ROOT / "map_data/europe.topo.json"))["countries"][0]
        if properties["name"] in {"Monaco", "Vatican City"}
    }
    prepared = []
    with shapefile.Reader(str(countries)) as reader:
        for feature in reader.iterShapeRecords():
            record = feature.record.as_dict()
            code = record["ADM0_A3"]
            name = DISPLAY_NAMES.get(code, record["ADMIN"])
            flag = {"KOS": "xk", "PSX": "ps"}.get(code, record["ISO_A2_EH"].lower())
            geometry = polygonal(make_valid(shape(feature.shape.__geo_interface__)))
            geometry = set_precision(geometry.intersection(box(-180, -90, 180, 90)), 0.00001)
            if name in curated:
                _, geometry = curated[name]
                geometry = set_precision(geometry, 0.00001)
            if geometry.is_empty:
                raise ValueError(f"{name} has no land after coordinate normalization")
            prepared.append((record, code, name, flag, geometry))

    original = [entry[-1] for entry in prepared]
    print(f"Aligning {len(original)} Natural Earth features", flush=True)
    aligned = coverage_clean(original, merge_strategy="min_area")
    if not coverage_is_valid(aligned):
        raise ValueError("Natural Earth outlines could not be aligned")
    # Simplify the shared network as one coverage, then restore the reviewed microstates.
    print("Simplifying the shared network", flush=True)
    simplified = coverage_simplify(aligned, 0.022)
    for index, (_, _, name, _, geometry) in enumerate(prepared):
        if name in curated:
            simplified[index] = geometry
    simplified = coverage_clean(simplified, merge_strategy="min_area")
    print("Packing the world atlas", flush=True)
    rows = []
    seen = set()
    for (record, code, name, flag, _), geometry in zip(prepared, simplified):
        if name in seen:
            name = record["NAME_LONG"]
        seen.add(name)
        if code in {"ATA", "ATC"} or len(flag) != 2 or not flag.isalpha():
            flag = ""
        place = max(capitals[code], default=None)
        capital, pin = place[2:] if place else (None, None)
        if name in curated:
            data, _ = curated[name]
            capital, pin = data["capital"], data["capital_coordinates"]
        # Keep the gazetteer coordinate true. An offshore pin is omitted at this map scale.
        if pin is not None and not geometry.covers(Point(pin)):
            pin = None
        properties = {
            "name": name, "code": code, "continent": record["CONTINENT"],
            "capital": capital, "capital_coordinates": pin, "flag": flag,
            "status": record["TYPE"], "population": record["POP_EST"],
            "quiz": False,  # Study-card coverage determines the playable quiz roster.
        }
        rows.append((properties, geometry))
    rows.sort(key=lambda entry: entry[0]["name"])
    return pack_layers({"countries": rows})


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("countries", type=Path, help="Natural Earth Admin 0 Countries ZIP")
    parser.add_argument("places", type=Path, help="Natural Earth Populated Places ZIP")
    parser.add_argument("--output", type=Path, default=ROOT / "map_data/world.topo.json")
    args = parser.parse_args()
    write_topology(args.output, build(args.countries, args.places))
