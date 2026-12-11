"""Write one Markdown study card per map country and per administrative division.

Country cards come from the CIA World Factbook snapshot in factbook.json (CC0).
Division cards add identifiers, local names and positions from the
countries-states-cities database (ODbL), plus the game's own capitals and blurbs.
Flags link to the 320-pixel PNGs already in assets/flags; the downloaded data has
no flag images of its own.

Usage:
    python tools/build_learn_cards.py [--factbook DIR] [--csc DIR] [--cia-archive DIR] [--out DIR]
"""

import argparse
import csv
import difflib
import html
import json
import re
import unicodedata
from collections import Counter, defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MAP_DATA = ROOT / "map_data"
FLAGS = ROOT / "assets" / "flags"
DOWNLOADS = ROOT / "source_data"  # Downloaded datasets; ignored by git.

FACTBOOK_REPO = "https://github.com/factbook/factbook.json"
CSC_REPO = "https://github.com/dr5hn/countries-states-cities-database"

# Map codes that are not ISO alpha-3 codes. Anything else not listed here gets a
# Factbook profile only through an exact name match, never through a borrowed flag.
CODE_TO_FIPS = {
    "KOS": "kv",  # Kosovo
    "GBR": "uk",  # The code table also lists Guernsey (gk) under GB
    "ATC": "at",  # Ashmore and Cartier Islands
    "CLP": "ip",  # Clipperton Island
    "CSI": "cr",  # Coral Sea Islands
    "PGA": "pg",  # Spratly Islands
    "SDS": "od",  # South Sudan
    "SAH": "wi",  # Western Sahara
    "KAB": None,  # Baykonur Cosmodrome flies Kazakhstan's flag but has no entry
    "BRI": None,  # Brazilian Island
    "IOA": None,  # Indian Ocean Territories: Christmas Island and Cocos are separate entries
    "WSB": "ax",  # Akrotiri
    "ESB": "dx",  # Dhekelia
    "PSX": "we",  # Palestine (West Bank); Gaza is "gz"
    "CYN": None,  # Northern Cyprus has no separate entry
    "SOL": None,  # Somaliland has no separate entry
    "KAS": None,  # Siachen Glacier
}

# Words dropped when matching division names across sources.
TYPE_WORDS = {
    "province", "provincia", "region", "state", "county", "district", "department",
    "departamento", "governorate", "prefecture", "oblast", "krai", "republic", "of",
    "the", "municipality", "parish", "canton", "voivodeship", "city", "autonomous",
    "special", "administrative", "territory", "capital", "federal", "estado", "do",
    "de", "del", "la", "le", "and", "zupanija", "okrug", "kray", "raion", "rayon",
    "wilaya", "provinsi", "prefektura", "oblasti", "governorate", "muhafazat",
}


# --------------------------------------------------------------------------- text

def clean(text, inline=True):
    """Factbook HTML fragment -> Markdown text."""
    if text is None:
        return ""
    text = text.replace("*", "\\*")  # Factbook footnote markers ("Kyiv**"), not emphasis.
    # Keep spaces outside the markers: "<em>vindo </em>(white)" -> "*vindo* (white)".
    text = re.sub(r"(?is)<(strong|b)>(\s*)(.*?)(\s*)</\1>", r"\2**\3**\4 ", text)
    text = re.sub(r"(?is)<(em|i)>(\s*)(.*?)(\s*)</\1>", r"\2*\3*\4", text)
    text = re.sub(r"(?i)(<\s*br\s*/?\s*>\s*)+", "; " if inline else "\n\n", text)
    text = re.sub(r"(?i)</?p[^>]*>", " " if inline else "\n\n", text)
    text = re.sub(r"<[^>]+>", "", text)
    text = html.unescape(text)
    text = re.sub(r"\*\*\s*\*\*", "", text)
    text = re.sub(r"([^*\s\\])\*\*([:;,.])\*", r"\1\2*", text)  # "<em>Guiana</em><em>:</em>"
    text = re.sub(r"\*([^*\s(]+)\*\(", r"*\1* (", text)
    if inline:
        text = re.sub(r"\s+", " ", text).strip()
        return re.sub(r"([;:.,])\s*;\s", r"\1 ", text).strip("; ")
    return "\n\n".join(re.sub(r"[ \t]+", " ", p).strip() for p in text.split("\n\n") if p.strip())


def field(profile, section, name, *subs, inline=True):
    """Text of a Factbook field, or of a sub-field path under it."""
    value = (profile.get(section) or {}).get(name)
    for sub in subs:
        if not isinstance(value, dict):
            return ""
        match = next((v for k, v in value.items() if k.strip().lower() == sub.lower()), None)
        if match is None:  # Multi-year fields: "Real GDP per capita 2024" etc. Latest is first.
            match = next((v for k, v in value.items() if k.lower().startswith(sub.lower())), None)
        value = match
    if isinstance(value, dict) and "text" not in value and not subs:
        value = next((v for k, v in value.items() if k.strip().lower() == name.lower()), value)
    if isinstance(value, dict):
        value = value.get("text")
    return clean(value, inline) if isinstance(value, str) else ""


def latest(profile, section, name):
    return field(profile, section, name, name)


def slug(text):
    text = unicodedata.normalize("NFKD", text).encode("ascii", "ignore").decode()
    return re.sub(r"[^a-z0-9]+", "-", text.lower()).strip("-") or "unnamed"


def norm(text):
    text = unicodedata.normalize("NFKD", text or "").encode("ascii", "ignore").decode().lower()
    words = re.findall(r"[a-z0-9]+", text)
    kept = [w for w in words if w not in TYPE_WORDS]
    return "".join(kept or words)


def yaml_value(value):
    return json.dumps(value, ensure_ascii=False)


def front_matter(meta):
    lines = ["---"]
    for key, value in meta.items():
        if value not in (None, "", []):
            lines.append(f"{key}: {yaml_value(value)}")
    lines.append("---")
    return "\n".join(lines)


def bullets(rows):
    return "\n".join(f"- **{label}:** {value}" for label, value in rows if value)


def section(title, body):
    return f"## {title}\n\n{body}" if body.strip() else ""


def flag_link(flag_code, alt, depth):
    if not flag_code or not (FLAGS / f"{flag_code}.png").is_file():
        return "", ""
    rel = "../" * depth + f"assets/flags/{flag_code}.png"
    return f"![{alt}]({rel})", f"assets/flags/{flag_code}.png"


def write(path, parts):
    path.parent.mkdir(parents=True, exist_ok=True)
    text = "\n\n".join(p for p in parts if p).rstrip() + "\n"
    path.write_text(text, encoding="utf-8", newline="\n")


# ------------------------------------------------------------------------ sources

def read_json(path):
    return json.loads(Path(path).read_text(encoding="utf-8-sig"))


def load_factbook(root):
    profiles = {}
    for path in sorted(root.glob("*/*.json")):
        if path.parent.name == "meta":
            continue
        profiles[path.stem] = (f"{path.parent.name}/{path.name}", read_json(path))
    return profiles


def load_code_tables(cia_root, csc_countries, factbook):
    iso2_to_fips = {}
    with open(cia_root / "data" / "lookup_tables" / "fips_to_iso2.csv", encoding="utf-8-sig") as f:
        for row in csv.DictReader(f):
            fips = row["FIPS"].lower()
            if row["ISOAlpha2"] and fips in factbook:  # Some ISO codes list retired FIPS codes too.
                iso2_to_fips.setdefault(row["ISOAlpha2"].upper(), fips)
    iso3_to_iso2 = {c["iso3"]: c["iso2"] for c in csc_countries}
    with open(cia_root / "data" / "CountryISO_Codes.csv", encoding="utf-8-sig") as f:
        for row in csv.DictReader(f):
            iso3_to_iso2.setdefault(row["ISOAlpha3"], row["ISOAlpha2"])
    return iso2_to_fips, iso3_to_iso2


def map_countries():
    topo = read_json(MAP_DATA / "world.topo.json")
    return [g["properties"] for g in topo["objects"]["countries"]["geometries"]]


def map_divisions(countries_by_name):
    """Every clickable division: (country_code, key, props)."""
    out = []
    europe = read_json(MAP_DATA / "europe.topo.json")
    for name, obj in europe["objects"].items():
        if not name.startswith("regions-"):
            continue
        for g in obj["geometries"]:
            p = dict(g["properties"])
            code = countries_by_name[p["country"]]["code"]
            p.setdefault("country_code", code)
            out.append((code, f"{code}-{slug(p['name'])}", p))
    for path in sorted((MAP_DATA / "divisions").glob("*.json")):
        for name, obj in read_json(path)["objects"].items():
            if name.startswith("coverage-"):
                continue
            for g in obj.get("geometries", []):
                p = g["properties"]
                out.append((p["country_code"], p["division_code"], p))
    return out


# -------------------------------------------------------------------- countries

def country_card(props, fips, source_path, profile, emoji, out_dir):
    name = props["name"]
    flag_md, flag_path = flag_link(props.get("flag"), f"Flag of {name}", 3)
    capital = field(profile, "Government", "Capital", "name") or props.get("capital") or ""
    currency = field(profile, "Economy", "Exchange rates", "Currency")
    currency = re.sub(r"\s*per US dollar.*$", "", currency, flags=re.I)
    long_form = field(profile, "Government", "Country name", "conventional long form")
    local_long = field(profile, "Government", "Country name", "local long form")
    local_short = field(profile, "Government", "Country name", "local short form")
    local = " / ".join(x for x in (local_long, local_short) if x and x.lower() != "none")

    meta = {
        "code": props["code"], "name": name, "kind": "country", "status": props.get("status"),
        "continent": props.get("continent"), "capital": capital, "flag": flag_path,
        "flag_emoji": emoji, "factbook_code": fips,
        "source": f"CIA World Factbook via factbook.json ({source_path})",
    }
    flag_desc = field(profile, "Government", "Flag", inline=False)
    flag_desc = flag_desc.replace("\n\n", "\n\n> ") if flag_desc else ""
    anthem = field(profile, "Government", "National anthem(s)", "title")
    background = field(profile, "Introduction", "Background")

    parts = [
        front_matter(meta),
        f"# {name}",
        flag_md,
        f"> {background}" if background else "",
        section("Quick facts", bullets([
            ("Official name", long_form if long_form.lower() != "none" else ""),
            ("Local name", local),
            ("Capital", capital),
            ("Location", field(profile, "Geography", "Location")),
            ("Area", field(profile, "Geography", "Area", "total")),
            ("Population", field(profile, "People and Society", "Population", "total")
             or field(profile, "People and Society", "Population")),
            ("Languages", field(profile, "People and Society", "Languages")),
            ("Ethnic groups", field(profile, "People and Society", "Ethnic groups")),
            ("Religions", field(profile, "People and Society", "Religions")),
            ("Government type", field(profile, "Government", "Government type")),
            ("Independence", field(profile, "Government", "Independence")),
            ("National holiday", field(profile, "Government", "National holiday")),
            ("Currency", currency),
            ("Real GDP per capita", latest(profile, "Economy", "Real GDP per capita")),
        ])),
        section("Geography", bullets([
            ("Climate", field(profile, "Geography", "Climate")),
            ("Terrain", field(profile, "Geography", "Terrain")),
            ("Highest point", field(profile, "Geography", "Elevation", "highest point")),
            ("Lowest point", field(profile, "Geography", "Elevation", "lowest point")),
            ("Coastline", field(profile, "Geography", "Coastline")),
            ("Land boundaries", field(profile, "Geography", "Land boundaries", "border countries")),
            ("Natural resources", field(profile, "Geography", "Natural resources")),
            ("Natural hazards", field(profile, "Geography", "Natural hazards")),
        ])),
        section("People", bullets([
            ("Nationality", field(profile, "People and Society", "Nationality", "noun")),
            ("Major urban areas", field(profile, "People and Society", "Major urban areas - population")),
            ("Urban population", field(profile, "People and Society", "Urbanization", "urban population")),
            ("Life expectancy", field(profile, "People and Society", "Life expectancy at birth", "total population")),
        ])),
        section("Government", bullets([
            ("Administrative divisions", field(profile, "Government", "Administrative divisions")),
            ("Name origin", field(profile, "Government", "Country name", "etymology")),
            ("Capital name origin", field(profile, "Government", "Capital", "etymology")),
        ])),
        section("Flag and symbols", "\n\n".join(x for x in [
            f"> {flag_desc}" if flag_desc else "",
            bullets([
                ("National symbols", field(profile, "Government", "National symbol(s)")),
                ("National colours", field(profile, "Government", "National color(s)")),
                ("National anthem", anthem),
            ]),
        ] if x)),
        section("Economy", "\n\n".join(x for x in [
            field(profile, "Economy", "Economic overview")[:1].upper()
            + field(profile, "Economy", "Economic overview")[1:],
            bullets([
                ("Industries", field(profile, "Economy", "Industries")),
                ("Agricultural products", field(profile, "Economy", "Agricultural products")),
                ("Export commodities", field(profile, "Economy", "Exports - commodities")),
                ("Export partners", field(profile, "Economy", "Exports - partners")),
            ]),
        ] if x)),
        "---\n\n*Source: The World Factbook, Central Intelligence Agency, via "
        f"[factbook.json]({FACTBOOK_REPO}) (`{source_path}`), public domain / CC0.*",
    ]
    write(out_dir / f"{props['code']}.md", parts)


def basic_country_card(props, emoji, out_dir):
    name = props["name"]
    flag_md, flag_path = flag_link(props.get("flag"), f"Flag of {name}", 3)
    meta = {"code": props["code"], "name": name, "kind": "country", "status": props.get("status"),
            "continent": props.get("continent"), "capital": props.get("capital"),
            "flag": flag_path, "flag_emoji": emoji, "source": "map data only"}
    write(out_dir / f"{props['code']}.md", [
        front_matter(meta), f"# {name}", flag_md,
        bullets([("Status", props.get("status")), ("Continent", props.get("continent")),
                 ("Capital", props.get("capital"))]),
        "*The World Factbook has no separate entry for this place.*",
    ])


# -------------------------------------------------------------------- divisions

def build_state_index(states):
    by_country = defaultdict(lambda: defaultdict(list))
    for s in states:
        names = {s["name"], s.get("native") or ""} | set((s.get("translations") or {}).values())
        for n in names:
            key = norm(n)
            if key:
                by_country[s["country_code"]][key].append(s)
    return by_country


def best(hits):
    # Prefer first-level units, then the most complete record.
    return sorted(hits, key=lambda s: (s.get("level") != "1", s.get("level") is None,
                                       -len(s.get("translations") or {})))[0]


def match_states(index, iso2, divisions):
    """Exact name matches first, then close spellings (Cherkasy/Cherkaska) one-to-one."""
    candidates = index.get(iso2, {})
    found, used = {}, set()
    for key, props in divisions:
        hits = candidates.get(norm(props["name"]), [])
        if hits:
            found[key] = best(hits)
            used.add(found[key]["id"])
    scored = []
    for key, props in divisions:
        if key in found:
            continue
        name = norm(props["name"])
        for cand, states in candidates.items():
            if len(name) < 4 or cand[:3] != name[:3]:
                continue
            ratio = difflib.SequenceMatcher(None, name, cand).ratio()
            if ratio >= 0.8:
                scored.append((ratio, key, best(states)))
    for ratio, key, state in sorted(scored, key=lambda x: -x[0]):
        if key not in found and state["id"] not in used:
            found[key] = state
            used.add(state["id"])
    return found


def coords(lat, lon):
    try:
        lat, lon = float(lat), float(lon)
    except (TypeError, ValueError):
        return ""
    return f"{abs(lat):.2f}°{'N' if lat >= 0 else 'S'}, {abs(lon):.2f}°{'E' if lon >= 0 else 'W'}"


def division_card(country, key, props, state, capital, blurb, fb_divisions, out_dir):
    name = props["name"]
    cname = country["name"]
    dtype = props.get("division_type") or (state or {}).get("type", "").title()
    native = (state or {}).get("native") or ""
    native = native if native and norm(native) != norm(name) else ""
    flag_md, flag_path = flag_link(country.get("flag"), f"Flag of {cname}", 4)
    approximate = ""
    if state:
        names = {state["name"], state.get("native") or ""} | set((state.get("translations") or {}).values())
        if norm(name) not in {norm(n) for n in names}:
            approximate = state["name"]  # Spelling or boundary differs: worth a human check.
    meta = {
        "code": key, "name": name, "kind": "division", "division_type": dtype,
        "country": cname, "country_code": country["code"], "capital": capital,
        "iso_3166_2": (state or {}).get("iso3166_2"), "wikidata": (state or {}).get("wikiDataId"),
        "matched_record": approximate, "country_flag": flag_path,
        "source": "countries-states-cities database" if state else "map data only",
    }
    wd = (state or {}).get("wikiDataId")
    rows = [
        ("Country", f"{cname} ({country['code']})"),
        ("Type", dtype),
        ("Local name", native),
        ("Administrative centre", capital),
        ("ISO 3166-2 code", (state or {}).get("iso3166_2")),
        ("Database name", f"{approximate} (spelling differs; check it is the same area)" if approximate else ""),
        ("Approximate centre", coords((state or {}).get("latitude"), (state or {}).get("longitude"))),
        ("Time zone", (state or {}).get("timezone")),
        ("Wikidata", f"[{wd}](https://www.wikidata.org/wiki/{wd})" if wd else ""),
    ]
    credits = []
    if state:
        credits.append(f"[countries-states-cities database]({CSC_REPO}) (ODbL 1.0)")
    if fb_divisions:
        credits.append(f"The World Factbook via [factbook.json]({FACTBOOK_REPO}) (CC0)")
    parts = [
        front_matter(meta),
        f"# {name}",
        f"*{dtype + ' of ' if dtype else 'Part of '}{cname}*",
        flag_md and f"{flag_md}\n\n*Flag shown: {cname}. No division flag is included in the source data.*",
        blurb,
        section("Quick facts", bullets(rows)),
        section(f"{cname}'s divisions (CIA World Factbook)", fb_divisions),
        f"---\n\n*Sources: {'; '.join(credits)}.*" if credits else "",
    ]
    write(out_dir / country["code"] / f"{key}.md", parts)


# ------------------------------------------------------------------------- main

README = f"""# Learn-mode study cards

Generated by `tools/build_learn_cards.py`. Do not edit by hand: rerun the script instead.

- `countries/<code>.md` has one card per world map feature, named by the map's `code`.
  Each card's front matter gives `flag`, the PNG in `assets/flags`, and `flag_emoji`.
- `divisions/<country code>/<division_code>.md` has one card per clickable division.
  The eight reviewed European sets have no `division_code`, so their files use
  `<country code>-<name slug>`, such as `AUT-lower-austria.md`.
- Cards whose `matched_record` is set were matched to a database entry with a different
  spelling. Check that the area is the same before relying on the ISO code.
- `unmatched-divisions.json` lists divisions with no database match. Their cards show
  map data and the Factbook's division list only.

The downloaded data has no flag image files. Division cards show the country flag.

## Sources

- The World Factbook, Central Intelligence Agency, via [factbook.json]({FACTBOOK_REPO}),
  [CC0 1.0]({FACTBOOK_REPO}/blob/master/LICENSE.md).
- Division identifiers, local names, centres and time zones come from the
  [countries-states-cities database]({CSC_REPO}) under the
  [Open Database License 1.0](https://opendatacommons.org/licenses/odbl/1-0/).
  Attribution is required, and a redistributed derived database must use the same licence.
- Factbook-to-ISO code mapping from the
  [CIA World Factbooks Archive 1990-2025](https://github.com/MilkMp/CIA-World-Factbooks-Archive-1990-2025).
- Division blurbs and capitals come from this project's `division-blurbs.json` and `division-capitals.json`.
"""


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--factbook", type=Path, default=DOWNLOADS / "factbook.json-master" / "factbook.json-master")
    ap.add_argument("--csc", type=Path, default=DOWNLOADS / "countries-states-cities-database-master"
                    / "countries-states-cities-database-master")
    ap.add_argument("--cia-archive", type=Path, default=DOWNLOADS / "CIA-World-Factbooks-Archive-1990-2025-main"
                    / "CIA-World-Factbooks-Archive-1990-2025-main")
    ap.add_argument("--out", type=Path, default=MAP_DATA / "learn_cards")
    args = ap.parse_args()

    factbook = load_factbook(args.factbook)
    csc_countries = read_json(args.csc / "json" / "countries.json")
    states = read_json(args.csc / "json" / "states.json")
    iso2_to_fips, iso3_to_iso2 = load_code_tables(args.cia_archive, csc_countries, factbook)
    emoji = {c["iso2"]: c.get("emoji") for c in csc_countries}

    countries = map_countries()
    by_name = {c["name"]: c for c in countries}
    by_code = {c["code"]: c for c in countries}
    fb_name = {field(p, "Government", "Country name", "conventional short form").lower(): k
               for k, (_, p) in factbook.items()}

    report = {"countries_factbook": [], "countries_basic": [], "divisions_matched": 0,
              "divisions_unmatched": defaultdict(list)}
    country_dir, division_dir = args.out / "countries", args.out / "divisions"
    fips_of = {}
    for c in countries:
        code = c["code"]
        iso2 = iso3_to_iso2.get(code) or (c.get("flag") or "").upper()
        if code in CODE_TO_FIPS:
            fips = CODE_TO_FIPS[code]
        elif code in iso3_to_iso2:
            fips = iso2_to_fips.get(iso2) or fb_name.get(c["name"].lower())
        else:
            fips = fb_name.get(c["name"].lower())
        fips = fips if fips in factbook else None
        fips_of[code] = fips
        c["_iso2"] = iso2
        if fips:
            src, profile = factbook[fips]
            country_card(c, fips, src, profile, emoji.get(iso2), country_dir)
            report["countries_factbook"].append(code)
        else:
            basic_country_card(c, emoji.get(iso2), country_dir)
            report["countries_basic"].append(f"{code} {c['name']}")

    index = build_state_index(states)
    capitals = read_json(MAP_DATA / "division-capitals.json")
    blurbs = read_json(MAP_DATA / "division-blurbs.json")
    divisions = map_divisions(by_name)
    grouped = defaultdict(list)
    for code, key, props in divisions:
        grouped[code].append((key, props))
    matched = {}
    for code, items in grouped.items():
        matched.update(match_states(index, by_code[code]["_iso2"], items))
    for code, key, props in divisions:
        country = by_code[code]
        state = matched.get(key)
        if state:
            report["divisions_matched"] += 1
        else:
            report["divisions_unmatched"][code].append(props["name"])
        cap = props.get("capital") or (capitals.get(key) or {}).get("name") or ""
        blurb = blurbs.get(key) or blurbs.get(f"{country['name']} / {props['name']}") or ""
        fips = fips_of.get(code)
        fb_div = field(factbook[fips][1], "Government", "Administrative divisions") if fips else ""
        division_card(country, key, props, state, cap, blurb, fb_div, division_dir)

    unmatched = sum(len(v) for v in report["divisions_unmatched"].values())
    print(f"countries: {len(report['countries_factbook'])} Factbook cards, "
          f"{len(report['countries_basic'])} basic cards")
    print("  basic:", ", ".join(report["countries_basic"]))
    print(f"divisions: {report['divisions_matched']} matched to the states database, {unmatched} without a match")
    worst = Counter({k: len(v) for k, v in report["divisions_unmatched"].items()}).most_common(15)
    print("  most unmatched:", ", ".join(f"{k} {n}" for k, n in worst))
    (args.out / "README.md").write_text(README, encoding="utf-8", newline="\n")
    (args.out / "unmatched-divisions.json").write_text(
        json.dumps(report["divisions_unmatched"], ensure_ascii=False, indent=1), encoding="utf-8")


if __name__ == "__main__":
    main()
