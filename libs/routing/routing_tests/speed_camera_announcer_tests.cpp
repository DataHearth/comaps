#include "testing/testing.hpp"

#include "routing/speed_camera_announcer.hpp"
#include "routing/turns_sound_settings.hpp"

#include "platform/measurement_utils.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace speed_camera_announcer_tests
{
using namespace routing;
using measurement_utils::Units;

using Voices = std::vector<uint32_t>;

struct Result
{
  Voices m_voices;
  size_t m_beeps = 0;
};

/// Drives to the camera with one measure per second.
Result Drive(double speedKmpH, double startM, bool limitExceeded, Units units = Units::Metric)
{
  double const speedMpS = measurement_utils::KmphToMps(speedKmpH);
  double const unitsInMeter = units == Units::Imperial ? measurement_utils::MetersToFeet(1.0) : 1.0;

  SpeedCameraAnnouncer announcer;
  Result result;
  for (double distanceM = startM; distanceM >= 0.0; distanceM -= speedMpS)
  {
    auto const signals = announcer.Update(distanceM, speedMpS, limitExceeded, units);
    TEST(!signals.m_voice || !signals.m_beep, (speedKmpH, startM, distanceM));
    if (signals.m_voice)
      result.m_voices.push_back(turns::sound::GetNearestSpeedCameraDist(distanceM * unitsInMeter, units));
    if (signals.m_beep)
      ++result.m_beeps;
    TEST_EQUAL(announcer.IsActive(), !result.m_voices.empty(), (speedKmpH, startM, distanceM));
  }
  return result;
}

size_t CountVoicesOnSpot(double distanceM, double speedMpS)
{
  SpeedCameraAnnouncer announcer;
  size_t voices = 0;
  for (size_t i = 0; i < 100; ++i)
    if (announcer.Update(distanceM, speedMpS, false /* limitExceeded */, Units::Metric).m_voice)
      ++voices;
  return voices;
}

UNIT_TEST(SpeedCameraAnnouncer_DistancesBySpeed)
{
  // Different starts shift GPS measures relative to the camera.
  for (double startM = 1000.0; startM <= 1035.0; startM += 5.0)
  {
    TEST_EQUAL(Drive(30, startM, false).m_voices, Voices({100, 50}), (startM));
    TEST_EQUAL(Drive(50, startM, false).m_voices, Voices({150, 50}), (startM));
    TEST_EQUAL(Drive(80, startM, false).m_voices, Voices({200, 100}), (startM));
    TEST_EQUAL(Drive(90, startM, false).m_voices, Voices({250, 100}), (startM));
    TEST_EQUAL(Drive(110, startM, false).m_voices, Voices({300, 100}), (startM));
    TEST_EQUAL(Drive(130, startM, false).m_voices, Voices({350, 150}), (startM));
  }
}

UNIT_TEST(SpeedCameraAnnouncer_Imperial)
{
  // 4 seconds are 33 meters here, so the reminder is at the minimum of 50 meters.
  for (double startM = 1000.0; startM <= 1035.0; startM += 5.0)
  {
    TEST_EQUAL(Drive(30, startM, false, Units::Imperial).m_voices, Voices({300, 200}), (startM));
    TEST_EQUAL(Drive(90, startM, false, Units::Imperial).m_voices, Voices({800, 300}), (startM));
  }
}

UNIT_TEST(SpeedCameraAnnouncer_FoundLate)
{
  TEST_EQUAL(Drive(130, 120, false).m_voices, Voices({100}), ());
  TEST_EQUAL(Drive(50, 120, false).m_voices, Voices({100, 50}), ());
}

UNIT_TEST(SpeedCameraAnnouncer_BeepOnce)
{
  for (double const speedKmpH : {43, 90})
  {
    for (double startM = 1000.0; startM <= 1035.0; startM += 1.0)
    {
      TEST_EQUAL(Drive(speedKmpH, startM, true).m_beeps, 1, (speedKmpH, startM));
      TEST_EQUAL(Drive(speedKmpH, startM, false).m_beeps, 0, (speedKmpH, startM));
    }
  }
}

// iOS adds a predicted position between two GPS measures.
UNIT_TEST(SpeedCameraAnnouncer_NoSignalDuringVoice)
{
  double constexpr kPeriodS = 0.5;
  for (double const speedKmpH : {30, 50, 90, 130})
  {
    double const speedMpS = measurement_utils::KmphToMps(speedKmpH);
    for (double startM = 50.0; startM <= 400.0; startM += 1.0)
    {
      SpeedCameraAnnouncer announcer;
      std::optional<double> lastVoiceS;
      for (double timeS = 0.0; startM - speedMpS * timeS >= 0.0; timeS += kPeriodS)
      {
        auto const signals =
            announcer.Update(startM - speedMpS * timeS, speedMpS, true /* limitExceeded */, Units::Metric);
        if (!signals.m_voice && !signals.m_beep)
          continue;
        TEST(!lastVoiceS || timeS - *lastVoiceS >= 3.0, (speedKmpH, startM, timeS, *lastVoiceS));
        if (signals.m_voice)
          lastVoiceS = timeS;
      }
    }
  }
}

UNIT_TEST(SpeedCameraAnnouncer_NoSpeedOrStopped)
{
  for (double const speedMpS : {-1.0, 0.0})
  {
    TEST_EQUAL(CountVoicesOnSpot(40, speedMpS), 1, (speedMpS));
    TEST_EQUAL(CountVoicesOnSpot(200, speedMpS), 0, (speedMpS));
  }
}

UNIT_TEST(SpeedCameraAnnouncer_Reset)
{
  SpeedCameraAnnouncer announcer;
  TEST(announcer.Update(40, 0, false, Units::Metric).m_voice, ());
  announcer.Reset();
  TEST(!announcer.IsActive(), ());
  TEST(announcer.Update(40, 0, false, Units::Metric).m_voice, ());
}
}  // namespace speed_camera_announcer_tests
