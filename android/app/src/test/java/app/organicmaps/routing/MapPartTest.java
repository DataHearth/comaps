package app.organicmaps.routing;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.Test;

public class MapPartTest
{
  @Test
  public void betweenTheBarAndThePanel()
  {
    final MapPart screen = new MapPart(0, 0, 1080, 2400);
    final MapPart bar = new MapPart(0, 0, 1080, 280);
    final MapPart panel = new MapPart(0, 1500, 1080, 2400);
    assertEquals(new MapPart(0, 280, 1080, 1500), screen.without(bar).without(panel));
    assertEquals(new MapPart(0, 280, 1080, 1500), screen.without(panel).without(bar));
  }

  @Test
  public void besideAPanel()
  {
    final MapPart screen = new MapPart(0, 0, 2400, 1080);
    assertEquals(new MapPart(900, 0, 2400, 1080), screen.without(new MapPart(0, 0, 900, 1080)));
    assertEquals(new MapPart(0, 0, 1500, 1080), screen.without(new MapPart(1500, 0, 2400, 1080)));
  }

  @Test
  public void theLargestPartAroundASheet()
  {
    final MapPart screen = new MapPart(0, 0, 2400, 1080);
    assertEquals(new MapPart(0, 0, 2400, 700), screen.without(new MapPart(600, 700, 1800, 1080)));
    assertEquals(new MapPart(1500, 0, 2400, 1080), screen.without(new MapPart(300, 100, 1500, 1080)));
  }

  @Test
  public void whatIsBesideTheMapCoversNothing()
  {
    final MapPart screen = new MapPart(0, 0, 1080, 2400);
    assertEquals(screen, screen.without(new MapPart(0, 2400, 1080, 3000)));
    assertEquals(screen, screen.without(new MapPart(-500, 0, 0, 2400)));
    assertEquals(screen, screen.without(new MapPart(0, 500, 1080, 500)));
  }

  @Test
  public void nothingIsLeft()
  {
    final MapPart screen = new MapPart(0, 0, 1080, 2400);
    assertIsEmpty(screen.without(new MapPart(-10, -10, 1090, 2410)));
    assertIsEmpty(screen.without(screen));
    assertIsEmpty(screen.without(screen).without(new MapPart(0, 1500, 1080, 2400)));
  }

  private static void assertIsEmpty(MapPart part)
  {
    assertTrue(part.toString(), part.left() <= part.right() && part.top() <= part.bottom());
    assertTrue(part.toString(), part.left() == part.right() || part.top() == part.bottom());
  }

  @Test
  public void contains()
  {
    final MapPart panel = new MapPart(0, 1500, 1080, 2400);
    assertTrue(new MapPart(0, 300, 1080, 2400).contains(panel));
    assertTrue(panel.contains(panel));
    assertFalse(new MapPart(0, 1501, 1080, 2400).contains(panel));
    assertFalse(new MapPart(0, 300, 1080, 2399).contains(panel));
    assertFalse(new MapPart(1, 300, 1080, 2400).contains(panel));
    assertFalse(new MapPart(0, 300, 1079, 2400).contains(panel));
  }
}
