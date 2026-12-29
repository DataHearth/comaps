package app.organicmaps.routing;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import app.organicmaps.sdk.transit.JourneysView;
import app.organicmaps.sdk.transit.JourneysView.Journey;
import app.organicmaps.sdk.transit.JourneysView.Ride;
import app.organicmaps.sdk.transit.JourneysView.Step;
import app.organicmaps.sdk.transit.JourneysView.Walk;
import app.organicmaps.sdk.transit.StopBoard;
import app.organicmaps.sdk.transit.TransitJourneys;
import java.text.DateFormat;
import java.text.SimpleDateFormat;
import java.time.LocalDate;
import java.time.LocalTime;
import java.time.ZoneId;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.TimeZone;
import org.junit.Before;
import org.junit.Test;

public class JourneyFormatterTest
{
  // UTC+1 in winter.
  private static final ZoneId ZONE = ZoneId.of("Europe/Paris");
  private static final LocalDate TODAY = LocalDate.of(2026, 12, 28);
  private static final int METRO_YELLOW = 0xFFFFCD00;
  private static final int BLACK = 0xFF000000;

  private JourneyFormatter mFormatter;

  @Before
  public void setUp()
  {
    mFormatter = formatter(false);
  }

  private static JourneyFormatter formatter(boolean rtl)
  {
    final JourneyFormatter.Texts texts =
        new JourneyFormatter.Texts("min", "h", "Demain", "marche %s", "Pas de trajet avant %s", "Temps réel",
                                   "De %1$s à %2$s, %3$s", "Marcher %1$s (%2$s)", "%1$s → direction %2$s",
                                   "Descendre à %s", "Descendre", "Arrivée", "Correspondance manquée", "Course annulée",
                                   stops -> stops == 1 ? "1 arrêt" : stops + " arrêts", meters -> meters + " m");
    return new JourneyFormatter(texts, format("HH:mm"), format("EEE d MMM"), rtl);
  }

  private static DateFormat format(String pattern)
  {
    final DateFormat format = new SimpleDateFormat(pattern, Locale.FRENCH);
    format.setTimeZone(TimeZone.getTimeZone(ZONE));
    return format;
  }

  private static long at(LocalDate day, String time)
  {
    return day.atTime(LocalTime.parse(time)).atZone(ZONE).toEpochSecond();
  }

  private static long at(String time)
  {
    return at(TODAY, time);
  }

  private static Ride ride(String shortName, String longName, long departure, long scheduled, boolean realtime,
                           boolean approximate)
  {
    return new Ride("tisseo", shortName, longName, METRO_YELLOW, BLACK, "Ramonville", "Jean Jaurès", "Université", 5,
                    departure, scheduled, departure + 540, scheduled + 540, realtime, false, approximate, false,
                    JourneysView.BREAK_NONE);
  }

  private static Ride ride(String line, String headsign, String from, String to, int stops, String departure,
                           String arrival, boolean realtime)
  {
    return new Ride("tisseo", line, "", METRO_YELLOW, BLACK, headsign, from, to, stops, at(departure), at(departure),
                    at(arrival), at(arrival), realtime, false, false, false, JourneysView.BREAK_NONE);
  }

  private static Ride arriving(String time, String scheduled, boolean realtime, boolean approximate)
  {
    return new Ride("tisseo", "B", "", METRO_YELLOW, BLACK, "Ramonville", "Jean Jaurès", "Université", 5, at("14:12"),
                    at("14:12"), at(time), at(scheduled), false, realtime, false, approximate, JourneysView.BREAK_NONE);
  }

  private static Ride scheduled(String line, String time)
  {
    return ride(line, "", at(time), at(time), false, false);
  }

  private static Ride estimated(String line, String time, String scheduled)
  {
    return ride(line, "", at(time), at(scheduled), true, false);
  }

  private static Ride broken(int breakKind, Ride ride)
  {
    return new Ride(ride.networkId(), ride.shortName(), ride.longName(), ride.color(), ride.textColor(),
                    ride.headsign(), ride.from(), ride.to(), ride.stops(), ride.departureUtc(),
                    ride.scheduledDepartureUtc(), ride.arrivalUtc(), ride.scheduledArrivalUtc(),
                    ride.realtimeDeparture(), ride.realtimeArrival(), ride.approximateDeparture(),
                    ride.approximateArrival(), breakKind);
  }

  private static Walk walk(int minutes)
  {
    return new Walk(minutes, minutes * 70, false);
  }

  private static Journey journey(String departure, String arrival, Step... steps)
  {
    return journey(at(departure), at(arrival), steps);
  }

  private static Journey journey(long departure, long arrival, Step... steps)
  {
    return new Journey(departure, arrival, JourneysView.BREAK_NONE, steps, new StopBoard.Alert[0]);
  }

  private static Journey broken(int breakKind, String departure, String arrival, Step... steps)
  {
    return new Journey(at(departure), at(arrival), breakKind, steps, new StopBoard.Alert[0]);
  }

  private static JourneysView view(int kind, String asked, Journey... journeys)
  {
    return view(kind, at(asked), journeys);
  }

  private static JourneysView view(int kind, long asked, Journey... journeys)
  {
    return new JourneysView(JourneysView.STATUS_READY, JourneysView.STATUS_READY, true, kind, asked, journeys, 0, false,
                            null, journeys.length > 0, 0, new StopBoard.Expired[0], new String[0], false, 0);
  }

  private JourneyFormatter.Row row(Journey journey)
  {
    return mFormatter.row(journey, at("14:00"));
  }

  // As the panel puts the pieces side by side.
  private static String text(JourneyFormatter.Row row)
  {
    final List<String> texts = new ArrayList<>();
    for (JourneyFormatter.Piece piece : row.pieces())
    {
      if (piece instanceof JourneyFormatter.RidePiece ride)
        texts.add("[" + ride.line() + "] " + ride.time() + (ride.realtime() ? " ●" : ""));
      else if (piece instanceof JourneyFormatter.WalkPiece walk)
        texts.add(walk.text());
    }
    return String.join(" · ", texts);
  }

  // As the detail shows them, a string for each line of text.
  private List<String> steps(Journey journey)
  {
    final List<String> lines = new ArrayList<>();
    for (JourneyFormatter.StepRow step : mFormatter.steps(journey, at("14:00")))
    {
      lines.add(step.time() + (step.realtime() ? " ●" : "") + "  "
                + (step.line().isEmpty() ? "" : "[" + step.line() + "] ") + step.text());
      if (!step.note().isEmpty())
        lines.add("       " + step.note());
    }
    return lines;
  }

  @Test
  public void endsAndDuration()
  {
    final JourneyFormatter.Row row = row(journey("14:07", "14:41"));
    assertEquals("14:07 → 14:41", row.ends());
    assertEquals("34 min", row.duration());
  }

  @Test
  public void durationOverAnHour()
  {
    assertEquals("1 h 05 min", row(journey("14:07", "15:12")).duration());
    assertEquals("1 h 00 min", row(journey("14:07", "15:07")).duration());
    assertEquals("59 min", row(journey("14:07", "15:06")).duration());
    assertEquals("10 h 30 min", row(journey("08:00", "18:30")).duration());
  }

  @Test
  public void durationIsThatOfTheTimesShown()
  {
    final JourneyFormatter.Row row = row(journey(at("14:07") + 50, at("14:41") + 10));
    assertEquals("14:07 → 14:41", row.ends());
    assertEquals("34 min", row.duration());
  }

  @Test
  public void arrowOfARightToLeftScreen()
  {
    assertEquals("14:07 ← 14:41", formatter(true).row(journey("14:07", "14:41"), at("14:00")).ends());
  }

  @Test
  public void timePublishedByNobody()
  {
    assertEquals("[41] ~14:12",
                 text(row(journey("14:07", "14:41", ride("41", "", at("14:12"), at("14:12"), false, true)))));
  }

  @Test
  public void estimateIsNotApproximate()
  {
    assertEquals("[41] 14:12 ●",
                 text(row(journey("14:07", "14:41", ride("41", "", at("14:12"), at("14:12"), true, true)))));
  }

  @Test
  public void delayAndAdvance()
  {
    assertEquals("[B] 14:14 (+2) ●", text(row(journey("14:07", "14:41", estimated("B", "14:14", "14:12")))));
    assertEquals("[B] 14:10 (\u22122) ●", text(row(journey("14:07", "14:41", estimated("B", "14:10", "14:12")))));
  }

  @Test
  public void otherDays()
  {
    final LocalDate tomorrow = TODAY.plusDays(1);
    final Journey early = journey(at(tomorrow, "06:12"), at(tomorrow, "06:40"));
    assertEquals("Demain 06:12 → 06:40", row(early).ends());
    final Journey overnight = journey(at("23:50"), at(tomorrow, "00:20"));
    assertEquals("De demain 06:12 à 06:40, 28 min", row(early).spoken());
    assertEquals("23:50 → demain 00:20", row(overnight).ends());
    assertEquals("30 min", row(overnight).duration());
    assertEquals("De 23:50 à demain 00:20, 30 min", row(overnight).spoken());
    final Journey late = journey(at(TODAY.plusDays(2), "06:12"), at(TODAY.plusDays(2), "06:40"));
    assertEquals("mer. 30 déc. 06:12 → 06:40", row(late).ends());
    assertEquals("Demain 06:12", mFormatter.time(at(tomorrow, "06:12"), at("14:00")));
    assertEquals("16:40", mFormatter.time(at("16:40"), at("14:00")));
  }

  @Test
  public void arrivalOnAnotherDayThanTheDeparture()
  {
    final LocalDate tomorrow = TODAY.plusDays(1);
    final LocalDate later = TODAY.plusDays(2);
    assertEquals("Demain 23:50 → mer. 30 déc. 00:20", row(journey(at(tomorrow, "23:50"), at(later, "00:20"))).ends());
    assertEquals("13:26 → mer. 30 déc. 09:13", row(journey(at("13:26"), at(later, "09:13"))).ends());
    // It left yesterday: a time alone would be of the same day.
    assertEquals("dim. 27 déc. 23:50 → lun. 28 déc. 00:20",
                 mFormatter.row(journey(at(TODAY.minusDays(1), "23:50"), at("00:20")), at("00:05")).ends());
  }

  @Test
  public void otherDaysAroundAClockChange()
  {
    // 25 hours long.
    final LocalDate change = LocalDate.of(2026, 10, 25);
    assertEquals("23:30", mFormatter.time(at(change, "23:30"), at(change, "00:10")));
    assertEquals("Demain 00:10", mFormatter.time(at(change.plusDays(1), "00:10"), at(change, "00:10")));
    // 23 hours long.
    final LocalDate spring = LocalDate.of(2027, 3, 28);
    assertEquals("Demain 00:10", mFormatter.time(at(spring.plusDays(1), "00:10"), at(spring, "00:10")));
  }

  @Test
  public void firstDepartureFarFromTheTimeAsked()
  {
    assertEquals(
        "Pas de trajet avant 16:41",
        mFormatter.noneBefore(view(TransitJourneys.KIND_NOW, "14:40", journey("16:41", "17:00")), at("14:40")));
    assertNull(mFormatter.noneBefore(view(TransitJourneys.KIND_NOW, "14:40", journey("16:40", "17:00")), at("14:40")));
    assertEquals(
        "Pas de trajet avant 16:41",
        mFormatter.noneBefore(view(TransitJourneys.KIND_DEPART, "14:40", journey("16:41", "17:00")), at("09:00")));
    assertNull(
        mFormatter.noneBefore(view(TransitJourneys.KIND_ARRIVE, "14:40", journey("16:41", "17:00")), at("09:00")));
    assertNull(mFormatter.noneBefore(view(TransitJourneys.KIND_NOW, "14:40"), at("14:40")));
  }

  @Test
  public void firstDepartureTomorrow()
  {
    final Journey early = journey(at(TODAY.plusDays(1), "06:12"), at(TODAY.plusDays(1), "06:40"));
    assertEquals("Pas de trajet avant demain 06:12",
                 mFormatter.noneBefore(view(TransitJourneys.KIND_NOW, "22:00", early), at("22:00")));
  }

  @Test
  public void firstDepartureAfterASelectedJourneyThatLeavesBeforeTheTimeAsked()
  {
    final Journey selected = journey("14:18", "14:43");
    final LocalDate tomorrow = TODAY.plusDays(1);
    final Journey first = journey(at(tomorrow, "05:18"), at(tomorrow, "05:40"));
    final Journey second = journey(at(tomorrow, "05:28"), at(tomorrow, "05:50"));
    assertEquals("Pas de trajet avant demain 05:18",
                 mFormatter.noneBefore(
                     view(TransitJourneys.KIND_DEPART, at(tomorrow, "02:00"), selected, first, second), at("14:19")));
    assertNull(mFormatter.noneBefore(view(TransitJourneys.KIND_DEPART, at(tomorrow, "05:00"), selected, first, second),
                                     at("14:19")));
    // It has left, and goes on.
    assertEquals("Pas de trajet avant 16:45",
                 mFormatter.noneBefore(view(TransitJourneys.KIND_NOW, "14:40", selected, journey("16:45", "17:00")),
                                       at("14:40")));
    assertNull(mFormatter.noneBefore(view(TransitJourneys.KIND_NOW, "14:40", selected), at("14:40")));
  }

  @Test
  public void firstDepartureOnAnEnglishDate()
  {
    final JourneyFormatter.Texts texts =
        new JourneyFormatter.Texts("min", "h", "Tomorrow", "walk %s", "No journey before %s", "Real time", "", "", "",
                                   "", "", "", "", "", stops -> "", meters -> "");
    final DateFormat day = new SimpleDateFormat("EEE d MMM", Locale.ENGLISH);
    day.setTimeZone(TimeZone.getTimeZone(ZONE));
    final JourneyFormatter english = new JourneyFormatter(texts, format("HH:mm"), day, false);
    final LocalDate later = TODAY.plusDays(2);
    final Journey first = journey(at(later, "06:12"), at(later, "06:40"));
    final JourneysView view = view(TransitJourneys.KIND_NOW, "22:00", first);
    assertEquals("No journey before Wed 30 Dec 06:12", english.noneBefore(view, at("22:00")));
    assertEquals("No journey before tomorrow 06:12", english.noneBefore(view, at(TODAY.plusDays(1), "22:00")));
  }

  @Test
  public void firstDepartureAfterABrokenJourney()
  {
    final Journey broken = broken(JourneysView.BREAK_CANCELLED, "14:50", "15:10");
    assertEquals(
        "Pas de trajet avant 16:45",
        mFormatter.noneBefore(view(TransitJourneys.KIND_NOW, "14:40", broken, journey("16:45", "17:00")), at("14:40")));
    assertNull(mFormatter.noneBefore(view(TransitJourneys.KIND_NOW, "14:40", broken), at("14:40")));
  }

  @Test
  public void summary()
  {
    final Journey journey = journey("14:07", "14:41", walk(4), estimated("B", "14:12", "14:12"), walk(0),
                                    scheduled("41", "14:27"), walk(3));
    assertEquals("marche 4 · [B] 14:12 ● · [41] 14:27 · marche 3", text(row(journey)));
    final JourneyFormatter.RidePiece metro = (JourneyFormatter.RidePiece) row(journey).pieces().get(1);
    assertEquals(METRO_YELLOW, metro.color());
    assertEquals(BLACK, metro.textColor());
  }

  @Test
  public void walkOfLessThanAMinuteIsLeftOut()
  {
    assertEquals("[B] 14:12", text(row(journey("14:11", "14:41", walk(0), scheduled("B", "14:12"), walk(0)))));
  }

  @Test
  public void estimatedWalk()
  {
    assertEquals("marche ~4 · [B] 14:12",
                 text(row(journey("14:07", "14:41", new Walk(4, 280, true), scheduled("B", "14:12")))));
  }

  @Test
  public void lineWithoutShortName()
  {
    assertEquals(
        "[Toulouse - Albi] 14:12",
        text(row(journey("14:07", "14:41", ride("", "Toulouse - Albi", at("14:12"), at("14:12"), false, false)))));
  }

  @Test
  public void walkOnly()
  {
    assertEquals("22 min", mFormatter.duration(walk(22)));
    assertEquals("1 h 05 min", mFormatter.duration(walk(65)));
    assertEquals("1 min", mFormatter.duration(walk(0)));
  }

  @Test
  public void spoken()
  {
    final Journey journey =
        journey("14:07", "14:41", walk(4), estimated("B", "14:14", "14:12"), scheduled("41", "14:27"));
    assertEquals("De 14:07 à 14:41, 34 min, marche 4 min, B 14:14 (+2) Temps réel, 41 14:27", row(journey).spoken());
  }

  @Test
  public void spokenRideOnAnotherDayThanTheDeparture()
  {
    final LocalDate tomorrow = TODAY.plusDays(1);
    final Ride night = ride("N1", "", at(tomorrow, "00:17"), at(tomorrow, "00:15"), true, false);
    final Ride later = ride("41", "", at(tomorrow, "06:10"), at(tomorrow, "06:10"), false, true);
    final JourneyFormatter.Row row =
        row(journey(at("23:35"), at(tomorrow, "06:30"), scheduled("B", "23:40"), night, later));
    assertEquals("De 23:35 à demain 06:30, 6 h 55 min, B 23:40, N1 demain 00:17 (+2) Temps réel, 41 demain ~06:10",
                 row.spoken());
    assertEquals("[B] 23:40 · [N1] 00:17 (+2) ● · [41] ~06:10", text(row));

    // Only the departure says the day that all of them have.
    final Journey early = journey(at(tomorrow, "06:00"), at(tomorrow, "06:30"), later);
    assertEquals("De demain 06:00 à 06:30, 30 min, 41 ~06:10", row(early).spoken());
  }

  @Test
  public void brokenJourneySaysWhy()
  {
    final Step[] steps = {walk(4), scheduled("B", "14:12")};
    final JourneyFormatter.Row missed = row(broken(JourneysView.BREAK_MISSED_CONNECTION, "14:07", "14:41", steps));
    assertEquals("Correspondance manquée", missed.broken());
    assertEquals("Correspondance manquée, De 14:07 à 14:41, 34 min, marche 4 min, B 14:12", missed.spoken());
    assertEquals("14:07 → 14:41", missed.ends());
    final JourneyFormatter.Row cancelled = row(broken(JourneysView.BREAK_CANCELLED, "14:07", "14:41", steps));
    assertEquals("Course annulée", cancelled.broken());
    assertEquals("Course annulée, De 14:07 à 14:41, 34 min, marche 4 min, B 14:12", cancelled.spoken());
    assertEquals("", row(journey("14:07", "14:41", steps)).broken());
  }

  @Test
  public void onlyTheRideConcernedIsBroken()
  {
    final Journey journey = broken(JourneysView.BREAK_CANCELLED, "14:07", "14:41", scheduled("B", "14:12"),
                                   broken(JourneysView.BREAK_CANCELLED, scheduled("41", "14:27")),
                                   broken(JourneysView.BREAK_MISSED_CONNECTION, scheduled("42", "14:33")));
    final JourneyFormatter.Row row = row(journey);
    final List<Boolean> pieces = new ArrayList<>();
    for (JourneyFormatter.Piece piece : row.pieces())
      pieces.add(((JourneyFormatter.RidePiece) piece).broken());
    assertEquals(List.of(false, true, true), pieces);
    assertEquals("Course annulée, De 14:07 à 14:41, 34 min, B 14:12, 41 14:27 Course annulée, "
                     + "42 14:33 Correspondance manquée",
                 row.spoken());

    final List<String> broken = new ArrayList<>();
    final List<JourneyFormatter.StepRow> steps = mFormatter.steps(journey, at("14:00"));
    for (JourneyFormatter.StepRow step : steps)
      broken.add(step.broken());
    assertEquals(List.of("", "", "Course annulée", "", "Correspondance manquée", "", ""), broken);
    assertEquals("14:27, 41, Course annulée, Jean Jaurès, direction Ramonville, 5 arrêts, 9 min",
                 steps.get(2).spoken());
  }

  @Test
  public void stepsOfAJourney()
  {
    final Journey journey =
        journey("14:07", "14:41", new Walk(4, 280, false),
                ride("B", "Ramonville", "Jean Jaurès", "Université Paul Sabatier", 5, "14:12", "14:21", true),
                new Walk(3, 190, false),
                ride("41", "Lespinet", "Faculté de Pharmacie", "Montaudran", 7, "14:27", "14:38", false),
                new Walk(3, 210, false));
    assertEquals(List.of("14:07  Marcher 4 min (280 m)", //
                         "14:12 ●  [B] Jean Jaurès → direction Ramonville", //
                         "       5 arrêts, 9 min", //
                         "14:21  Descendre à Université Paul Sabatier", //
                         "       Marcher 3 min (190 m)", //
                         "14:27  [41] Faculté de Pharmacie → direction Lespinet", //
                         "       7 arrêts, 11 min", //
                         "14:38  Descendre à Montaudran", //
                         "       Marcher 3 min (210 m)", //
                         "14:41  Arrivée"),
                 steps(journey));
    final JourneyFormatter.StepRow metro = mFormatter.steps(journey, at("14:00")).get(1);
    assertEquals(METRO_YELLOW, metro.color());
    assertEquals(BLACK, metro.textColor());
  }

  @Test
  public void stepsWithoutAWalk()
  {
    final Journey journey =
        journey("14:11", "14:22", walk(0), ride("B", "Ramonville", "Jean Jaurès", "Palais", 1, "14:12", "14:13", false),
                walk(0), ride("B", "Borderouge", "Palais", "Carmes", 1, "14:20", "14:22", false), walk(0));
    assertEquals(List.of("14:12  [B] Jean Jaurès → direction Ramonville", //
                         "       1 arrêt, 1 min", //
                         "14:13  Descendre à Palais", //
                         "14:20  [B] Palais → direction Borderouge", //
                         "       1 arrêt, 2 min", //
                         "14:22  Descendre à Carmes", //
                         "14:22  Arrivée"),
                 steps(journey));
  }

  @Test
  public void stepsAfterMidnight()
  {
    final LocalDate tomorrow = TODAY.plusDays(1);
    final Ride evening = ride("B", "Ramonville", "Jean Jaurès", "Palais", 5, "23:40", "23:50", false);
    final Ride night = new Ride("tisseo", "N1", "", METRO_YELLOW, BLACK, "Gare", "Palais", "Carmes", 3,
                                at(tomorrow, "00:10"), at(tomorrow, "00:09"), at(tomorrow, "00:20"),
                                at(tomorrow, "00:20"), true, false, false, true, JourneysView.BREAK_NONE);
    final Journey journey = journey(at("23:35"), at(tomorrow, "00:24"), evening, night);
    assertEquals(List.of("23:40  [B] Jean Jaurès → direction Ramonville", //
                         "       5 arrêts, 10 min", //
                         "23:50  Descendre à Palais", //
                         "Demain 00:10 (+1) ●  [N1] Palais → direction Gare", //
                         "       3 arrêts, 10 min", //
                         "Demain ~00:20  Descendre à Carmes", //
                         "Demain 00:24  Arrivée"),
                 steps(journey));
    final List<JourneyFormatter.StepRow> rows = mFormatter.steps(journey, at("14:00"));
    assertEquals("Demain 00:24, Arrivée", rows.get(rows.size() - 1).spoken());
  }

  @Test
  public void stepOfAnEstimatedWalk()
  {
    final List<String> steps = steps(journey("14:07", "14:41", new Walk(4, 280, true),
                                             arriving("14:21", "14:21", false, false), new Walk(65, 4500, true)));
    assertEquals("14:07  Marcher ~4 min (280 m)", steps.get(0));
    assertEquals("       Marcher ~1 h 05 min (4500 m)", steps.get(4));
  }

  @Test
  public void stepsInRealTime()
  {
    final List<String> late = steps(journey("14:07", "14:41", estimated("B", "14:14", "14:12")));
    assertEquals("14:14 (+2) ●  [B] Jean Jaurès → direction Ramonville", late.get(0));
    assertEquals("14:24 (+3) ●  Descendre à Université",
                 steps(journey("14:07", "14:41", arriving("14:24", "14:21", true, true))).get(2));
  }

  @Test
  public void stepsAtTimesPublishedByNobody()
  {
    final Ride ride = ride("41", "", at("14:12"), at("14:12"), false, true);
    assertEquals("~14:12  [41] Jean Jaurès → direction Ramonville", steps(journey("14:07", "14:41", ride)).get(0));
    assertEquals("~14:21  Descendre à Université",
                 steps(journey("14:07", "14:41", arriving("14:21", "14:21", false, true))).get(2));
  }

  @Test
  public void stepsWithNamesMissing()
  {
    assertEquals("14:12  [B] Jean Jaurès",
                 steps(journey("14:07", "14:41", ride("B", "", "Jean Jaurès", "", 1, "14:12", "14:13", false))).get(0));
    assertEquals("14:12  [B] → direction Ramonville",
                 steps(journey("14:07", "14:41", ride("B", "Ramonville", "", "", 1, "14:12", "14:13", false))).get(0));
    assertEquals("14:13  Descendre",
                 steps(journey("14:07", "14:41", ride("B", "Ramonville", "", " ", 1, "14:12", "14:13", false))).get(2));
    assertEquals(
        "14:12  [Toulouse - Albi] Jean Jaurès → direction Ramonville",
        steps(journey("14:07", "14:41", ride("", "Toulouse - Albi", at("14:12"), at("14:12"), false, false))).get(0));
  }

  @Test
  public void spokenSteps()
  {
    final List<JourneyFormatter.StepRow> steps =
        mFormatter.steps(journey("14:07", "14:41", walk(4), estimated("B", "14:14", "14:12"), walk(3)), at("14:00"));
    assertEquals("14:07, Marcher 4 min (280 m)", steps.get(0).spoken());
    assertEquals("14:14 (+2) Temps réel, B, Jean Jaurès, direction Ramonville, 5 arrêts, 9 min", steps.get(1).spoken());
    assertEquals("14:23, Descendre à Université, Marcher 3 min (210 m)", steps.get(2).spoken());
    assertEquals("14:41, Arrivée", steps.get(3).spoken());
  }

  @Test
  public void sameTextsMakeEqualRows()
  {
    final Journey journey = journey("14:07", "14:41", walk(4), estimated("B", "14:12", "14:12"));
    assertEquals(row(journey), mFormatter.row(journey, at("14:01")));
    assertTrue(!row(journey).equals(row(journey("14:07", "14:41", walk(4), estimated("B", "14:14", "14:12")))));
  }
}
