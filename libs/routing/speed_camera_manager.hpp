#pragma once

#include "routing/routing_callbacks.hpp"
#include "routing/speed_camera.hpp"
#include "routing/speed_camera_announcer.hpp"

#include "geometry/point2d.hpp"

#include "base/thread_checker.hpp"
#include "base/timer.hpp"

#include <memory>
#include <optional>
#include <queue>
#include <string>
#include <utility>
#include <vector>

namespace location
{
class GpsInfo;
}  // namespace location

namespace routing
{
struct CameraAhead;

namespace turns::sound
{
class NotificationManager;
}  // namespace turns::sound

// Do not change the order, it is used by platforms.
enum class SpeedCameraManagerMode
{
  Auto,
  Always,
  Never,

  MaxValue
};

// This class represents manager for speed cameras. On each changing of position
// called the |OnLocationPositionChanged()| method, that finds cameras on the following
// route and cache them. Without a route |OnCameraAhead()| is called instead, and |Reset()| between the two.
// We use next system of notifications:
// 3 Modes:
//   1) Auto
//   2) Always - default
//   3) Never
// In |Auto| mode we warn about cameras only if user exceeds speed limit or it is unknown.
// In |Always| mode we warn about cameras no matter user exceed speed limit or not.
// In |Never| we just cache cameras.
// In |Auto|, |Always| we also highlight cameras in UI.
//
// See |class SpeedCameraAnnouncer| for the moments of notifications.
class SpeedCameraManager
{
public:
  explicit SpeedCameraManager(turns::sound::NotificationManager & notificationManager);

  void SetRoute(std::weak_ptr<Route> route) { m_route = std::move(route); }
  void SetSpeedCamShowCallback(SpeedCameraShowCallback && callback) { m_speedCamShowCallback = std::move(callback); }

  void SetSpeedCamClearCallback(SpeedCameraClearCallback && callback) { m_speedCamClearCallback = std::move(callback); }

  bool Enable() const { return m_mode != SpeedCameraManagerMode::Never; }
  void OnLocationPositionChanged(location::GpsInfo const & info);
  /// \param camera is the next camera on the road that the car follows without a route.
  void OnCameraAhead(std::optional<CameraAhead> const & camera, double speedMpS);

  void GenerateNotifications(std::vector<std::string> & notifications);
  bool ShouldPlayBeepSignal();

  void Reset();

  void SetMode(SpeedCameraManagerMode mode);
  SpeedCameraManagerMode GetMode() const { return m_mode; }
  SpeedCameraOnRoute const & GetClosestCamForTests() const { return m_closestCamera; }
  bool IsSpeedLimitExceeded() const;

  /// @return the closest camera since its first announcement and until it is passed.
  std::optional<SpeedCameraAlert> GetAlert() const;

private:
  // We highlight camera in UI if the closest camera is placed in |kShowCameraDistanceM|
  // from us.
  static double constexpr kShowCameraDistanceM = 1000.0;

  // Distance that we use for look ahead to search camera on the route.
  static double constexpr kLookAheadDistanceMeters = 2000.0;

  static double constexpr kMinSpeedWithoutRouteKmpH = 20.0;

  // Cameras closer to each other than this distance are one camera.
  static double constexpr kSameCameraDistanceM = 1.0;

  void FindCamerasOnRouteAndCache(double passedDistanceMeters);

  void SetClosestCamera(SpeedCameraOnRoute const & camera);
  void DropClosestCamera();
  void OnDistanceToClosestCameraChanged(double speedMpS);

  void PassClosestCameraToUI();

  void ResetNotifications();

  /// @return negative value if the closest camera is passed.
  double GetDistanceToClosestCameraM() const;

private:
  SpeedCameraOnRoute m_closestCamera;
  // Distance to |m_closestCamera| when there is no route.
  std::optional<double> m_distanceAheadM;
  SpeedCameraAnnouncer m_announcer;

  // Beep requested by |m_announcer| and not played yet.
  bool m_makeBeepSignal;

  // Speed at the last position and time since that position.
  double m_speedMpS = 0.0;
  base::Timer m_positionTimer;

  // False after |GenerateNotifications()| until the next position.
  bool m_hasNewPosition;

  // Flag if we exceed speed limit now.
  bool m_speedLimitExceeded;

  // Queue of speedCams, that we have found, but they are too far, to make warning about them.
  std::queue<SpeedCameraOnRoute> m_cachedSpeedCameras;

  size_t m_firstNotCheckedSpeedCameraIndex;
  std::weak_ptr<Route> m_route;
  turns::sound::NotificationManager & m_notificationManager;

  SpeedCameraShowCallback m_speedCamShowCallback = [](m2::PointD const & /* point */, double /* cameraSpeedKmPH */) {};
  SpeedCameraClearCallback m_speedCamClearCallback = []() {};

  SpeedCameraManagerMode m_mode = SpeedCameraManagerMode::Always;

  DECLARE_THREAD_CHECKER(m_threadChecker);
};

std::string DebugPrint(SpeedCameraManagerMode mode);
}  // namespace routing
