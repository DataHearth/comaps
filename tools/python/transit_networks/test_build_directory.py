import io
import unittest
import zipfile

from build_directory import (
    attach,
    display_name,
    parse_poly,
    read_names,
    read_stops,
    select_feeds,
)

CATALOGUE = {
    "sources": [
        {"name": "a", "type": "http", "url": "https://gtfs/a.zip",
         "license": {"spdx-identifier": "ODbL-1.0", "url": "https://lic/a"}},
        {"name": "a", "type": "url", "spec": "gtfs-rt", "url": "https://rt/a"},
        {"name": "a", "type": "url", "spec": "gtfs-rt", "url": "https://rt/skipped", "skip": True},
        {"name": "a", "type": "url", "spec": "gbfs", "url": "https://gbfs/a"},
        {"name": "b", "type": "http", "url": "https://gtfs/b.zip", "skip": True},
        {"name": "c", "type": "http", "spec": "netex", "url": "https://netex/c.zip"},
        {"name": "d", "type": "http", "url": "https://gtfs/d.zip", "license": {"spdx-identifier": None}},
    ]
}

POLY_A = parse_poly("A\n1\n 0 0\n 10 0\n 10 10\n 0 10\nEND\nEND\n")
POLY_B = parse_poly("B\n1\n 20 0\n 30 0\n 30 10\n 20 10\nEND\nEND\n")

STOPS_12_3 = [(5.0, 5.0)] * 12 + [(25.0, 5.0)] * 3
STOPS_1_3 = [(5.0, 5.0)] + [(25.0, 5.0)] * 3


def make_zip(files):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:
        for name, content in files.items():
            z.writestr(name, content)
    return buf.getvalue()


class BuildDirectoryTest(unittest.TestCase):
    def test_parse_poly_reads_rings_and_holes(self):
        poly = parse_poly("X\n1\n 0 0\n 4 0\n 4 4\n 0 4\nEND\n!2\n 1 1\n 2 1\n 2 2\n 1 2\nEND\nEND\n")
        self.assertTrue(poly.contains(3.0, 3.0))
        self.assertFalse(poly.contains(1.5, 1.5))
        self.assertFalse(poly.contains(5.0, 1.0))

    def test_static_and_realtime_are_paired_by_name(self):
        nets = select_feeds(CATALOGUE)
        self.assertEqual([n["id"] for n in nets], ["a", "d"])
        self.assertEqual(nets[0]["realtime"], ["https://rt/a"])
        self.assertEqual(nets[0]["license"], "ODbL-1.0")
        self.assertEqual(nets[0]["license_url"], "https://lic/a")
        self.assertEqual((nets[1]["license"], nets[1]["license_url"]), ("", ""))

    def test_display_name_rules(self):
        self.assertEqual(display_name("x", ["Tisséo"], None), "Tisséo")
        self.assertEqual(display_name("x", [".liO 09", ".liO 11"], "Occitanie"), "liO")
        self.assertEqual(display_name("x", [], "Pub"), "Pub")
        self.assertEqual(display_name("mon-reseau", [], None), "mon reseau")
        self.assertEqual(display_name("mon-reseau", ["A", "B", "C", "D"], "Vendor"), "mon reseau")

    def test_display_name_follows_the_majority_of_agencies(self):
        self.assertEqual(display_name("x", [".liO 09", ".liO 11", ".liO 12", "Herault Transport"], "Occitanie"), "liO")
        self.assertEqual(
            display_name("x", ["CFF", "SNCF VOYAGEURS", "SNCF Voyageurs SA", "SNCF Voyageurs EA", "TMR SA"], None),
            "SNCF VOYAGEURS")
        self.assertEqual(display_name("x", ["A1", "A2", "B1", "B2"], None), "x")

    def test_display_name_prefers_agencies_to_a_vendor(self):
        self.assertEqual(display_name("x", ["Bibus", "TAD Bibus"], "RD Brest"), "Bibus, TAD Bibus")
        self.assertEqual(display_name("x", ["EVEOLE", "TAD EVEOLE"], "EVEOLE"), "EVEOLE")
        self.assertEqual(display_name("x", ["Palm à la demande", "Palmbus"], "Palmbus"), "Palmbus")
        self.assertEqual(display_name("agregat-oura", ["Ondéa", "TAC", "Rubis", "STAS"], "OURA"), "OURA")

    def test_display_name_follows_the_agencies_running_most_routes(self):
        agencies = ["Transvilles", "Arc-en-Ciel 2", "Arc-en-Ciel 3", "Arc-en-Ciel 4"]
        self.assertEqual(display_name("x", agencies, None), "Arc-en-Ciel")
        routes = {"Transvilles": 95, "Arc-en-Ciel 2": 8, "Arc-en-Ciel 3": 8, "Arc-en-Ciel 4": 7}
        self.assertEqual(display_name("x", agencies, None, routes), "Transvilles")
        self.assertEqual(display_name("x", ["Bibus", "TAD Bibus"], "RD Brest", {"Bibus": 50, "TAD Bibus": 17}), "Bibus")

    def test_display_name_prefers_a_publisher_named_in_the_id(self):
        routes = {"Région Auvergne-Rhône-Alpes": 1336, "TAC": 15, "Rubis": 10}
        self.assertEqual(display_name("agregat-oura", list(routes), "OURA", routes), "OURA")
        self.assertEqual(display_name("agregat-tour", list(routes), "OURA", routes), "Région Auvergne-Rhône-Alpes")
        lio = [".liO 09", ".liO 11", "Herault Transport"]
        self.assertEqual(display_name("reseau-lio-occitanie", lio, "Occitanie"), "liO")

    def test_display_name_keeps_a_lone_majority_name_whole(self):
        routes = {"VITALIS (Grand Poitiers)": 205, "FLEX'E-BUS (Grand Poitiers)": 31}
        self.assertEqual(display_name("x", list(routes), None, routes), "VITALIS (Grand Poitiers)")

    def test_display_name_prefix_stops_at_a_word_boundary(self):
        self.assertEqual(display_name("x", ["SNCF VOYAGEURS", "SNCF Voyageurs EA"], "SNCF"), "SNCF VOYAGEURS")
        self.assertEqual(display_name("x", ["Linéotim (Morlaix)", "LinéotimL30 (Morlaix)"], "CITYWAY"), "Linéotim")
        self.assertEqual(display_name("x", ["Ligne12", "Ligne13"], "Pub"), "Ligne")

    def test_attachment_threshold(self):
        self.assertEqual(attach(STOPS_12_3, {"A": POLY_A, "B": POLY_B}, min_stops=10), ["A"])
        self.assertEqual(attach(STOPS_1_3, {"A": POLY_A, "B": POLY_B}, min_stops=10), ["B"])

    def test_stops_reader_skips_stations_and_bad_rows(self):
        stops = (
            "\ufeffstop_name,stop_lon,location_type,stop_id,stop_lat\n"
            "Capitole,1.44,0,s1,43.60\n"
            "Gare,1.45,1,s2,43.61\n"
            "Sans coordonnées,,,s3,\n"
            "Illisible,abc,0,s4,43.0\n"
        )
        data = make_zip({"stops.txt": stops})
        self.assertEqual(read_stops(data), [(1.44, 43.60)])
        self.assertEqual(read_stops(make_zip({"feed/stops.txt": stops})), [(1.44, 43.60)])

    def test_names_reader(self):
        data = make_zip({
            "agency.txt": "agency_id,agency_name\n1,A\n2,B\n",
            "feed_info.txt": "feed_publisher_name,feed_lang\nPub,fr\n",
        })
        self.assertEqual(read_names(data), (["A", "B"], "Pub", {}))

    def test_names_reader_counts_routes_per_agency_name(self):
        data = make_zip({
            "agency.txt": "agency_id,agency_name\n1,A\n2,B\n3,B\n",
            "routes.txt": "route_id,agency_id\nr1,1\nr2,2\nr3,3\nr4,unknown\n",
        })
        self.assertEqual(read_names(data), (["A", "B"], None, {"A": 1, "B": 2}))

    def test_names_reader_ignores_routes_without_an_agency(self):
        data = make_zip({
            "agency.txt": "agency_name\nA\nB\n",
            "routes.txt": "route_id\nr1\nr2\n",
        })
        self.assertEqual(read_names(data), (["A", "B"], None, {}))


if __name__ == "__main__":
    unittest.main()
