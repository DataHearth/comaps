#include "routing/speed_camera_manager.hpp"

#include "routing/route.hpp"
#include "routing/speed_camera.hpp"
#include "routing/speed_camera_tracker.hpp"
#include "routing/turns_notification_manager.hpp"

#include "platform/location.hpp"
#include "platform/measurement_utils.hpp"
#include "platform/settings.hpp"

#include "geometry/mercator.hpp"
#include "geometry/point_with_altitude.hpp"

#include "base/assert.hpp"

#include <algorithm>
#include <cstdint>

namespace routing
{
std::string_view constexpr kSpeedCamModeKey = "speed_cam_mode";

SpeedCameraManager::SpeedCameraManager(turns::sound::NotificationManager & notificationManager)
  : m_notificationManager(notificationManager)
{
  Reset();

  uint32_t mode = 0;
  if (settings::Get(kSpeedCamModeKey, mode))
  {
    CHECK_LESS(mode, static_cast<int>(SpeedCameraManagerMode::MaxValue), ("Invalid speedcam mode."));
    m_mode = static_cast<SpeedCameraManagerMode>(mode);
  }
}

void SpeedCameraManager::OnLocationPositionChanged(location::GpsInfo const & info)
{
  CHECK_THREAD_CHECKER(m_threadChecker, ());
  CHECK(!m_route.expired(), ());

  auto const passedDistanceMeters = m_route.lock()->GetCurrentDistanceFromBeginMeters();

  // Step 1. Find new cameras and cache them.
  FindCamerasOnRouteAndCache(passedDistanceMeters);

  if (m_closestCamera.IsValid() && GetDistanceToClosestCameraM() < 0)
    DropClosestCamera();

  // Step 2. Check cached cameras. Do it only after pass through closest camera.
  while (!m_cachedSpeedCameras.empty() && m_cachedSpeedCameras.front().m_distFromBeginMeters < passedDistanceMeters)
    m_cachedSpeedCameras.pop();

  if (!m_closestCamera.IsValid() && !m_cachedSpeedCameras.empty() &&
      m_cachedSpeedCameras.front().m_distFromBeginMeters - passedDistanceMeters < kShowCameraDistanceM)
  {
    SetClosestCamera(m_cachedSpeedCameras.front());
    m_cachedSpeedCameras.pop();
  }

  if (m_closestCamera.IsValid())
    OnDistanceToClosestCameraChanged(info.m_speed);
}

void SpeedCameraManager::OnCameraAhead(std::optional<CameraAhead> const & camera, double speedMpS)
{
  CHECK_THREAD_CHECKER(m_threadChecker, ());

  bool const isSameCamera =
      camera && m_closestCamera.IsValid() &&
      mercator::DistanceOnEarth(camera->m_position, m_closestCamera.m_position) < kSameCameraDistanceM;
  if (m_closestCamera.IsValid() && !isSameCamera)
    DropClosestCamera();

  // The alert stays when the car slows down in front of the camera.
  bool const isTooSlow = speedMpS < measurement_utils::KmphToMps(kMinSpeedWithoutRouteKmpH);
  if (!camera || (isTooSlow && !m_announcer.IsActive()))
    return;

  m_distanceAheadM = camera->m_distanceM;
  if (!isSameCamera)
    SetClosestCamera({camera->m_distanceM, camera->m_maxSpeedKmH, camera->m_position});
  OnDistanceToClosestCameraChanged(speedMpS);
}

void SpeedCameraManager::SetClosestCamera(SpeedCameraOnRoute const & camera)
{
  m_closestCamera = camera;
  PassClosestCameraToUI();
}

void SpeedCameraManager::DropClosestCamera()
{
  m_closestCamera.Invalidate();
  ResetNotifications();
  m_speedCamClearCallback();
}

void SpeedCameraManager::OnDistanceToClosestCameraChanged(double speedMpS)
{
  m_speedLimitExceeded =
      !m_closestCamera.NoSpeed() && speedMpS > measurement_utils::KmphToMps(m_closestCamera.m_maxSpeedKmH);
  m_speedMpS = std::max(speedMpS, 0.0);
  m_positionTimer.Reset();
  m_hasNewPosition = true;
}

void SpeedCameraManager::GenerateNotifications(std::vector<std::string> & notifications)
{
  CHECK_THREAD_CHECKER(m_threadChecker, ());

  if (!std::exchange(m_hasNewPosition, false))
    return;

  if (m_mode == SpeedCameraManagerMode::Always ||
      (m_mode == SpeedCameraManagerMode::Auto && (m_speedLimitExceeded || m_closestCamera.NoSpeed())))
  {
    // Platforms call this method at each GPS measure, but before the measure moves the route.
    double const distanceM = GetDistanceToClosestCameraM() - m_speedMpS * m_positionTimer.ElapsedSeconds();
    auto const signals =
        m_announcer.Update(distanceM, m_speedMpS, m_speedLimitExceeded, m_notificationManager.GetLengthUnits());
    m_makeBeepSignal |= signals.m_beep;
    if (signals.m_voice)
      notifications.emplace_back(m_notificationManager.GenerateSpeedCameraText(distanceM));
  }
}

bool SpeedCameraManager::ShouldPlayBeepSignal()
{
  CHECK_THREAD_CHECKER(m_threadChecker, ());

  if (!Enable())
    return false;

  return std::exchange(m_makeBeepSignal, false);
}

void SpeedCameraManager::ResetNotifications()
{
  m_announcer.Reset();
  m_hasNewPosition = false;
  m_makeBeepSignal = false;
  m_speedLimitExceeded = false;
}

void SpeedCameraManager::Reset()
{
  CHECK_THREAD_CHECKER(m_threadChecker, ());

  ResetNotifications();

  m_speedCamClearCallback();

  m_closestCamera.Invalidate();
  m_distanceAheadM.reset();

  m_firstNotCheckedSpeedCameraIndex = 1;
  m_cachedSpeedCameras = std::queue<SpeedCameraOnRoute>();
}

bool SpeedCameraManager::IsSpeedLimitExceeded() const
{
  if (!m_closestCamera.IsValid())
    return false;

  return m_speedLimitExceeded;
}

std::optional<SpeedCameraAlert> SpeedCameraManager::GetAlert() const
{
  CHECK_THREAD_CHECKER(m_threadChecker, ());

  if (!Enable() || !m_announcer.IsActive())
    return {};

  double const distanceM = GetDistanceToClosestCameraM();
  if (distanceM < 0)
    return {};

  SpeedCameraAlert alert{.m_distanceM = distanceM, .m_limitExceeded = m_speedLimitExceeded};
  if (!m_closestCamera.NoSpeed())
    alert.m_limitMps = measurement_utils::KmphToMps(m_closestCamera.m_maxSpeedKmH);
  return alert;
}

void SpeedCameraManager::FindCamerasOnRouteAndCache(double passedDistanceMeters)
{
  CHECK(!m_route.expired(), ());

  auto const & segments = m_route.lock()->GetRouteSegments();
  size_t firstNotChecked = m_firstNotCheckedSpeedCameraIndex;
  if (firstNotChecked == segments.size())
    return;

  CHECK_LESS(firstNotChecked, segments.size(), ());

  double distToPrevSegment = segments[firstNotChecked - 1].GetDistFromBeginningMeters();
  double distFromCurPosToLatestCheckedSegmentM = distToPrevSegment - passedDistanceMeters;

  while (firstNotChecked < segments.size() && distFromCurPosToLatestCheckedSegmentM < kLookAheadDistanceMeters)
  {
    CHECK_GREATER(firstNotChecked, 0, ());

    auto const & lastSegment = segments[firstNotChecked];
    auto const & prevSegment = segments[firstNotChecked - 1];

    auto const & endPoint = lastSegment.GetJunction().GetPoint();
    auto const & startPoint = prevSegment.GetJunction().GetPoint();
    auto const direction = endPoint - startPoint;

    auto const & speedCamsVector = lastSegment.GetSpeedCams();
    double const segmentLength = m_route.lock()->GetSegLenMeters(firstNotChecked);

    for (auto const & speedCam : speedCamsVector)
    {
      double const distFromBegin = distToPrevSegment + segmentLength * speedCam.m_coef;

      // A camera on a point shared by two segments belongs to both of them. The first copy is still in the queue
      // here, because kLookAheadDistanceMeters is greater than kShowCameraDistanceM.
      static_assert(kLookAheadDistanceMeters > kShowCameraDistanceM);
      if (!m_cachedSpeedCameras.empty() &&
          distFromBegin - m_cachedSpeedCameras.back().m_distFromBeginMeters < kSameCameraDistanceM)
      {
        // kNoSpeedInfo is greater than any known limit.
        auto & maxSpeedKmH = m_cachedSpeedCameras.back().m_maxSpeedKmH;
        maxSpeedKmH = std::min(maxSpeedKmH, speedCam.m_maxSpeedKmPH);
        continue;
      }

      m_cachedSpeedCameras.emplace(distFromBegin, speedCam.m_maxSpeedKmPH, startPoint + direction * speedCam.m_coef);
    }

    distToPrevSegment = lastSegment.GetDistFromBeginningMeters();
    distFromCurPosToLatestCheckedSegmentM = distToPrevSegment - passedDistanceMeters;
    ++firstNotChecked;
  }

  m_firstNotCheckedSpeedCameraIndex = firstNotChecked;
}

void SpeedCameraManager::PassClosestCameraToUI()
{
  CHECK(m_closestCamera.IsValid(), ("Attempt to show invalid speed cam"));
  // Clear previous speed cam in UI.
  m_speedCamClearCallback();

  if (Enable())
    m_speedCamShowCallback(m_closestCamera.m_position, m_closestCamera.m_maxSpeedKmH);
}

double SpeedCameraManager::GetDistanceToClosestCameraM() const
{
  if (m_distanceAheadM)
    return *m_distanceAheadM;
  return m_closestCamera.m_distFromBeginMeters - m_route.lock()->GetCurrentDistanceFromBeginMeters();
}

void SpeedCameraManager::SetMode(SpeedCameraManagerMode mode)
{
  m_mode = mode;
  settings::Set(kSpeedCamModeKey, static_cast<int>(mode));
}

std::string DebugPrint(SpeedCameraManagerMode mode)
{
  switch (mode)
  {
  case SpeedCameraManagerMode::Auto: return "auto";
  case SpeedCameraManagerMode::Always: return "always";
  case SpeedCameraManagerMode::Never: return "never";
  case SpeedCameraManagerMode::MaxValue: return "max_value";
  }

  UNREACHABLE();
}
}  // namespace routing
