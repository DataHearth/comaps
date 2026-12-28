#include "map/transit/journey_framing.hpp"

namespace
{
double constexpr kMinPartSizePx = 100.0;
}  // namespace

void JourneyFraming::OnAsked()
{
  m_isWanted = m_isWanted || !m_isFramed;
}

void JourneyFraming::SetRect(std::optional<m2::RectD> const & rect)
{
  if (!m_isWanted)
    return;
  m_rect = rect;
  if (rect)
    m_isOwed = true;
  else
    m_mapPart.reset();
}

void JourneyFraming::SetMapPart(m2::RectD const & part)
{
  if (m_rect)
    m_mapPart = part;
}

void JourneyFraming::OnAnswered()
{
  m_isWanted = m_isWanted && m_isOwed;
}

void JourneyFraming::OnFramed()
{
  m_isWanted = m_isOwed = false;
  m_isFramed = true;
  m_rect.reset();
  m_mapPart.reset();
}

std::optional<JourneyFraming::Frame> JourneyFraming::TakeFrame()
{
  if (!m_rect || !m_mapPart)
    return {};
  Frame frame{*m_rect, m_mapPart};
  if (m_mapPart->SizeX() < kMinPartSizePx || m_mapPart->SizeY() < kMinPartSizePx)
    frame.m_mapPart.reset();
  OnFramed();
  return frame;
}
