package app.organicmaps.routing;

import androidx.annotation.NonNull;

/// A rectangle of the screen, in pixels.
record MapPart(int left, int top, int right, int bottom)
{
  /// The largest of the four rectangles around what covers it, empty when it covers everything.
  @NonNull
  MapPart without(@NonNull MapPart covered)
  {
    if (Math.min(right, covered.right) <= Math.max(left, covered.left)
        || Math.min(bottom, covered.bottom) <= Math.max(top, covered.top))
      return this;
    MapPart largest = new MapPart(left, top, left, top);
    for (MapPart part :
         new MapPart[] {new MapPart(left, top, right, covered.top), new MapPart(left, covered.bottom, right, bottom),
                        new MapPart(left, top, covered.left, bottom), new MapPart(covered.right, top, right, bottom)})
      if (part.area() > largest.area())
        largest = part;
    return largest;
  }

  boolean contains(@NonNull MapPart other)
  {
    return left <= other.left && top <= other.top && right >= other.right && bottom >= other.bottom;
  }

  private long area()
  {
    return (long) Math.max(right - left, 0) * Math.max(bottom - top, 0);
  }
}
