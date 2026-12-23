import io
import unittest
import zipfile

from build_directory import (
    attach,
    display_name,
    parse_poly,
    read_names,
    read_names_netex,
    read_stops,
    read_stops_netex,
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

NETEX_NS = 'xmlns="http://www.netex.org.uk/netex"'
NETEX_PREFIXED_NS = 'xmlns:netex="http://www.netex.org.uk/netex"'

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
        self.assertEqual([n["id"] for n in nets], ["a", "c", "d"])
        self.assertEqual(nets[0]["realtime"], ["https://rt/a"])
        self.assertEqual(nets[0]["license"], "ODbL-1.0")
        self.assertEqual(nets[0]["license_url"], "https://lic/a")
        self.assertEqual((nets[2]["license"], nets[2]["license_url"]), ("", ""))

    def test_select_feeds_keeps_netex(self):
        catalogue = {"sources": [
            {"name": "n", "type": "http", "spec": "netex", "url": "https://netex/n.zip"},
            {"name": "g", "type": "url", "spec": "gbfs", "url": "https://gbfs/g"},
            {"name": "s", "type": "url", "spec": "siri", "url": "https://siri/s"},
            {"name": "s2", "type": "http", "spec": "siri", "url": "https://siri/s2"},
        ]}
        nets = select_feeds(catalogue)
        self.assertEqual([(n["id"], n["format"], n["url"]) for n in nets], [("n", "netex", "https://netex/n.zip")])
        self.assertEqual([n["format"] for n in select_feeds(CATALOGUE)], ["gtfs", "netex", "gtfs"])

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

    def test_read_stops_netex(self):
        first = (
            f'<PublicationDelivery {NETEX_NS}><dataObjects><ServiceFrame><scheduledStopPoints>'
            '<ScheduledStopPoint id="p1"><Name>Gare</Name>'
            '<Location><Longitude>1.45</Longitude><Latitude>43.61</Latitude></Location></ScheduledStopPoint>'
            '<ScheduledStopPoint id="p2"><Name>Sans position</Name></ScheduledStopPoint>'
            '<ScheduledStopPoint id="p3"><Location><Longitude>abc</Longitude><Latitude>1</Latitude></Location>'
            '</ScheduledStopPoint>'
            '</scheduledStopPoints></ServiceFrame>'
            '<SiteFrame><StopPlace id="s1"><Centroid><Location><Longitude>1.4</Longitude><Latitude>43.6</Latitude>'
            '</Location></Centroid></StopPlace></SiteFrame></dataObjects></PublicationDelivery>'
        )
        second = (
            f'<netex:PublicationDelivery {NETEX_PREFIXED_NS}><netex:ScheduledStopPoint id="p4">'
            '<netex:Location><netex:Longitude>2.35</netex:Longitude><netex:Latitude>48.85</netex:Latitude>'
            '</netex:Location></netex:ScheduledStopPoint></netex:PublicationDelivery>'
        )
        data = make_zip({"a/line1.xml": first, "a/line2.xml": second, "readme.txt": "not xml"})
        self.assertEqual(sorted(read_stops_netex(data)), [(1.45, 43.61), (2.35, 48.85)])

        places = (
            f'<PublicationDelivery {NETEX_NS}><SiteFrame><stopPlaces>'
            '<StopPlace id="s1"><Centroid><Location><Longitude>5.0</Longitude><Latitude>45.0</Latitude></Location>'
            '</Centroid><Locale><TimeZone>CET</TimeZone></Locale></StopPlace>'
            '</stopPlaces></SiteFrame>'
            '<ServiceFrame><ScheduledStopPoint id="p1"><Name>Sans position</Name></ScheduledStopPoint></ServiceFrame>'
            '</PublicationDelivery>'
        )
        self.assertEqual(read_stops_netex(make_zip({"f.xml": places})), [(5.0, 45.0)])

    def test_read_names_netex(self):
        resources = (
            f'<netex:PublicationDelivery {NETEX_PREFIXED_NS}><netex:ResourceFrame><netex:organisations>'
            '<netex:Operator id="o1"><netex:Name>SNCF Voyageurs</netex:Name></netex:Operator>'
            '<netex:Operator id="o2"><netex:Name>Flixbus</netex:Name></netex:Operator>'
            '<netex:Operator id="o3"><netex:Name>  </netex:Name></netex:Operator>'
            '</netex:organisations></netex:ResourceFrame></netex:PublicationDelivery>'
        )
        lines = (
            f'<PublicationDelivery {NETEX_NS}><ServiceFrame><lines>'
            '<Line id="l1"><Name>Paris - Lyon</Name><OperatorRef ref="o1"/></Line>'
            '<Line id="l2"><OperatorRef ref="o1"/></Line>'
            '<Line id="l3"><OperatorRef ref="o2"/></Line>'
            '<Line id="l4"><OperatorRef ref="unknown"/></Line>'
            '<Line id="l5"/>'
            '</lines></ServiceFrame>'
            '<TimetableFrame><ServiceJourney id="j1"><OperatorRef ref="o2"/></ServiceJourney></TimetableFrame>'
            '</PublicationDelivery>'
        )
        data = make_zip({"lines.xml": lines, "shared.xml": resources})
        self.assertEqual(read_names_netex(data), (["SNCF Voyageurs", "Flixbus"], None, {"SNCF Voyageurs": 2, "Flixbus": 1}))


if __name__ == "__main__":
    unittest.main()
