package app.organicmaps.widget;

import static org.junit.Assert.assertEquals;

import org.junit.Test;

public class TransitAlertsViewTest
{
  @Test
  public void threeDisruptionsShowUntilExpanded()
  {
    assertEquals(2, TransitAlertsView.shownCount(2, false));
    assertEquals(3, TransitAlertsView.shownCount(3, false));
    assertEquals(3, TransitAlertsView.shownCount(5, false));
    assertEquals(5, TransitAlertsView.shownCount(5, true));
  }
}
