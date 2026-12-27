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
    final Journey[] journeys = new Journey[journeyCount];
    for (int i = 0; i < journeyCount; ++i)
      journeys[i] = new Journey(1000, 2000, JourneysView.BREAK_NONE, new JourneysView.Step[0], new StopBoard.Alert[0]);
    return new JourneysView(JourneysView.STATUS_READY, found, hasTimetables, TransitJourneys.KIND_NOW, 0, journeys, 0,
                            false, null, false, 0, new StopBoard.Expired[0], maps, false, 0);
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
}
