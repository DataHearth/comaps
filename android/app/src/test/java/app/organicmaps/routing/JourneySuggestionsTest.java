package app.organicmaps.routing;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import app.organicmaps.MemoryPreferences;
import app.organicmaps.sdk.transit.JourneysView;
import app.organicmaps.sdk.transit.JourneysView.Journey;
import app.organicmaps.sdk.transit.StopBoard;
import app.organicmaps.sdk.transit.TransitJourneys;
import org.junit.Test;

public class JourneySuggestionsTest
{
  private static final String TOULOUSE = "France_Midi-Pyrenees_Haute-Garonne";
  private static final String ALBI = "France_Midi-Pyrenees_Tarn";

  private final MemoryPreferences mPrefs = new MemoryPreferences();
  private final JourneySuggestions mSuggestions = new JourneySuggestions(mPrefs);

  private static JourneysView view(int found, boolean hasTimetables, int journeyCount, String... maps)
  {
    return view(found, hasTimetables, journeyCount, new StopBoard.Expired[0], maps);
  }

  private static JourneysView view(int found, boolean hasTimetables, int journeyCount, StopBoard.Expired[] expired,
                                   String... maps)
  {
    final Journey[] journeys = new Journey[journeyCount];
    for (int i = 0; i < journeyCount; ++i)
      journeys[i] = new Journey(1000, 2000, JourneysView.BREAK_NONE, new JourneysView.Step[0], new StopBoard.Alert[0]);
    return new JourneysView(JourneysView.STATUS_READY, found, hasTimetables, TransitJourneys.KIND_NOW, 0, journeys, 0,
                            false, null, false, 0, expired, maps, false, 0);
  }

  private static JourneysView journeys(String... maps)
  {
    return view(JourneysView.STATUS_READY, true, 3, maps);
  }

  @Test
  public void mapOfTheStartComesFirst()
  {
    assertNull(mSuggestions.mapToSuggest(journeys()));
    assertEquals(ALBI, mSuggestions.mapToSuggest(journeys(ALBI, TOULOUSE)));
  }

  @Test
  public void closedForOneMapOnly()
  {
    mSuggestions.close(TOULOUSE);
    assertNull(mSuggestions.mapToSuggest(journeys(TOULOUSE)));
    assertEquals(ALBI, mSuggestions.mapToSuggest(journeys(TOULOUSE, ALBI)));
    assertEquals(ALBI, mSuggestions.mapToSuggest(journeys(ALBI)));
  }

  @Test
  public void closedForGood()
  {
    mSuggestions.close(TOULOUSE);
    final JourneySuggestions later = new JourneySuggestions(mPrefs);
    assertNull(later.mapToSuggest(journeys(TOULOUSE)));
    later.close(ALBI);
    assertNull(new JourneySuggestions(mPrefs).mapToSuggest(journeys(TOULOUSE, ALBI)));
  }

  @Test
  public void closedMapComesBackWithoutTimetables()
  {
    mSuggestions.close(TOULOUSE);
    assertEquals(TOULOUSE, mSuggestions.mapToSuggest(view(JourneysView.STATUS_NO_TIMETABLE, false, 0, TOULOUSE)));
    assertEquals(TOULOUSE, mSuggestions.mapToSuggest(view(JourneysView.STATUS_NO_JOURNEY, false, 0, TOULOUSE)));
    assertNull("still closed next to journeys", mSuggestions.mapToSuggest(journeys(TOULOUSE)));
  }

  @Test
  public void closedNextToJourneysOnly()
  {
    assertTrue(JourneySuggestions.canClose(journeys(TOULOUSE)));
    assertTrue("no journey now, but timetables",
               JourneySuggestions.canClose(view(JourneysView.STATUS_NO_JOURNEY, true, 0, TOULOUSE)));
    assertFalse(JourneySuggestions.canClose(view(JourneysView.STATUS_NO_TIMETABLE, false, 0, TOULOUSE)));
    assertFalse("the route without timetables was not found either",
                JourneySuggestions.canClose(view(JourneysView.STATUS_NO_JOURNEY, false, 0, TOULOUSE)));
    assertTrue("the journey that the user selected is still there",
               JourneySuggestions.canClose(view(JourneysView.STATUS_NO_TIMETABLE, false, 1, TOULOUSE)));
  }

  @Test
  public void expiredNetworkComesFirst()
  {
    final StopBoard.Expired tisseo = new StopBoard.Expired("tisseo", "Tisséo", 20000);
    final StopBoard.Expired[] expired = {tisseo, new StopBoard.Expired("lio", "liO", 20001)};
    assertEquals(new JourneySuggestions.Expired(tisseo),
                 mSuggestions.notice(view(JourneysView.STATUS_READY, true, 3, expired, TOULOUSE)));
    assertEquals(new JourneySuggestions.Expired(tisseo),
                 mSuggestions.notice(view(JourneysView.STATUS_NO_TIMETABLE, false, 0, expired)));
  }

  private String nameInTheNotice(String name)
  {
    final StopBoard.Expired[] expired = {new StopBoard.Expired("id", name, 20000)};
    final JourneySuggestions.Notice notice = mSuggestions.notice(view(JourneysView.STATUS_READY, true, 3, expired));
    final StopBoard.Expired network = ((JourneySuggestions.Expired) notice).network();
    assertEquals("id", network.networkId());
    assertEquals(20000, network.validToDays());
    return network.networkName();
  }

  // The date and the error of the update come after the name.
  @Test
  public void nameOfTheExpiredNetworkIsBounded()
  {
    assertEquals("a".repeat(40), nameInTheNotice("a".repeat(40)));
    assertEquals("a".repeat(39) + "…", nameInTheNotice("a".repeat(41)));
    assertEquals("no space before the ellipsis", "a".repeat(38) + "…", nameInTheNotice("a".repeat(38) + " bcd"));
    assertEquals("no half of a character", "🚋".repeat(39) + "…", nameInTheNotice("🚋".repeat(250)));
    assertEquals("one line", "Porto Vecchiais Europe/Paris",
                 nameInTheNotice(" Porto Vecchiais\t\n\u2028Europe/Paris\n"));
    assertEquals("", nameInTheNotice(""));
  }

  @Test
  public void mapToSuggestElse()
  {
    assertEquals(new JourneySuggestions.Suggestion(ALBI, true), mSuggestions.notice(journeys(ALBI, TOULOUSE)));
    assertEquals(new JourneySuggestions.Suggestion(TOULOUSE, false),
                 mSuggestions.notice(view(JourneysView.STATUS_NO_TIMETABLE, false, 0, TOULOUSE)));
    assertNull(mSuggestions.notice(journeys()));
    mSuggestions.close(TOULOUSE);
    assertNull(mSuggestions.notice(journeys(TOULOUSE)));
  }

  // The maps are known before the timetables near the ends are.
  @Test
  public void nothingBeforeAnAnswer()
  {
    assertNull(mSuggestions.notice(view(JourneysView.STATUS_IDLE, false, 0, TOULOUSE)));
  }
}
