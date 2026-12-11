"""Build shared administrative division layers from Natural Earth archives."""

import argparse
from collections import Counter, defaultdict
from math import sqrt
from pathlib import Path
from statistics import median

import shapefile
from shapely import coverage_clean, coverage_is_valid, coverage_simplify, make_valid, set_precision
from shapely.geometry import shape

from map_topology import ROOT, pack_layers, read_json, require, write_topology
from seed_world_map import polygonal


MAP_DATA = ROOT / "map_data"
REPLACED_COUNTRIES = {"KEN"}  # Imported from geoBoundaries by seed_kenya_counties.py.


def division_name(row):
    if row["iso_3166_2"] == "US-DC":
        return "District of Columbia"
    if row["adm1_code"] == "MEX-2727":
        return "Ciudad de México"
    return row["name"].strip()


def read_divisions(archive, countries, curated):
    divisions = defaultdict(list)
    with shapefile.Reader(str(archive)) as reader:
        for item in reader.iterShapeRecords():
            row = item.record.as_dict()
            code = row["adm0_a3"]
            require(code in countries, f"{code}: no matching world map feature")
            if code in REPLACED_COUNTRIES:
                continue
            # +00? and +99? refer to whole-country or unassigned geometry.
            if countries[code]["name"] in curated or "+" in row["adm1_code"] or not row["name"].strip():
                continue
            divisions[code].append((row, item.shape))
    return {code: rows for code, rows in divisions.items() if len(rows) > 1}


def aligned_geometry(rows):
    source = [
        set_precision(polygonal(make_valid(shape(outline.__geo_interface__))), 0.00001)
        for _, outline in rows
    ]
    aligned = source if coverage_is_valid(source) else coverage_clean(source, merge_strategy="min_area")
    require(all(not geom.is_empty for geom in aligned) and coverage_is_valid(aligned),
            "source polygons could not be aligned")
    tolerance = min(0.03, max(0.001, sqrt(median(geom.area for geom in aligned)) / 35))
    simplified = coverage_simplify(aligned, tolerance)
    if all(not geom.is_empty for geom in simplified) and coverage_is_valid(simplified):
        return simplified
    return aligned


def build_layer(country, rows):
    names = Counter(division_name(row) for row, _ in rows)
    labels = [
        f"{division_name(row)} ({row['type_en'] or row['adm1_code']})"
        if names[division_name(row)] > 1 else division_name(row)
        for row, _ in rows
    ]
    label_counts = Counter(labels)
    entries = []
    for (row, _), label, geometry in zip(rows, labels, aligned_geometry(rows)):
        if label_counts[label] > 1:
            label = f"{label} [{row['adm1_code']}]"
        props = {
            "name": label, "country": country["name"], "country_code": country["code"],
            "continent": country["continent"], "division_code": row["adm1_code"],
            "division_type": "Federal entity" if row["adm1_code"] == "MEX-2727" else row["type_en"],
        }
        entries.append((props, geometry))
    return sorted(entries, key=lambda item: item[0]["name"].casefold())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("divisions", type=Path, help="Natural Earth Admin 1 States and Provinces ZIP")
    parser.add_argument("--output", type=Path, default=MAP_DATA / "divisions")
    args = parser.parse_args()
    world = read_json(MAP_DATA / "world.topo.json")["objects"]["countries"]["geometries"]
    countries = {item["properties"]["code"]: item["properties"] for item in world}
    europe = read_json(MAP_DATA / "europe.topo.json")["objects"]
    curated = {
        item["properties"]["country"]
        for layer, obj in europe.items() if layer.startswith("regions-") for item in obj["geometries"]
    }
    divisions = read_divisions(args.divisions, countries, curated)
    total = 0
    failures = []
    for code, rows in sorted(divisions.items()):
        try:
            entries = build_layer(countries[code], rows)
            layer = f"regions-{code.lower()}"
            write_topology(args.output / f"{code.lower()}.topo.json", pack_layers({layer: entries}))
            total += len(entries)
        except ValueError as error:
            failures.append(f"{code}: {error}")
    print(f"Saved {total} divisions across {len(divisions) - len(failures)} countries and territories.")
    if failures:
        parser.exit(1, "\n".join(failures) + "\n")


if __name__ == "__main__":
    main()
