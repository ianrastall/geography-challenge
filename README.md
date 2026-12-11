# Geography Challenge

An offline Windows desktop geography game written in C++ with Win32 controls and a GDI+ map. It opens in Learn mode with a world map, flags, and the project's Factbook-style study cards.

## Build and run

Install a Windows C++ toolchain, CMake, and Python 3.12 or newer. Python packages the local data at build time. The desktop app runs with its adjacent `assets` folder.

```powershell
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
.\build\app\GeographyChallenge.exe
```

Mode, Map scope, and the available place and division dropdowns share a row. Choose **Countries** to browse a country and its divisions. In Learn mode, **Random country** opens a study card and zooms to its map location. Select a continent first to draw from that continent. You can also click a place on the map or search by name or capital. Drag to pan and use the mouse wheel to zoom.

The quiz modes cover locating places, naming capitals, and identifying flags. Each round uses up to ten questions. Multiple-choice questions keep your answer pressed and mark the correct choice in green. The map focuses on the named place during capital questions and when an answer is revealed in the other modes.

Choose a country and **All divisions** to practise its divisions in **Find on map** or **Capitals quiz**. Learn mode offers **Zoom to centre** for divisions with a verified pin. The [map data guide](map_data/README.md#division-capitals-and-administrative-centres) lists current capital and administrative centre coverage.

## Maps and study cards

- `map_data/world.topo.json` is the starter world map. The [shared-topology guide](map_data/README.md) covers validation and replacement. The game draws each arc once and uses the associated polygons for hit testing.
- `map_data/europe.topo.json` supplies the eight reviewed regional sets. `map_data/divisions/` adds divisions for another 203 countries and territories. Most come from Natural Earth, which includes some historical and mixed-level boundaries. Kenya uses all 47 counties from [geoBoundaries](map_data/README.md#worldwide-administrative-divisions).
- Learn cards come from `map_data/learn_cards/`: one Markdown file per country and per division. Country cards hold the final CIA World Factbook edition; division cards add ISO codes, local names, and centres. Run `python tools/build_learn_cards.py` to regenerate them from the downloaded datasets in `source_data/`, which git ignores. See [learn_cards/README.md](map_data/learn_cards/README.md) for sources and licences.
- The seven `*-factbook.md` files still decide which countries appear in quizzes, and they supply Learn text where no Factbook card exists. Archived profiles cover the remaining contextual places. See the [Factbook data credits](map_data/README.md#factbook-cards).
- Division blurbs cover all 13 provinces and territories of Canada, all 27 federal units of Brazil, and all nine provinces of South Africa. See the [division data guide](map_data/README.md#worldwide-administrative-divisions) for the blurb format and sources.
- `assets/flags` holds 254 local 320-pixel PNGs from [Flagpedia](https://flagpedia.net/download/images). Region flag artwork is optional. To add it, set a region's `flag` property to the filename without `.png` and place that image in `assets/flags` with its source credit.
- The world map uses [Natural Earth country data](https://www.naturalearthdata.com/downloads/10m-cultural-vectors/10m-admin-0-countries/) and [populated places](https://www.naturalearthdata.com/downloads/10m-cultural-vectors/10m-populated-places/). The reviewed Monaco and Vatican City outlines come from the Europe data and retain their [original credits](map_data/README.md#data-credits).

To regenerate the starter world topology from the original Natural Earth ZIP files, install `tools/requirements-world.txt` and run `python tools/seed_world_map.py path/to/countries.zip path/to/populated_places.zip`. The regular desktop build uses the checked-in topology and works offline.
