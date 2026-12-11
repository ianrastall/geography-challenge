"""Build Kenya's shared county layer from the 47-county geoBoundaries gbOpen GeoJSON."""

import argparse
from pathlib import Path

from shapely import coverage_is_valid, coverage_simplify, coverage_union_all, set_precision
from shapely.geometry import shape

from map_topology import ROOT, pack_layers, read_json, require, validate_shape, write_topology


MAP_DATA = ROOT / "map_data"
LAYER = "regions-ken"
# The rest of the source names already agree with Kenya's First Schedule.
COUNTY_NAMES = {
    "KE-05": "Elgeyo/Marakwet",
    "KE-30": "Nairobi City",
    "KE-39": "Taita/Taveta",
    "KE-41": "Tharaka-Nithi",
}


def build(source):
    require(source["type"] == "FeatureCollection", "Expected a GeoJSON FeatureCollection")
    entries = []
    for feature in source["features"]:
        row = feature["properties"]
        code = row["shapeISO"]
        name = COUNTY_NAMES.get(code, row["shapeName"])
        require(row["shapeGroup"] == "KEN" and row["shapeType"] == "ADM1", f"{name}: expected Kenya ADM1")
        outline = shape(feature["geometry"])
        validate_shape(outline, name)
        entries.append(({
            "name": name, "country": "Kenya", "country_code": "KEN", "continent": "Africa",
            "division_code": code, "division_type": "County",
        }, set_precision(outline, 0.00001)))

    codes = {props["division_code"] for props, _ in entries}
    require(len(entries) == 47 and codes == {f"KE-{i:02}" for i in range(1, 48)}, "Expected all 47 Kenyan counties")
    counties = [outline for _, outline in entries]
    require(coverage_is_valid(counties), "Kenya county polygons do not align")
    footprint = coverage_union_all(counties)
    # Simplify shared county borders together and preserve the coast, islands, and national edge.
    simplified = coverage_simplify(counties, 0.01, simplify_boundary=False)
    mapped = sorted(((props, outline) for (props, _), outline in zip(entries, simplified)),
                    key=lambda entry: entry[0]["name"].casefold())
    return pack_layers({LAYER: mapped}, {LAYER: footprint})


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="geoBoundaries KEN ADM1 GeoJSON")
    parser.add_argument("--output", type=Path, default=MAP_DATA / "divisions" / "ken.topo.json")
    args = parser.parse_args()
    write_topology(args.output, build(read_json(args.source)))
