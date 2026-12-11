"""Create, validate, and export the game's shared-border map data."""

import argparse
from collections import Counter, defaultdict
import json
from math import isfinite
from pathlib import Path
import sys

from shapely import coverage_clean, coverage_is_valid, coverage_union_all, union_all
from shapely.errors import ShapelyError
from shapely.geometry import MultiPolygon, Point, Polygon, mapping, shape
from shapely.geometry.polygon import orient
from shapely.validation import explain_validity


ROOT = Path(__file__).resolve().parents[1]
DEFAULT_MAP = ROOT / "map_data" / "europe.topo.json"
MASK_PREFIX = "coverage-"


def require(condition, message):
    if not condition:
        raise ValueError(message)


def polygon_parts(geometry):
    if geometry.geom_type == "Polygon":
        return [geometry]
    require(geometry.geom_type == "MultiPolygon", f"Expected polygons, got {geometry.geom_type}")
    return list(geometry.geoms)


def validate_shape(geometry, label):
    require(
        geometry.geom_type in {"Polygon", "MultiPolygon"} and not geometry.is_empty,
        f"{label}: expected nonempty polygons",
    )
    require(geometry.is_valid, f"{label}: {explain_validity(geometry)}")


def pack_layers(layers, masks=None):
    """Encode polygon rings using one arc per distinct undirected segment."""
    arcs = []
    edge_ids = {}

    def encode_ring(ring):
        refs = []
        points = list(ring.coords)
        for start, end in zip(points, points[1:]):
            edge = (start, end) if start < end else (end, start)
            if edge not in edge_ids:
                edge_ids[edge] = len(arcs)
                arcs.append(edge)
            ref = edge_ids[edge]
            refs.append(ref if start < end else ~ref)
        return refs

    def encode(geometry):
        polygons = []
        for polygon in polygon_parts(geometry):
            polygon = orient(polygon, sign=1)
            polygons.append([encode_ring(polygon.exterior), *map(encode_ring, polygon.interiors)])
        if len(polygons) == 1:
            return {"type": "Polygon", "arcs": polygons[0]}
        return {"type": "MultiPolygon", "arcs": polygons}

    objects = {}
    for layer, entries in layers.items():
        require(layer and not layer.startswith(MASK_PREFIX), f"Invalid layer name: {layer}")
        features = []
        for properties, geometry in entries:
            name = properties["name"]
            validate_shape(geometry, f"{layer}/{name}")
            features.append({"id": name, "properties": properties, **encode(geometry)})
        objects[layer] = {"type": "GeometryCollection", "geometries": features}
        geometries = [geom for _, geom in entries]
        require(geometries and coverage_is_valid(geometries), f"{layer}: input polygons do not form an aligned coverage")
        footprint = coverage_union_all(geometries)
        if masks is not None:
            approved = masks[layer]
            validate_shape(approved, f"{layer} coverage mask")
            require(footprint.equals(approved), f"{layer}: polygons leave the approved coverage")
        objects[MASK_PREFIX + layer] = encode(footprint)
    topology = {"type": "Topology", "objects": objects, "arcs": arcs}
    validate(topology)
    return topology


def decode(geometry, arcs, label):
    shape_type = geometry["type"]
    require(shape_type in {"Polygon", "MultiPolygon"}, f"{label}: unsupported geometry {shape_type}")
    polygons = [geometry["arcs"]] if shape_type == "Polygon" else geometry["arcs"]
    usage = Counter()
    result = []
    for polygon in polygons:
        rings = []
        for ring in polygon:
            coordinates = []
            for ref in ring:
                require(type(ref) is int, f"{label}: non-integer arc reference")
                index = ref if ref >= 0 else ~ref
                require(index < len(arcs), f"{label}: arc {index} does not exist")
                points = arcs[index] if ref >= 0 else arcs[index][::-1]
                if coordinates:
                    require(coordinates[-1] == points[0], f"{label}: disconnected arc {index}")
                    coordinates.extend(points[1:])
                else:
                    coordinates.extend(points)
                usage[ref] += 1
            require(len(coordinates) >= 4 and coordinates[0] == coordinates[-1], f"{label}: ring is not closed")
            rings.append(coordinates)
        require(rings, f"{label}: missing exterior ring")
        result.append(Polygon(rings[0], rings[1:]))
    decoded = result[0] if shape_type == "Polygon" and result else MultiPolygon(result)
    validate_shape(decoded, label)
    return decoded, usage


def to_positions(arcs):
    positions = []
    segments = set()
    for index, arc in enumerate(arcs):
        require(len(arc) >= 2, f"Arc {index} has fewer than two points")
        points = []
        for point in arc:
            require(
                len(point) == 2 and all(type(axis) in {int, float} and isfinite(axis) for axis in point),
                f"Arc {index} has an invalid coordinate",
            )
            lon, lat = point
            require(-180 <= lon <= 180 and -90 <= lat <= 90, f"Arc {index} coordinate outside WGS84 range")
            points.append((lon, lat))
        for first, second in zip(points, points[1:]):
            require(first != second, f"Arc {index} contains a zero-length segment")
            segment = tuple(sorted((first, second)))
            require(segment not in segments, f"Arc {index} duplicates an existing segment")
            segments.add(segment)
        positions.append(points)
    return positions


def validate_layer(layer, collection, mask, arcs):
    require(collection["type"] == "GeometryCollection", f"{layer}: expected a GeometryCollection")
    coverage, mask_refs = decode(mask, arcs, f"{layer} coverage mask")
    entries = []
    names = set()
    refs = Counter()
    owners = defaultdict(list)
    for feature in collection["geometries"]:
        name = feature["id"]
        label = f"{layer}/{name}"
        require(isinstance(name, str) and name and name not in names, f"{label}: invalid or duplicate feature ID")
        names.add(name)
        properties = feature["properties"]
        require(properties["name"] == name, f"{label}: feature name does not match ID")
        geometry, usage = decode(feature, arcs, label)
        pin = properties.get("capital_coordinates")
        if pin is not None:
            require(geometry.covers(Point(pin)), f"{label}: capital pin is outside its territory")
        refs.update(usage)
        for ref in usage:
            owners[ref if ref >= 0 else ~ref].append(name)
        entries.append((properties, geometry))

    require(entries, f"{layer}: no features")
    unique_arcs = {ref if ref >= 0 else ~ref for ref in refs.keys() | mask_refs.keys()}
    for ref in sorted(unique_arcs):
        boundary = mask_refs[ref] + mask_refs[~ref]
        if boundary:
            require(
                boundary == 1 and refs[ref] == mask_refs[ref] and refs[~ref] == mask_refs[~ref],
                f"{layer}: coverage boundary arc {ref} must occur once",
            )
        else:
            require(
                refs[ref] == refs[~ref] == 1 and len(set(owners[ref])) == 2,
                f"{layer}: internal arc {ref} must be shared in opposite directions",
            )

    geometries = [geometry for _, geometry in entries]
    require(coverage_is_valid(geometries), f"{layer}: overlapping polygons or mismatched shared edges")
    require(coverage_union_all(geometries).equals(coverage), f"{layer}: polygons leave the approved coverage")
    return entries, dict(owners)


def validate(topology):
    require(topology["type"] == "Topology" and "transform" not in topology, "Expected unquantized TopoJSON")
    arcs = to_positions(topology["arcs"])
    objects = topology["objects"]
    names = [name for name in objects if not name.startswith(MASK_PREFIX)]
    require(names, "Map has no layers")
    require(set(objects) == set(names) | {MASK_PREFIX + name for name in names}, "Missing or extra coverage masks")
    return {
        name: validate_layer(name, objects[name], objects[MASK_PREFIX + name], arcs)
        for name in names
    }


def lua_rows(path):
    data = path.read_text(encoding="utf-8").split("return [==[", 1)[1].rsplit("]==]", 1)[0]
    return [line for line in data.splitlines() if line and not line.startswith("#")]


def legacy_polygons(text):
    return union_all([
        Polygon([tuple(map(float, pair.split(","))) for pair in outline.split()])
        for outline in text.split(";")
    ])


def import_lua(root):
    layers = defaultdict(list)
    for row in lua_rows(root / "EuropeMapData.lua"):
        name, capital, pin, flags, outline = row.split("|")
        properties = {
            "name": name, "capital": capital or None,
            "capital_coordinates": list(map(float, pin.split(","))) if pin else None,
            "quiz": "quiz" in flags.split(), "tiny": "tiny" in flags.split(),
        }
        layers["countries"].append((properties, legacy_polygons(outline)))

    regional_capitals = {}
    for row in lua_rows(root / "RegionalCapitalsData.lua"):
        country, assignments = row.split(": ", 1)
        regional_capitals[country] = dict(item.split("=", 1) for item in assignments.split("; "))

    for path in sorted(root.glob("RegionsData*.lua")):
        for row in lua_rows(path):
            country, name, outline = row.split("|")
            layer = "regions-" + country.lower()
            properties = {"name": name, "country": country, "capital": regional_capitals[country].get(name)}
            layers[layer].append((properties, legacy_polygons(outline)))

    # The legacy Jura and Solothurn outlines already trace Schelten's perimeter.
    swiss = layers["regions-switzerland"]
    switzerland = union_all([geometry for _, geometry in swiss])
    schelten = Point(7.55171, 47.33428)
    missing = [
        Polygon(ring) for polygon in polygon_parts(switzerland)
        for ring in polygon.interiors if Polygon(ring).covers(schelten)
    ]
    require(len(missing) == 1, "Expected one Schelten opening in the legacy Swiss outlines")
    for index, (properties, geometry) in enumerate(swiss):
        if properties["name"] == "Bern":
            swiss[index] = (properties, geometry.union(missing[0]))
            break

    # Prefer the smaller territory where legacy fills overlap, preserving enclaves.
    # Leave open water and exclusions intact, including the Elbe and San Marino.
    for layer, entries in layers.items():
        for properties, geometry in entries:
            validate_shape(geometry, f"{layer}/{properties['name']}")
        cleaned = coverage_clean([geom for _, geom in entries], merge_strategy="min_area")
        layers[layer] = [(properties, geometry) for (properties, _), geometry in zip(entries, cleaned)]
    return pack_layers(layers)


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def write_topology(path, topology):
    # Keep arcs and features on separate lines so changes are visible in a Git diff.
    def compact(obj):
        return json.dumps(obj, ensure_ascii=False, separators=(",", ":"))

    sections = []
    for name, geometry in topology["objects"].items():
        key = compact(name)
        if geometry["type"] == "GeometryCollection":
            rows = ",\n".join("      " + compact(item) for item in geometry["geometries"])
            sections.append(f'    {key}: {{"type":"GeometryCollection","geometries":[\n{rows}\n    ]}}')
        else:
            sections.append(f"    {key}: " + compact(geometry))
    objects = ",\n".join(sections)
    arcs = ",\n".join("    " + compact(arc) for arc in topology["arcs"])
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(f'{{\n  "type": "Topology",\n  "objects": {{\n{objects}\n  }},\n  "arcs": [\n{arcs}\n  ]\n}}\n', encoding="utf-8")


def geojson_features(entries):
    return {
        "type": "FeatureCollection",
        "features": [
            {"type": "Feature", "id": properties["name"], "properties": properties, "geometry": mapping(geometry)}
            for properties, geometry in entries
        ],
    }


def geojson_borders(arcs, owners):
    return {
        "type": "FeatureCollection",
        "features": [
            {
                "type": "Feature", "id": index,
                "properties": {"territories": territories},
                "geometry": {"type": "LineString", "coordinates": arcs[index]},
            }
            for index, territories in sorted(owners.items())
        ],
    }


def check_maps(path, capital_file=None):
    paths = sorted(path.glob("*.topo.json")) if path.is_dir() else [path]
    require(paths, f"{path}: no TopoJSON files")
    remaining = read_json(capital_file) if capital_file else {}
    totals = Counter()
    for file in paths:
        try:
            layers = validate(read_json(file))
            for name, (entries, owners) in layers.items():
                division_shapes = {props["division_code"]: geometry for props, geometry in entries if "division_code" in props}
                for props, geometry in entries:
                    code = props.get("division_code")
                    if code in remaining:
                        record = remaining.pop(code)
                        coords = record["coordinates"]
                        label = f"{name}/{props['name']}"
                        require(record["name"].strip() and record["source"].strip() and len(coords) == 2,
                                f"{label}: invalid administrative centre")
                        point = Point(coords)
                        if "seat_division" in record:
                            host = division_shapes.get(record["seat_division"])
                            require(host is not None and host.covers(point) and not geometry.covers(point),
                                    f"{label}: administrative centre must be in its declared host division")
                        else:
                            require(geometry.covers(point), f"{label}: misplaced administrative centre")
                        totals["capitals"] += 1
                segments = sum(len(territories) == 2 for territories in owners.values())
                totals.update(layers=1, features=len(entries), segments=segments)
                if len(paths) == 1:
                    print(f"{name}: {len(entries)} features, {segments} shared border segments")
        except (ValueError, OSError, KeyError, TypeError, ShapelyError) as error:
            raise ValueError(f"{file}: {error}") from error
    require(not remaining, f"Unknown division capital codes: {', '.join(sorted(remaining))}")
    if len(paths) > 1:
        print(f"{path}: {totals['layers']} layers, {totals['features']} features, "
              f"{totals['segments']} shared border segments")
    if capital_file:
        print(f"{totals['capitals']} administrative centres verified against the division polygons")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--map", type=Path, default=DEFAULT_MAP, help="TopoJSON file or directory to check")
    commands = parser.add_subparsers(dest="command", required=True)
    check = commands.add_parser("check", help="Validate all map layers against their coverage masks")
    check.add_argument("--capitals", type=Path, help="Also validate division capital names, sources, and pins")
    legacy = commands.add_parser("import-lua", help="Convert the original Europe Lua data")
    legacy.add_argument("--source", type=Path, default=ROOT)
    pack = commands.add_parser("pack", help="Encode an already aligned GeoJSON layer with an approved coverage mask")
    pack.add_argument("layer")
    pack.add_argument("features", type=Path)
    pack.add_argument("coverage", type=Path, help="GeoJSON Polygon or MultiPolygon of intended coverage")
    geojson = commands.add_parser("geojson", help="Export one validated layer as GeoJSON")
    geojson.add_argument("layer")
    borders = commands.add_parser("borders", help="Export the layer's outlines, drawing each border arc once")
    borders.add_argument("layer")
    args = parser.parse_args()

    try:
        if args.command == "import-lua":
            write_topology(args.map, import_lua(args.source))
        elif args.command == "pack":
            collection = read_json(args.features)
            require(collection["type"] == "FeatureCollection", "Expected a GeoJSON FeatureCollection")
            entries = [(f["properties"], shape(f["geometry"])) for f in collection["features"]]
            coverage = shape(read_json(args.coverage))
            write_topology(args.map, pack_layers({args.layer: entries}, {args.layer: coverage}))
        elif args.command == "check":
            check_maps(args.map, args.capitals)
        else:
            topology = read_json(args.map)
            layers = validate(topology)
            require(args.layer in layers, f"Unknown map layer: {args.layer}")
            entries, owners = layers[args.layer]
            data = geojson_borders(topology["arcs"], owners) if args.command == "borders" else geojson_features(entries)
            print(json.dumps(data, ensure_ascii=True))
    except (ValueError, OSError, KeyError, TypeError, ShapelyError) as error:
        parser.exit(1, f"Map error: {error}\n")


if __name__ == "__main__":
    main()
