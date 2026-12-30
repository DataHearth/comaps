#pragma once

#include "geometry/rect2d.hpp"

#include <optional>

// Decides when the map moves to the journeys of a route, and to what: once for each route, since the user then looks at
// the map as they like.
class JourneyFraming
{
public:
  struct Frame
  {
    // In mercator.
    m2::RectD m_rect;
    // Where to put it, in pixels. nullopt: too little of the map is free, and the journey is shown as a route is.
    std::optional<m2::RectD> m_mapPart;
  };

  // The next answer moves the map, unless the user has already seen one for this route.
  void OnAsked();
  // What there is to show now. nullopt: nothing.
  void SetRect(std::optional<m2::RectD> const & rect);
  // What is free of the map around the journeys. It is not known before they are: does nothing without a rect.
  void SetMapPart(m2::RectD const & part);
  // The user knows what became of the question. What comes later is not its answer, and does not move the map. Unless
  // there was something to show, that the user still has not seen.
  void OnAnswered();
  // Something else than a Frame did it.
  void OnFramed();

  bool IsWanted() const { return m_isWanted; }
  // To be shown at once: the next call gives nothing. nullopt as long as the map part is not known.
  std::optional<Frame> TakeFrame();

private:
  // The user waits for an answer.
  bool m_isWanted = true;
  bool m_isFramed = false;
  // There was a rect since the last frame.
  bool m_isOwed = false;
  std::optional<m2::RectD> m_rect, m_mapPart;
};
