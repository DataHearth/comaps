#include "routing/speed_camera_announcer.hpp"

#include "routing/turns_sound_settings.hpp"

#include <algorithm>

namespace routing
{
namespace
{
double constexpr kFirstVoiceTimeS = 10.0;
double constexpr kReminderTimeS = 4.0;
double constexpr kMinVoiceDistanceM = 50.0;
// Time to pronounce an announcement.
double constexpr kVoiceDurationS = 3.0;
// Allows for inexact distances. It is less than 0.5 seconds, the period of the positions that iOS predicts between GPS
// measures, so that no signal comes a whole position too early.
double constexpr kVoiceToleranceS = 0.25;
// GPS usually gives one measure per second, so the measure nearest to a threshold is within half a second of it.
double constexpr kHalfMeasurePeriodS = 0.5;

bool IsThresholdReached(double distanceM, double speedMpS, double timeS, measurement_utils::Units units)
{
  double const unitsInMeter = units == measurement_utils::Units::Imperial ? measurement_utils::MetersToFeet(1.0) : 1.0;
  double const thresholdM = std::max(speedMpS * timeS, kMinVoiceDistanceM);
  double const soundedThresholdM =
      turns::sound::GetNearestSpeedCameraDist(thresholdM * unitsInMeter, units) / unitsInMeter;
  return distanceM - speedMpS * kHalfMeasurePeriodS <= soundedThresholdM;
}
}  // namespace

void SpeedCameraAnnouncer::Reset()
{
  *this = {};
}

SpeedCameraAnnouncer::Signals SpeedCameraAnnouncer::Update(double distanceM, double speedMpS, bool limitExceeded,
                                                           measurement_utils::Units units)
{
  if (distanceM < 0.0)
    return {};

  speedMpS = std::max(speedMpS, 0.0);

  Signals signals;
  signals.m_voice = UpdateVoice(distanceM, speedMpS, units);
  signals.m_beep = IsActive() && limitExceeded && !m_beepDone;
  m_beepDone |= signals.m_beep;
  return signals;
}

bool SpeedCameraAnnouncer::UpdateVoice(double distanceM, double speedMpS, measurement_utils::Units units)
{
  if (!m_lastVoiceDistanceM)
  {
    if (!IsThresholdReached(distanceM, speedMpS, kFirstVoiceTimeS, units))
      return false;

    m_lastVoiceDistanceM = distanceM;
    return true;
  }

  if (m_reminderDone || !IsThresholdReached(distanceM, speedMpS, kReminderTimeS, units))
    return false;

  m_reminderDone = true;
  bool const isLastVoiceOver =
      speedMpS > 0.0 && *m_lastVoiceDistanceM - distanceM >= speedMpS * (kVoiceDurationS - kVoiceToleranceS);

  if (isLastVoiceOver)
    m_lastVoiceDistanceM = distanceM;
  return isLastVoiceOver;
}
}  // namespace routing
