"""Pack shared map arcs and offline study cards for the native GUI."""

import argparse
import json
from pathlib import Path
import re
import struct
import unicodedata


ROOT = Path(__file__).resolve().parents[1]
MAP_DATA = ROOT / "map_data"
PROFILE_ALIASES = {
    "BHS": "Bahamas, The", "COD": "Congo, Democratic Republic of the",
    "COG": "Congo, Republic of the", "FSM": "Micronesia, Federated States of",
    "GMB": "Gambia, The", "TUR": "Turkey", "CIV": "Côte d'Ivoire",
    "SWZ": "Eswatini", "CZE": "Czechia", "MKD": "North Macedonia",
    "PSE": "Palestine", "PSX": "Palestine", "VAT": "Vatican City",
    "CPV": "Cabo Verde", "SSD": "South Sudan", "SDS": "South Sudan",
    "USA": "United States", "GBR": "United Kingdom", "TLS": "Timor-Leste",
    "STP": "São Tomé and Príncipe", "TWN": "Taiwan",
    "BFA": "Burkina Faso", "BRN": "Brunei", "KOS": "Kosovo",
    "SRB": "Serbia", "SAH": "Western Sahara", "ESH": "Western Sahara",
    "TON": "Tonga", "TUV": "Tuvalu", "COK": "Cook Islands", "TZA": "Tanzania",
}
MODELED_CONTINENTS = {
    "african": "Africa", "antarctic": "Antarctica", "asian": "Asia",
    "european": "Europe", "north-american": "North America",
    "oceanian": "Oceania", "south-american": "South America",
}


def key(value):
    value = value.split(" (", 1)[0].split(" *(", 1)[0]
    return "".join(ch for ch in unicodedata.normalize("NFKD", value.casefold()) if ch.isalnum())


def plain(value):
    value = re.sub(r"\[([^\]]+)\]\([^)]*\)", r"\1", value)
    return value.replace("*", "").replace("\\", "").replace(" | ", " · ").strip()


def factbooks():
    profiles = {}
    for slug, continent in MODELED_CONTINENTS.items():
        file = ROOT / f"{slug}-continent-world-factbook.md"
        sections = re.split(r"^### (.+)$", file.read_text(encoding="utf-8-sig"), flags=re.MULTILINE)
        for heading, body in zip(sections[1::2], sections[2::2]):
            body = re.split(r"^#{1,2} |^---\s*$", body, maxsplit=1, flags=re.MULTILINE)[0].strip()
            fields = []
            for line in body.splitlines():
                match = re.match(r"^[*-] \*\*(.+?):\*\*\s*(.+)$", line.strip())
                if match:
                    fields.append((plain(match[1]), plain(match[2])))
                elif len(line.strip()) > 2:
                    fields.append(("", plain(line)))
            entry = (continent, fields)
            if continent == "Antarctica" and key(heading) != "antarctica":
                profiles["antarctica"][0][1].append((plain(heading), "\n".join(
                    (f"{label}: " if label else "") + value for label, value in fields
                )))
            else:
                profiles.setdefault(key(heading), []).append(entry)
    return profiles


def read_map_json(name):
    return json.loads((MAP_DATA / name).read_text(encoding="utf-8"))


def render_fields(fields):
    return "\n\n".join(f"{label}\n{value}" if label else value for label, value in fields)


def profile_entry(props, profiles):
    name = props["name"]
    code = props.get("code", "")
    continent = props.get("continent", "")
    options = profiles.get(key(PROFILE_ALIASES.get(code, name)), [])
    if not options:
        options = profiles.get(key(name), [])
    if options:
        return next((entry for entry in options if entry[0] == continent), options[0])
    return continent, []


def country_card(props, profiles, archive):
    reference_continent, fields = profile_entry(props, profiles)
    name, continent = props["name"], props["continent"]
    has_markdown = bool(fields)
    if has_markdown and continent == "Seven seas (open ocean)":
        continent = reference_continent
    if not has_markdown and props.get("code") in archive:
        fields = [
            *archive[props["code"]]["fields"].items(),
            ("Source", "CIA World Factbook archive"),
        ]
    capital = props.get("capital")
    if not capital and has_markdown:
        reported = next((value for label, value in fields if label == "Capital"), "")
        if reported and not reported.lower().startswith("no official") and reported.lower() != "none":
            capital = reported.split(" (", 1)[0]
    study = bool(fields)
    if not study:
        fields = [
            ("Location", continent),
            ("Map classification", props.get("status", "Map feature")),
        ]
        population = props.get("population", -1)
        if population >= 1:
            fields.append(("Mapped population estimate", f"{population:,.0f}"))
        if props.get("capital"):
            fields.append(("Administrative centre", props["capital"]))
    background = next((value for label, value in fields if label == "Background"), "")
    remainder = [(label, value) for label, value in fields if label != "Background"]
    return {
        **props,
        "continent": continent,
        "capital": capital,
        "study": study,
        "quiz": has_markdown and name != "Antarctica",
        "summary": background,
        "description": render_fields(remainder),
    }


def region_card(props, profiles, blurbs):
    country, name = props["country"], props["name"]
    continent = props.get("continent", "Europe")
    info = [("Country", country)]
    if props.get("division_type"):
        info.append(("Division type", props["division_type"]))
    if props.get("capital"):
        info.append(("Administrative centre", props["capital"]))
    if props.get("capital_host"):
        info.append(("Centre location", props["capital_host"] + " (separate division)"))
    local_blurb = blurbs.get(props.get("division_code", "")) or blurbs.get(f"{country} / {name}")
    local_blurb = local_blurb or props.get("description", "")
    if not props.get("division_code"):
        _, fields = profile_entry({"name": country, "continent": continent}, profiles)
        for field, heading in [("Administrative Divisions", f"Administrative divisions of {country}"),
                               ("Background", f"{country} background")]:
            value = next((value for label, value in fields if label == field), "")
            if value:
                info.append((heading, value))
    return {
        **props,
        "continent": continent, "study": bool(local_blurb), "quiz": True,
        "summary": local_blurb or (f"{name} is part of {country}." if not props.get("division_code") else ""),
        "description": render_fields(info),
    }


class AtlasWriter:
    def __init__(self, output):
        self.output = output

    def number(self, value, kind="I"):
        self.output.write(struct.pack("<" + kind, value))

    def coords(self, coordinates):
        self.output.write(struct.pack("<ff", *coordinates))

    def text(self, value):
        encoded = (value or "").encode("utf-8")
        self.number(len(encoded))
        self.output.write(encoded)

    def layer(self, name, topology, features, profiles, blurbs, archive):
        self.text(name)
        regional = name.startswith("regions-")
        self.number(regional, "B")
        index = {}
        polygons_by_place = []
        for feature in features:
            polygons = [feature["arcs"]] if feature["type"] == "Polygon" else feature["arcs"]
            polygons_by_place.append(polygons)
            for polygon in polygons:
                for ring in polygon:
                    for arc in ring:
                        index.setdefault(arc if arc >= 0 else ~arc, len(index))
        self.number(len(index))
        for arc in index:
            coordinates = topology["arcs"][arc]
            self.number(len(coordinates))
            for point in coordinates:
                self.coords(point)
        self.number(len(features))
        for feature, polygons in zip(features, polygons_by_place):
            props = feature["properties"]
            info = region_card(props, profiles, blurbs) if regional else country_card(props, profiles, archive)
            for field in ("name", "continent", "country", "capital", "flag", "summary", "description"):
                self.text(info.get(field))
            self.number(info["study"], "B")
            self.number(info["quiz"], "B")
            self.coords(info.get("capital_coordinates") or (999, 999))
            self.number(len(polygons))
            for polygon in polygons:
                self.number(len(polygon))
                for ring in polygon:
                    self.number(len(ring))
                    for arc in ring:
                        self.number(index[arc] if arc >= 0 else ~index[~arc], "i")
        return len(features)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    profiles = factbooks()
    archive = read_map_json("factbook-cards.json")["profiles"]
    world = read_map_json("world.topo.json")
    europe = read_map_json("europe.topo.json")
    layers = [("countries", world)] + [(name, europe) for name in europe["objects"] if name.startswith("regions-")]
    for path in sorted((MAP_DATA / "divisions").glob("*.topo.json")):
        layer = "regions-" + path.name.removesuffix(".topo.json")
        layers.append((layer, read_map_json(path)))
    countries = {item["properties"]["name"] for item in world["objects"]["countries"]["geometries"]}
    capitals = read_map_json("division-capitals.json")
    parents = set()
    for name, topology in layers[1:]:
        divisions = topology["objects"][name]["geometries"]
        group = {item["properties"]["country"] for item in divisions}
        if len(group) != 1 or not group <= countries or group & parents:
            raise ValueError(f"{name}: expected a unique division layer for one world-map country, got {group}")
        parents.update(group)
        division_names = {item["properties"]["division_code"]: item["properties"]["name"]
                          for item in divisions if "division_code" in item["properties"]}
        for division in divisions:
            props = division["properties"]
            centre = capitals.pop(props.get("division_code"), None)
            if centre is not None:
                props.update(capital=centre["name"], capital_coordinates=centre["coordinates"])
                if "seat_division" in centre:
                    props["capital_host"] = division_names[centre["seat_division"]]
    if capitals:
        raise ValueError(f"Unknown division capital codes: {', '.join(sorted(capitals))}")
    blurb_path = MAP_DATA / "division-blurbs.json"
    blurbs = json.loads(blurb_path.read_text(encoding="utf-8-sig")) if blurb_path.is_file() else {}
    if not isinstance(blurbs, dict) or not all(isinstance(blurb, str) for blurb in blurbs.values()):
        raise ValueError(f"{blurb_path}: expected a JSON object mapping division identifiers to blurb text")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    temp = args.output.with_suffix(".tmp")
    with temp.open("wb") as output:
        output.write(b"GCA1")
        writer = AtlasWriter(output)
        writer.number(len(layers))
        total = sum(writer.layer(name, topology, topology["objects"][name]["geometries"], profiles, blurbs, archive)
                    for name, topology in layers)
    temp.replace(args.output)
    print(f"Packed {total} map features from {len(layers)} layers")


if __name__ == "__main__":
    main()
