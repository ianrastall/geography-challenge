from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from shapely.geometry import Point, Polygon, box

from tools.map_topology import check_maps, geojson_borders, pack_layers, validate, write_topology


class MapTopologyTests(unittest.TestCase):
    def setUp(self):
        self.map = pack_layers({
            "test": [
                ({"name": "West"}, box(0, 0, 1, 1)),
                ({"name": "East"}, box(1, 0, 2, 1)),
            ],
        })
        _, owners = validate(self.map)["test"]
        self.shared = next(index for index, names in owners.items() if len(names) == 2)

    def test_shared_border_is_exported_once(self):
        _, owners = validate(self.map)["test"]
        lines = geojson_borders(self.map["arcs"], owners)["features"]
        self.assertEqual(len(lines), 7)
        shared = next(line for line in lines if line["id"] == self.shared)
        self.assertEqual(shared["properties"]["territories"], ["West", "East"])

    def test_shared_edit_keeps_both_sides_aligned(self):
        start, end = self.map["arcs"][self.shared]
        self.map["arcs"][self.shared] = [start, (1.2, 0.5), end]
        entries, _ = validate(self.map)["test"]
        self.assertTrue(entries[0][1].contains(Point(1.1, 0.5)))
        self.assertFalse(entries[1][1].covers(Point(1.1, 0.5)))

    def test_editing_only_one_side_is_rejected(self):
        start, end = self.map["arcs"][self.shared]
        features = self.map["objects"]["test"]["geometries"]
        ring = features[0]["arcs"][0]
        old_ref = next(ref for ref in ring if ref in {self.shared, ~self.shared})
        new_ref = len(self.map["arcs"])
        self.map["arcs"].append([start, (1.2, 0.5), end])
        ring[ring.index(old_ref)] = new_ref if old_ref >= 0 else ~new_ref
        with self.assertRaisesRegex(ValueError, "must be shared"):
            validate(self.map)

    def test_crossing_shared_arc_is_rejected(self):
        start, end = self.map["arcs"][self.shared]
        self.map["arcs"][self.shared] = [start, (2.3, 0.5), end]
        with self.assertRaisesRegex(ValueError, "Self-intersection"):
            validate(self.map)

    def test_removed_territory_leaves_a_gap(self):
        self.map["objects"]["test"]["geometries"].pop()
        with self.assertRaisesRegex(ValueError, "arc .* must"):
            validate(self.map)

    def test_approved_water_hole_survives(self):
        land = Polygon(box(0, 0, 3, 3).exterior.coords, [box(1, 1, 2, 2).exterior.coords])
        topology = pack_layers({"test": [({"name": "Land"}, land)]}, {"test": land})
        entries, _ = validate(topology)["test"]
        self.assertEqual(len(entries[0][1].interiors), 1)

    def test_pack_rejects_missing_approved_land(self):
        features = [({"name": "West"}, box(0, 0, 1, 1)), ({"name": "East"}, box(2, 0, 3, 1))]
        with self.assertRaisesRegex(ValueError, "approved coverage"):
            pack_layers({"test": features}, {"test": box(0, 0, 3, 1)})

    def test_pack_accepts_mask_with_fewer_collinear_vertices(self):
        features = [({"name": "West"}, box(0, 0, 1, 1)), ({"name": "East"}, box(1, 0, 2, 1))]
        topology = pack_layers({"test": features}, {"test": box(0, 0, 2, 1)})
        self.assertEqual(len(validate(topology)["test"][0]), 2)

    def test_seat_in_other_division_requires_declared_host(self):
        topology = pack_layers({"regions-test": [
            ({"name": "West", "division_code": "WEST"}, box(0, 0, 1, 1)),
            ({"name": "East", "division_code": "EAST"}, box(1, 0, 2, 1)),
        ]})
        with TemporaryDirectory() as directory:
            map_path = Path(directory) / "test.topo.json"
            capital_path = Path(directory) / "capitals.json"
            write_topology(map_path, topology)
            capital_path.write_text(
                '{"WEST":{"name":"Seat","coordinates":[1.5,0.5],"source":"Gazetteer","seat_division":"EAST"}}',
                encoding="utf-8",
            )
            check_maps(map_path, capital_path)
            capital_path.write_text('{"WEST":{"name":"Seat","coordinates":[1.5,0.5],"source":"Gazetteer"}}',
                                    encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "misplaced administrative centre"):
                check_maps(map_path, capital_path)


if __name__ == "__main__":
    unittest.main()
