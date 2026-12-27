package app.organicmaps.routing;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import app.organicmaps.sdk.transit.JourneysView;
import app.organicmaps.sdk.transit.JourneysView.Journey;
import app.organicmaps.sdk.transit.JourneysView.Ride;
import app.organicmaps.sdk.transit.JourneysView.Step;
import app.organicmaps.sdk.transit.JourneysView.Walk;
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
    final JourneyFormatter.Texts texts = new JourneyFormatter.Texts(
        "min", "h", "Demain", "marche %s", "Pas de trajet avant %s", "Temps réel", "De %1$s à %2$s, %3$s");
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
                    departure, scheduled, departure + 540, realtime, approximate, false);
  }

  private static Ride scheduled(String line, String time)
  {
    return ride(line, "", at(time), at(time), false, false);
  }

  private static Ride estimated(String line, String time, String scheduled)
  {
    return ride(line, "", at(time), at(scheduled), true, false);
  }

  private static Walk walk(int minutes)
  {
    return new Walk(minutes, minutes * 70, false);
  }

  private static Journey journey(String departure, String arrival, Step... steps)
  {
    return new Journey(at(departure), at(arrival), steps);
  }

  private static JourneysView view(int kind, String asked, Journey... journeys)
  {
    return new JourneysView(JourneysView.STATUS_READY, JourneysView.STATUS_READY, kind, at(asked), journeys, 0, null,
                            journeys.length > 0);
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
    final JourneyFormatter.Row row = row(new Journey(at("14:07") + 50, at("14:41") + 10, new Step[0]));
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
    final Journey early = new Journey(at(tomorrow, "06:12"), at(tomorrow, "06:40"), new Step[0]);
    assertEquals("Demain 06:12 → 06:40", row(early).ends());
    final Journey overnight = new Journey(at("23:50"), at(tomorrow, "00:20"), new Step[0]);
    assertEquals("23:50 → 00:20", row(overnight).ends());
    assertEquals("30 min", row(overnight).duration());
    final Journey late = new Journey(at(TODAY.plusDays(2), "06:12"), at(TODAY.plusDays(2), "06:40"), new Step[0]);
    assertEquals("mer. 30 déc. 06:12 → 06:40", row(late).ends());
    assertEquals("Demain 06:12", mFormatter.time(at(tomorrow, "06:12"), at("14:00")));
    assertEquals("16:40", mFormatter.time(at("16:40"), at("14:00")));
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
    final Journey early = new Journey(at(TODAY.plusDays(1), "06:12"), at(TODAY.plusDays(1), "06:40"), new Step[0]);
    assertEquals("Pas de trajet avant demain 06:12",
                 mFormatter.noneBefore(view(TransitJourneys.KIND_NOW, "22:00", early), at("22:00")));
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
  public void sameTextsMakeEqualRows()
  {
    final Journey journey = journey("14:07", "14:41", walk(4), estimated("B", "14:12", "14:12"));
    assertEquals(row(journey), mFormatter.row(journey, at("14:01")));
    assertTrue(!row(journey).equals(row(journey("14:07", "14:41", walk(4), estimated("B", "14:14", "14:12")))));
  }
}
