#pragma once

#include "platform/measurement_utils.hpp"

#include <optional>

namespace routing
{
/// Decides when to warn about one speed camera. A camera is announced at most twice, about 10 and 4 seconds before it.
class SpeedCameraAnnouncer
{
public:
  struct Signals
  {
    bool m_voice = false;
    // Only the platform knows when a voice ends, so the beep can come with a voice and should be played after it.
    bool m_beep = false;
  };

  /// Should be called when the next camera becomes the closest one.
  void Reset();

  /// \param distanceM is the distance to the camera along the road, negative when the camera is passed.
  /// \param speedMpS is negative when the speed is unknown.
  Signals Update(double distanceM, double speedMpS, bool limitExceeded, measurement_utils::Units units);

  /// @return true since the first announcement.
  bool IsActive() const { return m_lastVoiceDistanceM.has_value(); }

private:
  bool UpdateVoice(double distanceM, double speedMpS, measurement_utils::Units units);

  // Distance to the camera at the moment of the last announcement.
  std::optional<double> m_lastVoiceDistanceM;
  bool m_reminderDone = false;
  bool m_beepDone = false;
};
}  // namespace routing
