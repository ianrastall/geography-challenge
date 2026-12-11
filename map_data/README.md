# Geography Challenge map data

[World TopoJSON](world.topo.json) supplies the desktop world map. [Europe TopoJSON](europe.topo.json) supplies the eight reviewed regional quiz layers and preserves the 47 country and context features from the original prototype. The [division directory](divisions) contains the additional country-level division layers.

Each border segment has one entry in `arcs`. Adjacent territories reference the same entry in opposite directions. The `coverage-*` objects define the approved footprint for each layer, including any intentional exclusions. Use the layer's polygons for fills, hit testing, and highlighting, and draw its border lines once.

## Validate and export

Run from the repository root with Python 3.12.

```sh
python -m pip install -r tools/requirements-map.txt
python tools/map_topology.py check
python tools/map_topology.py --map map_data/divisions check --capitals map_data/division-capitals.json
python tools/map_topology.py geojson countries > europe-fills.geojson
python tools/map_topology.py borders countries > europe-borders.geojson
```

Use UTF-8 when redirecting output. Windows PowerShell 5.1 writes UTF-16 with `>`, so pipe through `Set-Content -Encoding utf8` there. The `check` command lists layers for single files and reports aggregate counts for directories. GitHub Actions runs the regression tests and validates the world, reviewed Europe, and worldwide division maps on pushes and pull requests.

## Worldwide administrative divisions

Each file in `map_data/divisions` contains one country's named divisions and a coverage footprint. Shared borders are stored once inside each layer. The footprint follows the source divisions, including their coastlines and exclusions. The game's separately generalized world map supplies the national boundaries.

Most starter layers come from Natural Earth's 1:10m Admin 1 release 5.1.1. Countries need at least two mapped, named divisions to get a layer in this import. Whole-country placeholders and unnamed areas are filtered out. The source varies by country in the date and level of its boundaries.

Kenya uses the 47 counties from the public-domain geoBoundaries layer `KEN-ADM1-32016919`, which represents 2020 boundaries supplied by RCMRD GeoPortal and Africa GeoPortal. The displayed names follow the First Schedule of Kenya's Constitution, and the division IDs use ISO 3166-2 codes. The importer simplifies shared interior edges while retaining the source's exterior footprint at the atlas coordinate precision. [Source metadata](https://www.geoboundaries.org/api/current/gbOpen/KEN/ADM1/) · [Source GeoJSON snapshot](https://www.geoboundaries.org/data/snapshots/1c423398df24ddf6e730b116567d2181c9782778d0459c3f3b76ca2f9f12b6bc/gbOpen/KEN/ADM1/geoBoundaries-KEN-ADM1.geojson) · [Constitution of Kenya](https://kenyalaw.org/akn/ke/act/2010/constitution/eng)

The desktop build reads optional blurbs from `map_data/division-blurbs.json`. Use a UTF-8 JSON object with each value containing the blurb text. Each key can be the feature's `division_code` from the topology or the displayed `Country / Division` pair, such as `Japan / Tokyo`. Use `\n\n` in a string to separate paragraphs. These blurbs can be added without editing the map geometry.

The first set of division cards covers Canada, Brazil, and South Africa. The cards summarize geography, capitals, and history. [Discover Canada](https://www.canada.ca/en/immigration-refugees-citizenship/corporate/publications-manuals/discover-canada/read-online/canadas-regions.html) · [IBGE political maps](https://www.ibge.gov.br/en/geosciences/full-list-geosciences/18972-political-maps.html) · [IBGE national atlas](https://www.ibge.gov.br/geociencias/atlas/nacional/16360-atlas-nacional-do-brasil.html) · [South African Government provincial profiles](https://www.gov.za/about-sa/south-africas-provinces)

To recreate the starter layers, install `tools/requirements-world.txt` and run the importer with the original Natural Earth Admin 1 archive. Use `--output` to generate into a separate directory for comparison before replacing edited layers.

```sh
python -m pip install -r tools/requirements-world.txt
python tools/seed_world_divisions.py path/to/ne_10m_admin_1_states_provinces.zip
```

Regenerate Kenya separately from its source GeoJSON.

```sh
python tools/seed_kenya_counties.py path/to/geoBoundaries-KEN-ADM1.geojson
```

## Division capitals and administrative centres

`division-capitals.json` stores the names and pins used in Learn and the capital quiz. Entries are keyed by the topology's `division_code`. Each entry has a `name`, WGS84 `coordinates` in longitude–latitude order, and a `source` for the point. The map check verifies each point against its division polygon. When a government sits in a separate division, the record declares that host's code in `seat_division` and the validator checks the pin there instead. The file supplies 431 centres for the following divisions.

- **United States, 51.** The 50 state capitals and Washington, D.C. [U.S. Citizenship and Immigration Services map](https://www.uscis.gov/sites/default/files/document/lesson-plans/US_geography_answer_key.pdf#page=3)
- **Japan, 47.** The centres of all prefectures. Tokyo's pin marks the metropolitan government offices in Shinjuku. [National Diet Library](https://ndlsearch.ndl.go.jp/en/rnavi/politics/440739) · [Tokyo Metropolitan Government](https://www.english.metro.tokyo.lg.jp/w/000-101-000543)
- **Mexico, 32.** The capitals of all federal entities. The map uses Ciudad de México for the former Distrito Federal. [INEGI division map](https://beta.cuentame.inegi.org.mx/imprime_tu_mapa/doc/nal-division_estatal_con_capitales-color.pdf) · [2016 naming reform](https://sidof.segob.gob.mx/notas/docFuente/5424565)
- **Brazil, 27.** The state capitals and Brasília in the Federal District. [IBGE political map](https://geoftp.ibge.gov.br/cartas_e_mapas/mapas_do_brasil/politico/brasil_politico5000k_2023.pdf)
- **Argentina, 24.** The 23 province capitals and the Autonomous City of Buenos Aires. Viedma's pin uses a Georef location in its General Lavalle neighbourhood because the atlas simplifies the river beside the city centre. [Instituto Geográfico Nacional](https://www.ign.gob.ar/nuestrasactividades/geografia/datosargentina/divisionpolitica) · [Georef](https://www.argentina.gob.ar/georef/georef-servicio-de-normalizacion-de-direcciones-y-unidades-territoriales-de-argentina)
- **Canada, 13.** The capitals of all provinces and territories. [Discover Canada](https://www.canada.ca/en/immigration-refugees-citizenship/corporate/publications-manuals/discover-canada/read-online/canadas-regions.html)
- **South Africa, nine.** The capitals of all provinces. [South African Government](https://www.gov.za/about-sa/south-africas-provinces)
- **Australia, nine.** The six state capitals, Canberra, Darwin, and the administration office's locality of Jervis Bay Village. [Department of Home Affairs](https://immi.homeaffairs.gov.au/citizenship/test-and-interview/listen-to-podcast/transcript-episode-2) · [Jervis Bay Territory administration](https://www.infrastructure.gov.au/territories-regions-cities/territories/jervis-bay-territory/governance-administration)
- **Kenya, 47.** The county government headquarters, including Mokowe in Lamu, Mbale in Vihiga, and Rumuruti in Laikipia. [County Governments Act](https://kenyalaw.org/akn/ke/act/2012/17) · [State Department for Devolution](https://devolution.go.ke/county-information) · [Lamu County](https://lamu.go.ke/county-leadership/) · [Vihiga County](https://vihiga.go.ke/explore/towns/mbale-town) · [Rumuruti Municipality](https://rumuruti.laikipia.go.ke/about/)
- **Colombia, 33.** The 32 department capitals and Bogotá Capital District. Cundinamarca's seat is in the separate Bogotá district. San Andrés uses a published coordinate at Instituto Bolivariano to represent the city on the simplified island map. [Instituto Geográfico Agustín Codazzi](https://www.igac.gov.co/sites/default/files/2024-11/SPB_Urbano_VF.pdf#page=10) · [Cundinamarca government](https://www.cundinamarca.gov.co/atencion-y-servicio-a-la-ciudadania//) · [National Civil Registry coordinates](https://www.registraduria.gov.co/IMG/pdf/2025_divipole_congreso_corte_2025-09-17.pdf#page=182)
- **Nigeria, 37.** The capitals of the 36 states plus Abuja in the Federal Capital Territory. [Constitution, First Schedule](https://justice.gov.ng/wp-content/uploads/2020/09/Nigerian-Constitution.pdf#page=137) · [Federal Capital Territory](https://sccr.gov.ng/?p=121)
- **Sweden, 21.** The county administrative seats. The Karlskrona pin uses a point at Blekingesjukhuset within the city because the atlas simplifies the waterfront around its centre. [Sweden's county administrative boards](https://www.lansstyrelsen.se/) · [Västra Götaland's seat](https://www.lansstyrelsen.se/vastra-gotaland/om-oss/om-lansstyrelsen-vastra-gotaland/vart-uppdrag/landshovding-och-lansledning.html) · [Karlskrona point](https://www.openstreetmap.org/way/143104485)
- **Türkiye, 81.** The provincial government seats, including Antakya for Hatay, İzmit for Kocaeli, and Adapazarı for Sakarya. [Ministry of the Interior](https://www.icisleri.gov.tr/valilikler) · [Ministry of National Education](https://orgm.meb.gov.tr/ekpssmebozel/content/magazines/pdf/cografya2.pdf#page=154)

## Add or edit a map

Edit a shared arc once so both territories receive the same change. Validation rejects invalid rings, overlapping polygons, mismatched boundary segments, gaps or additions relative to the approved footprint, and country capital pins outside their polygons. The guarantee applies to the geometry within each layer and its approved footprint. Geographic choices such as coastline accuracy, omitted islands, and disputed boundaries still depend on the source data.

To add a layer from another dataset, supply a GeoJSON FeatureCollection of edge-matched polygons and a separate approved coverage geometry. Each feature needs a unique `properties.name`. The coverage file is a GeoJSON Polygon or MultiPolygon geometry with intentional holes retained.

```sh
python tools/map_topology.py --map map_data/asia.topo.json pack countries asia-countries.geojson asia-coverage.geojson
```

For the Europe conversion, overlapping fills were resolved in favor of the smaller territory so enclaves remain separate. The existing regional outlines marked out Schelten but omitted its land from the Bern feature. The import assigns that area to Bern. The Elbe estuary and San Marino remain exclusions in their respective regional layers.

## Factbook cards

`factbook-cards.json` adds Learn profiles for world map entries without a Markdown study card. It contains selected text fields from 42 profiles and nine short contextual cards based on related entries. The original written cards take priority. The new cards are packaged offline and labeled as archived in the game.

The file uses the world map's `code` values as keys. Each card's `sources` lists its source paths in the pinned Factbook JSON snapshot. Figures retain their source dates where supplied. [Pinned Factbook JSON snapshot](https://github.com/factbook/factbook.json/tree/144d6977b2b01ac1cbd220de754c0a005616760b) · [CC0 dedication](https://github.com/factbook/factbook.json/blob/master/LICENSE.md)

Bajo Nuevo Bank, Bir Tawil, Brazilian Island, Scarborough Reef, Serranilla Bank, and the Southern Patagonian Ice Field use the basic map reference card.

## Data credits

- Worldwide division boundaries and names come from [Natural Earth Admin 1](https://www.naturalearthdata.com/downloads/10m-cultural-vectors/10m-admin-1-states-provinces/), released into the [public domain](https://www.naturalearthdata.com/about/terms-of-use/).
- Administrative centre pins come primarily from [GeoNames](https://download.geonames.org/export/dump/) and [Natural Earth Populated Places](https://www.naturalearthdata.com/downloads/10m-cultural-vectors/10m-populated-places/), with a few points from the individual sources above. Point-level links are in `division-capitals.json`.
- Monaco land border and coastline adapted from [OpenStreetMap contributors](https://www.openstreetmap.org/copyright), [relation 2220322](https://www.openstreetmap.org/relation/2220322), under the [ODbL](https://opendatacommons.org/licenses/odbl/1-0/). Monaco's capital point comes from [GeoNames](https://www.geonames.org/2993458/monaco.html).
- Vatican City outline adapted from [geoBoundaries](https://www.geoboundaries.org/api/current/gbOpen/VAT/ADM0/). Tagus coastline adapted from [Natural Earth](https://www.naturalearthdata.com/downloads/10m-cultural-vectors/10m-admin-0-countries/).
- Schelten's assignment was checked against the [Canton of Bern](https://www.beinfo.sites.be.ch/de/start/rubriken/zubesuch/zubesuch-202407-Schelten.html).
