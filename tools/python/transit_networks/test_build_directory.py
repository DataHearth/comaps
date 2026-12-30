import io
import unittest
import zipfile

from build_directory import (
    attach,
    describe_realtime,
    display_name,
    feed_access,
    parse_poly,
    read_departures,
    read_names,
    read_netex,
    read_stops,
    select_feeds,
    siri_kind,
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


def _journey(journey_id, alteration, day_types, points):
    return (
        f'<ServiceJourney id="{journey_id}"><ServiceAlteration>{alteration}</ServiceAlteration><dayTypes>'
        + "".join(f'<DayTypeRef ref="{d}"/>' for d in day_types)
        + '</dayTypes><passingTimes>'
        + "".join(f'<TimetabledPassingTime><PointInJourneyPatternRef ref="{p}"/></TimetabledPassingTime>' for p in points)
        + '</passingTimes></ServiceJourney>'
    )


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
        self.assertEqual([r["url"] for r in nets[0]["realtime"]], ["https://rt/a"])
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

    def test_select_feeds_pairs_siri_by_name(self):
        catalogue = {"sources": [
            {"name": "n", "type": "http", "url": "https://gtfs/n.zip"},
            {"name": "n", "type": "url", "spec": "gtfs-rt", "url": "https://rt/n"},
            {"name": "n", "type": "url", "spec": "siri", "url": "https://siri/n"},
            {"name": "n", "type": "url", "spec": "siri", "url": "https://siri/skipped", "skip": True},
            {"name": "n", "type": "url", "spec": "gbfs", "url": "https://gbfs/n"},
            {"name": "other", "type": "url", "spec": "siri", "url": "https://siri/other"},
        ]}
        nets = select_feeds(catalogue)
        self.assertEqual([n["id"] for n in nets], ["n"])
        self.assertEqual([(r["spec"], r["url"]) for r in nets[0]["realtime"]],
                         [("gtfs-rt", "https://rt/n"), ("siri", "https://siri/n")])

    def test_siri_kind_reads_title_then_addresses(self):
        self.assertEqual(siri_kind("Horaires en temps réel : API SIRI-lite estimated-timetable",
                                   "https://www.data.gouv.fr/r/1", "https://api.cts-strasbourg.eu/v1/siri/2.0/x"),
                         "estimated-timetable")
        self.assertEqual(siri_kind("Horaires théoriques du réseau", "https://www.data.gouv.fr/r/2",
                                   "https://data.grandlyon.com/siri-lite/2.0/estimated-timetables.json"),
                         "estimated-timetable")
        self.assertEqual(siri_kind("", "https://cdn.k118.de/siri-et/fr/cts/latest.xml",
                                   "https://cdn.k118.de/siri-et/fr/cts/latest.xml"), "estimated-timetable")
        self.assertEqual(siri_kind("Infos trafic : general-message", "https://www.data.gouv.fr/r/3",
                                   "https://h/x"), "general-message")
        self.assertEqual(siri_kind("https://proxy.transport.data.gouv.fr/resource/sncf-siri-lite-situation-exchange",
                                   "https://proxy.transport.data.gouv.fr/resource/sncf-siri-lite-situation-exchange",
                                   "https://proxy.transport.data.gouv.fr/resource/sncf-siri-lite-situation-exchange"),
                         "situation-exchange")

    def test_siri_kind_drops_useless_types(self):
        for kind in ("stop-monitoring", "vehicle-monitoring", "lines-discovery", "stoppoints-discovery",
                     "check-status"):
            with self.subTest(kind=kind):
                self.assertIsNone(siri_kind(f"SIRI-Lite {kind}", "https://h/f", "https://h/f"))
                self.assertIsNone(siri_kind("", f"https://h/siri-lite/2.0/{kind}.json", "https://h/g"))

    def test_siri_kind_falls_back_to_content(self):
        url = "https://api.okina.fr/gateway/sem/realtime/siri"
        self.assertEqual(siri_kind("Siri-lite", url, url, b'<?xml version="1.0"?><Siri><ServiceDelivery>'
                                   b"<SituationExchangeDelivery>"), "situation-exchange")
        self.assertEqual(siri_kind("Siri-lite", url, url, b""), "")
        self.assertEqual(siri_kind("Siri-lite", url, url), "")

    def test_feed_access_from_recorded_responses(self):
        self.assertEqual(feed_access(401, 'Basic realm=""',
                                     "https://api.cts-strasbourg.eu/v1/siri/2.0/estimated-timetable"),
                         ("basic", None))
        self.assertEqual(feed_access(401, "Key", "https://prim.iledefrance-mobilites.fr/marketplace/x"),
                         ("header", None))
        self.assertEqual(feed_access(401, None, "https://api.okina.fr/gateway/sem/realtime/siri?api-key=x"),
                         ("query", "api-key"))
        self.assertIsNone(feed_access(401, None, "https://h/f"))
        self.assertIsNone(feed_access(403, None, "https://h/f"))
        self.assertEqual(feed_access(200, None, "https://h/f.json?AccountKey=abc"), ("open", None))
        self.assertIsNone(feed_access(401, None, "https://h/f.json?AccountKey=abc"))
        for status in (404, 500, 204, None):
            with self.subTest(status=status):
                self.assertEqual(feed_access(status, None, "https://h/f"), ("open", None))

    def test_feed_access_keeps_the_parameter_name_as_written(self):
        self.assertEqual(feed_access(401, None, "https://h/f?format=xml&Token=x"), ("query", "Token"))
        self.assertIsNone(feed_access(401, None, "https://h/f?my-api-key=x"))

    def test_describe_realtime(self):
        gtfs_rt = {"name": "t", "type": "url", "spec": "gtfs-rt", "url": "https://rt/t"}
        self.assertEqual(
            describe_realtime(gtfs_rt, {"status": 200, "www_authenticate": None, "final_url": "https://cdn/t.pb",
                                        "size": 121000, "head": b"\x0a\x0d"}),
            {"url": "https://rt/t", "spec": "gtfs-rt", "access": "open", "size": 121000})
        self.assertEqual(
            describe_realtime(gtfs_rt, {"status": 404, "www_authenticate": None, "final_url": "https://rt/t",
                                        "size": None, "head": b""}),
            {"url": "https://rt/t", "spec": "gtfs-rt", "access": "open"})
        self.assertEqual(
            describe_realtime(gtfs_rt, {"status": None, "www_authenticate": None, "final_url": "https://rt/t",
                                        "size": None, "head": b""}),
            {"url": "https://rt/t", "spec": "gtfs-rt", "access": "open"})
        self.assertIsNone(
            describe_realtime(gtfs_rt, {"status": 403, "www_authenticate": None, "final_url": "https://rt/t",
                                        "size": None, "head": b""}))

        nantes = {"name": "n", "type": "url", "spec": "siri", "x-data-gov-fr-res-title": "Siri-lite",
                  "url": "https://proxy.transport.data.gouv.fr/resource/naolib-siri"}
        self.assertEqual(
            describe_realtime(nantes, {"status": 401, "www_authenticate": None,
                                       "final_url": "https://api.okina.fr/gateway/sem/realtime/siri?api-key=x",
                                       "size": None, "head": b'{"error": "unauthorized"}'}),
            {"url": "https://proxy.transport.data.gouv.fr/resource/naolib-siri", "spec": "siri",
             "access": "query", "param": "api-key"})
        self.assertIsNone(
            describe_realtime(nantes, {"status": 200, "www_authenticate": None, "final_url": "https://h/siri",
                                       "size": 5000, "head": b"{}"}))

        cts = {"name": "c", "type": "url", "spec": "siri",
               "x-data-gov-fr-res-title": "Horaires en temps réel : API SIRI-lite estimated-timetable",
               "url": "https://www.data.gouv.fr/r/cts-et"}
        self.assertEqual(
            describe_realtime(cts, {"status": 401, "www_authenticate": 'Basic realm=""',
                                    "final_url": "https://api.cts-strasbourg.eu/v1/siri/2.0/estimated-timetable",
                                    "size": None, "head": b""}),
            {"url": "https://www.data.gouv.fr/r/cts-et", "spec": "siri", "kind": "estimated-timetable",
             "access": "basic"})
        self.assertIsNone(
            describe_realtime(dict(cts, **{"x-data-gov-fr-res-title": "SIRI-lite stop-monitoring"}),
                              {"status": 200, "www_authenticate": None, "final_url": "https://h/x",
                               "size": 10, "head": b""}))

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

    def test_attachment_to_every_map_with_a_served_stop(self):
        polys = {"A": POLY_A, "B": POLY_B}
        stops = [(5.0, 5.0, 0.1)] + [(25.0, 5.0, 0.0)] * 30 + [(45.0, 5.0, 50.0)] * 30
        self.assertEqual(attach(stops, polys), ["A"])

    def test_attachment_by_stops_when_the_feed_has_no_departures(self):
        polys = {"A": POLY_A, "B": POLY_B}
        self.assertEqual(attach([(5.0, 5.0, 0.0)] + [(25.0, 5.0, 0.0)] * 3, polys), ["A", "B"])

    def test_stops_reader_skips_stations_and_bad_rows(self):
        stops = (
            "\ufeffstop_name,stop_lon,location_type,stop_id,stop_lat\n"
            "Capitole,1.44,0,s1,43.60\n"
            "Gare,1.45,1,s2,43.61\n"
            "Sans coordonnées,,,s3,\n"
            "Illisible,abc,0,s4,43.0\n"
        )
        data = make_zip({"stops.txt": stops})
        self.assertEqual(read_stops(data), [("s1", 1.44, 43.60)])
        self.assertEqual(read_stops(make_zip({"feed/stops.txt": stops})), [("s1", 1.44, 43.60)])

    def test_departures_follow_calendar_and_calendar_dates(self):
        # 2027-01-04 is a Monday. Weekdays of one week, minus the Wednesday, plus the Saturday: 5 days.
        # The Sunday service runs once, so the feed runs on 6 days.
        files = {
            "calendar.txt": (
                "service_id,monday,tuesday,wednesday,thursday,friday,saturday,sunday,start_date,end_date\n"
                "week,1,1,1,1,1,0,0,20270104,20270110\n"
            ),
            "calendar_dates.txt": (
                "service_id,date ,exception_type\n"
                "week,20270106,2\n"
                "\n"
                "week,20270109,1\n"
                "sunday,20270110,1\n"
            ),
            "trips.txt": "route_id,service_id,trip_id\nr,week,t1\nr,week,t2\nr,sunday,t3\nr,unused,t4\n",
            "stop_times.txt": (
                "trip_id,arrival_time,departure_time,stop_id,stop_sequence\n"
                "t1,08:00:00,08:00:00,a,1\n"
                "t1,08:10:00,08:10:00,b,2\n"
                "t2,09:00:00,09:00:00,a,1\n"
                "t3,10:00:00,10:00:00,b,1\n"
                "t4,11:00:00,11:00:00,c,1\n"
            ),
        }
        self.assertEqual(read_departures(make_zip(files)), {"a": 10 / 6, "b": 6 / 6, "c": 0.0})
        nested = make_zip({f"feed/{name}": content for name, content in files.items()})
        self.assertEqual(read_departures(nested)["a"], 10 / 6)

    def test_departures_follow_frequencies(self):
        # t1 runs every 10 minutes for an hour and every 30 minutes for two, t2 once; both on 2 days.
        files = {
            "calendar_dates.txt": "service_id,date,exception_type\ns,20270104,1\ns,20270105,1\n",
            "trips.txt": "service_id,trip_id\ns,t1\ns,t2\n",
            "frequencies.txt": (
                "trip_id,start_time,end_time,headway_secs,exact_times\n"
                "t1,08:00:00,09:00:00,600,0\n"
                "t1,24:00:00,26:00:00,1800,1\n"
            ),
            "stop_times.txt": "trip_id,stop_id\nt1,a\nt1,b\nt2,b\n",
        }
        self.assertEqual(read_departures(make_zip(files)), {"a": 10.0, "b": 11.0})

    def test_departures_at_the_stops_of_a_location_group(self):
        files = {
            "calendar_dates.txt": "service_id,date,exception_type\ns,20270104,1\ns,20270105,1\n",
            "trips.txt": "service_id,trip_id\ns,t1\ns,t2\n",
            "location_group_stops.txt": "location_group_id,stop_id\ng1,a\ng1,b\ng2,b\n",
            "stop_times.txt": "trip_id,stop_id,location_group_id\nt1,,g1\nt1,,g2\nt2,c,\n",
        }
        self.assertEqual(read_departures(make_zip(files)), {"a": 1.0, "b": 2.0, "c": 1.0})
        del files["location_group_stops.txt"]
        self.assertEqual(read_departures(make_zip(files)), {"c": 1.0})

    def test_departures_without_timetable(self):
        self.assertEqual(read_departures(make_zip({"stops.txt": "stop_id\ns1\n"})), {})
        on_demand = {
            "calendar_dates.txt": "service_id,date,exception_type\ns,20270104,1\n",
            "trips.txt": "service_id,trip_id\ns,t1\n",
            "stop_times.txt": "trip_id,location_group_id,stop_sequence\nt1,g1,1\n",
        }
        self.assertEqual(read_departures(make_zip(on_demand)), {})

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

    def test_read_netex_stops(self):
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
        self.assertEqual(sorted(read_netex(data)[0]), [("p1", 1.45, 43.61), ("p4", 2.35, 48.85)])

        places = (
            f'<PublicationDelivery {NETEX_NS}><SiteFrame><stopPlaces>'
            '<StopPlace id="s1"><Centroid><Location><Longitude>5.0</Longitude><Latitude>45.0</Latitude></Location>'
            '</Centroid><Locale><TimeZone>CET</TimeZone></Locale></StopPlace>'
            '</stopPlaces></SiteFrame>'
            '<ServiceFrame><ScheduledStopPoint id="p1"><Name>Sans position</Name></ScheduledStopPoint></ServiceFrame>'
            '</PublicationDelivery>'
        )
        self.assertEqual(read_netex(make_zip({"f.xml": places}))[0], [("s1", 5.0, 45.0)])

    def test_read_netex_names(self):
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
        self.assertEqual(read_netex(data)[2], (["SNCF Voyageurs", "Flixbus"], None, {"SNCF Voyageurs": 2, "Flixbus": 1}))

    def test_read_netex_departures_uic_operating_period(self):
        # d1 runs on 3 of the 5 days from 2027-01-04, d2 on the 5th alone: the feed runs on 4 days.
        timetable = (
            f'<PublicationDelivery {NETEX_NS}><ServiceCalendarFrame>'
            '<DayType id="d1"/><DayType id="d2"/>'
            '<UicOperatingPeriod id="o1"><FromDate>2027-01-04T00:00:00</FromDate><ToDate>2027-01-08T23:59:59</ToDate>'
            '<ValidDayBits>11010</ValidDayBits></UicOperatingPeriod>'
            '<UicOperatingPeriod id="o2"><FromDate>2027-01-04T00:00:00</FromDate><ToDate>2027-01-08T23:59:59</ToDate>'
            '<ValidDayBits>00001</ValidDayBits></UicOperatingPeriod>'
            '<DayTypeAssignment id="a1"><OperatingPeriodRef ref="o1"/><DayTypeRef ref="d1"/></DayTypeAssignment>'
            '<DayTypeAssignment id="a2"><OperatingPeriodRef ref="o2"/><DayTypeRef ref="d2"/></DayTypeAssignment>'
            '</ServiceCalendarFrame><TimetableFrame>'
            + _journey("j1", "planned", ["d1"], ["k1", "k2"])
            + _journey("j2", "planned", ["d1", "d2"], ["k1"])
            + _journey("j3", "cancellation", ["d1"], ["k1", "k2"])
            + '</TimetableFrame><ServiceFrame>'
            '<ServiceJourneyPattern id="sjp"><pointsInSequence>'
            '<StopPointInJourneyPattern id="k1"><ScheduledStopPointRef ref="p1"/></StopPointInJourneyPattern>'
            '<StopPointInJourneyPattern id="k2"><ScheduledStopPointRef ref="p2"/></StopPointInJourneyPattern>'
            '</pointsInSequence></ServiceJourneyPattern>'
            '</ServiceFrame></PublicationDelivery>'
        )
        self.assertEqual(read_netex(make_zip({"f.xml": timetable}))[1], {"p1": 7 / 4, "p2": 3 / 4})

    def test_read_netex_departures_skip_cancelled_journeys(self):
        def feed(alteration):
            return make_zip({"f.xml": (
                f'<PublicationDelivery {NETEX_NS}>'
                '<DayTypeAssignment id="a1"><Date>2027-01-04</Date><DayTypeRef ref="d1"/></DayTypeAssignment>'
                '<StopPointInJourneyPattern id="k1"><ScheduledStopPointRef ref="p1"/></StopPointInJourneyPattern>'
                + _journey("j1", "planned", ["d1"], ["k1"]) + _journey("j2", alteration, ["d1"], ["k1"])
                + '</PublicationDelivery>'
            )})
        self.assertEqual(read_netex(feed("planned"))[1], {"p1": 2.0})
        self.assertEqual(read_netex(feed("cancellation"))[1], {"p1": 1.0})

    def test_read_netex_departures_nordic_calendar(self):
        # 2027-01-04 is a Monday. d1: weekdays of two weeks, minus one Tuesday, plus one Sunday, 10 days.
        # d2 runs on one of them, so the feed runs on 10 days.
        timetable = (
            f'<PublicationDelivery {NETEX_NS}><ServiceCalendarFrame>'
            '<DayType id="d1"><properties><PropertyOfDay><DaysOfWeek>Monday Tuesday Wednesday</DaysOfWeek>'
            '</PropertyOfDay><PropertyOfDay><DaysOfWeek>Thursday Friday</DaysOfWeek></PropertyOfDay></properties>'
            '</DayType>'
            '<OperatingPeriod id="o1"><FromDate>2027-01-04T00:00:00</FromDate><ToDate>2027-01-17T00:00:00</ToDate>'
            '</OperatingPeriod>'
            '<DayTypeAssignment id="a1"><OperatingPeriodRef ref="o1"/><DayTypeRef ref="d1"/></DayTypeAssignment>'
            '<DayTypeAssignment id="a2"><Date>2027-01-05</Date><DayTypeRef ref="d1"/>'
            '<isAvailable>false</isAvailable></DayTypeAssignment>'
            '<DayTypeAssignment id="a3"><Date>2027-01-10</Date><DayTypeRef ref="d1"/></DayTypeAssignment>'
            '<DayTypeAssignment id="a4"><Date>2027-01-04</Date><DayTypeRef ref="d2"/></DayTypeAssignment>'
            '</ServiceCalendarFrame>'
            '<JourneyPattern id="jp"><pointsInSequence>'
            '<StopPointInJourneyPattern id="k1"><ScheduledStopPointRef ref="p1"/></StopPointInJourneyPattern>'
            '<StopPointInJourneyPattern id="k2"><ScheduledStopPointRef ref="p2"/></StopPointInJourneyPattern>'
            '</pointsInSequence></JourneyPattern>'
            '<ServiceJourney id="j1"><dayTypes><DayTypeRef ref="d1"/></dayTypes><passingTimes>'
            '<TimetabledPassingTime><StopPointInJourneyPatternRef ref="k1"/></TimetabledPassingTime>'
            '<TimetabledPassingTime><StopPointInJourneyPatternRef ref="k1"/></TimetabledPassingTime>'
            '</passingTimes></ServiceJourney>'
            '<ServiceJourney id="j2"><dayTypes><DayTypeRef ref="d2"/></dayTypes><passingTimes>'
            '<TimetabledPassingTime><StopPointInJourneyPatternRef ref="k2"/></TimetabledPassingTime>'
            '</passingTimes></ServiceJourney>'
            '</PublicationDelivery>'
        )
        stops, departures, _ = read_netex(make_zip({"f.xml": timetable}))
        self.assertEqual((stops, departures), ([], {"p1": 2.0, "p2": 1 / 10}))


if __name__ == "__main__":
    unittest.main()
