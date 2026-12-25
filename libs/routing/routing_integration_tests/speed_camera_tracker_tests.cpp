#include "testing/testing.hpp"

#include "routing/routing_integration_tests/routing_test_tools.hpp"

#include "routing/mwm_road_data.hpp"
#include "routing/route.hpp"
#include "routing/speed_camera_announcer.hpp"
#include "routing/speed_camera_tracker.hpp"

#include "storage/country_parent_getter.hpp"

#include "platform/local_country_file.hpp"
#include "platform/location.hpp"
#include "platform/measurement_utils.hpp"

#include "geometry/distance_on_sphere.hpp"
#include "geometry/latlon.hpp"
#include "geometry/mercator.hpp"
#include "geometry/point2d.hpp"

#include "base/logging.hpp"
#include "base/math.hpp"
#include "base/timer.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <random>
#include <vector>

namespace speed_camera_tracker_tests
{
using namespace routing;

// Android gives a position every 0.5 seconds.
double constexpr kPeriodS = 0.5;
double constexpr kSameCameraDistanceM = 1.5;

struct Ride
{
  ms::LatLon m_from;
  ms::LatLon m_to;
};

struct CameraOnRide
{
  double m_distanceM = 0.0;  // From the beginning of the route.
  m2::PointD m_position;
};

struct Position
{
  double m_distanceM = 0.0;  // From the beginning of the route.
  location::GpsInfo m_info;
};

std::shared_ptr<Route> BuildRoute(Ride const & ride)
{
  auto const [route, code] = integration::CalculateRoute(integration::GetVehicleComponents(VehicleType::Car),
                                                         mercator::FromLatLon(ride.m_from), m2::PointD::Zero(),
                                                         mercator::FromLatLon(ride.m_to));
  TEST_EQUAL(code, RouterResultCode::NoError, (ride.m_from, ride.m_to));
  return route;
}

std::vector<CameraOnRide> GetCameras(Route const & route)
{
  std::vector<CameraOnRide> cameras;
  auto const & segments = route.GetRouteSegments();
  for (size_t i = 1; i < segments.size(); ++i)
  {
    auto const & start = segments[i - 1].GetJunction().GetPoint();
    auto const & end = segments[i].GetJunction().GetPoint();
    for (auto const & camera : segments[i].GetSpeedCams())
    {
      double const distanceM = segments[i - 1].GetDistFromBeginningMeters() + route.GetSegLenMeters(i) * camera.m_coef;
      if (cameras.empty() || distanceM - cameras.back().m_distanceM > kSameCameraDistanceM)
        cameras.emplace_back(distanceM, start + (end - start) * camera.m_coef);
    }
  }
  return cameras;
}

/// Positions of a car that drives along |route| with the speed that the router expects.
std::vector<Position> GetPositions(Route const & route, double noiseM)
{
  std::mt19937 random(42);
  std::vector<Position> positions;
  double timeS = 0.0;
  auto const & segments = route.GetRouteSegments();
  for (size_t i = 1; i < segments.size(); ++i)
  {
    double const startS = segments[i - 1].GetTimeFromBeginningSec();
    double const durationS = segments[i].GetTimeFromBeginningSec() - startS;
    double const lengthM = route.GetSegLenMeters(i);
    auto const & start = segments[i - 1].GetJunction().GetPoint();
    auto const direction = segments[i].GetJunction().GetPoint() - start;
    for (; timeS < startS + durationS; timeS += kPeriodS)
    {
      double const coef = (timeS - startS) / durationS;
      double const noiseAngle = 2.0 * math::pi * random() / std::mt19937::max();
      auto const latLon = mercator::ToLatLon(
          mercator::GetSmPoint(start + direction * coef, noiseM * std::cos(noiseAngle), noiseM * std::sin(noiseAngle)));

      auto & position = positions.emplace_back();
      position.m_distanceM = segments[i - 1].GetDistFromBeginningMeters() + lengthM * coef;
      position.m_info.m_latitude = latLon.m_lat;
      position.m_info.m_longitude = latLon.m_lon;
      position.m_info.m_bearing = location::AngleToBearing(math::RadToDeg(std::atan2(direction.y, direction.x)));
      position.m_info.m_speed = lengthM / durationS;
      position.m_info.m_timestamp = timeS;
    }
  }
  return positions;
}

class RoadFollower
{
public:
  std::optional<CameraAhead> Update(location::GpsInfo const & info)
  {
    base::HighResTimer timer;
    auto const camera = m_tracker.Update(info);
    double const ms = timer.ElapsedNanoseconds() / 1e6;
    ++m_updates;
    m_totalMs += ms;
    m_maxMs = std::max(m_maxMs, ms);
    return camera;
  }

  void Reset() { m_tracker.Reset(); }

  size_t m_updates = 0;
  double m_totalMs = 0.0;
  double m_maxMs = 0.0;

private:
  static DataSource & GetDataSource()
  {
    static auto const fetcher = []
    {
      std::vector<platform::LocalCountryFile> files;
      integration::GetAllLocalFiles(files);
      return integration::CreateFeaturesFetcher(files);
    }();
    return fetcher->GetDataSource();
  }

  MwmRoadData m_roadData{GetDataSource(), storage::CountryParentGetter()};
  SpeedCameraTracker m_tracker{m_roadData.GetGraph(), [this](FeatureID const & id) { return m_roadData.GetTraits(id); },
                               [this](Edge const & edge) { return m_roadData.GetCameras(edge); }};
};

bool IsSameCamera(m2::PointD const & lhs, m2::PointD const & rhs)
{
  return mercator::DistanceOnEarth(lhs, rhs) < kSameCameraDistanceM;
}

double constexpr kNoiseM = 5.0;

UNIT_TEST(SpeedCameraTracker_RealCameras)
{
  struct Case
  {
    Ride m_ride;
    ms::LatLon m_node;
  };

  // The cameras of speed_camera_notifications_tests.cpp.
  Case const cases[] = {
      {{{43.4058, 1.4270}, {43.3874165, 1.433799}}, {43.394057, 1.4298471}},
      {{{43.3874165, 1.433799}, {43.4058, 1.4270}}, {43.394057, 1.4298471}},
      {{{43.3790684, 1.610468}, {43.3858196, 1.6225671}}, {43.3842371, 1.6187435}},
      {{{43.5800, 1.4330}, {43.573864, 1.4493477}}, {43.5744654, 1.4478818}},
      {{{43.5721687, 1.461006}, {43.5748542, 1.4469968}}, {43.5744654, 1.4478818}},
      {{{43.7833928, -1.2096857}, {43.7079748, -1.228445}}, {43.7119513, -1.2283431}},
      {{{48.4830627, 7.5499799}, {48.5071561, 7.5795325}}, {48.5041884, 7.5759383}},
  };

  RoadFollower follower;
  for (auto const & [ride, node] : cases)
  {
    auto const route = BuildRoute(ride);
    auto const cameras = GetCameras(*route);
    auto const camera = std::ranges::find_if(cameras, [&node](CameraOnRide const & camera)
    { return ms::DistanceOnEarth(mercator::ToLatLon(camera.m_position), node) < 25.0; });
    TEST(camera != cameras.end(), (node));

    double const startM = camera->m_distanceM - 600.0;
    TEST_GREATER_OR_EQUAL(startM, 0.0, (node));

    follower.Reset();
    std::optional<double> foundM;
    for (auto const & position : GetPositions(*route, kNoiseM))
    {
      double const distanceM = camera->m_distanceM - position.m_distanceM;
      if (distanceM > 600.0 || distanceM < 0.0)
        continue;

      auto const found = follower.Update(position.m_info);
      if (found && IsSameCamera(found->m_position, camera->m_position))
      {
        if (!foundM)
          foundM = distanceM;
        TEST_ALMOST_EQUAL_ABS(found->m_distanceM, distanceM, 25.0, (node));
      }
      TEST(foundM || distanceM > 150.0, (node, distanceM));
    }
    LOG(LINFO, ("Camera", node, "is found", *foundM, "m before it"));
  }
}

UNIT_TEST(SpeedCameraTracker_AgainstRoutes)
{
  Ride const rides[] = {
      {{43.6045, 1.444}, {43.399, 1.717}},       // Toulouse, Villefranche-de-Lauragais
      {{43.46, 1.327}, {43.636, 1.39}},          // Muret, Blagnac
      {{43.108, 0.723}, {43.207, 1.087}},        // Saint-Gaudens, Cazeres
      {{44.0176, 1.3549}, {43.6045, 1.444}},     // Montauban, Toulouse
      {{43.9289, 2.1464}, {43.6061, 2.2405}},    // Albi, Castres
      {{43.646, 0.5867}, {43.614, 1.081}},       // Auch, L'Isle-Jourdain
      {{43.1843, 3.0033}, {43.3442, 3.2158}},    // Narbonne, Beziers
      {{43.6108, 3.8767}, {43.8367, 4.3601}},    // Montpellier, Nimes
      {{43.9493, 4.8055}, {44.136, 4.808}},      // Avignon, Orange
      {{43.5297, 5.4474}, {43.2965, 5.3698}},    // Aix, Marseille
      {{43.1242, 5.928}, {43.138, 6.234}},       // Toulon, La Londe-les-Maures
      {{43.5528, 7.0174}, {43.7102, 7.262}},     // Cannes, Nice
      {{45.1885, 5.7245}, {45.364, 5.592}},      // Grenoble, Voiron
      {{45.764, 4.8357}, {45.5255, 4.8743}},     // Lyon, Vienne
      {{45.477, 4.513}, {45.764, 4.8357}},       // Saint-Chamond, Lyon
      {{45.989, 4.719}, {45.764, 4.8357}},       // Villefranche-sur-Saone, Lyon
      {{45.5646, 5.9178}, {45.8992, 6.1294}},    // Chambery, Annecy
      {{44.9334, 4.8924}, {45.153, 5.32}},       // Valence, Saint-Marcellin
      {{48.9, 2.09}, {48.8566, 2.3522}},         // Saint-Germain-en-Laye, Paris
      {{48.629, 2.441}, {48.8566, 2.3522}},      // Evry, Paris
      {{48.96, 2.878}, {48.8566, 2.3522}},       // Meaux, Paris
      {{48.539, 2.66}, {48.79, 2.455}},          // Melun, Creteil
      {{49.4431, 1.0993}, {49.024, 1.151}},      // Rouen, Evreux
      {{49.1829, -0.3707}, {49.2764, -0.7024}},  // Caen, Bayeux
      {{48.1173, -1.6778}, {48.352, -1.199}},    // Rennes, Fougeres
      {{48.6493, -2.0257}, {48.455, -2.05}},     // Saint-Malo, Dinan
      {{47.2184, -1.5536}, {47.323, -2.073}},    // Nantes, Donges
      {{47.4784, -0.5632}, {47.213, -0.727}},    // Angers, Chemille
      {{44.8378, -0.5792}, {44.913, -0.243}},    // Bordeaux, Libourne
      {{44.8378, -0.5792}, {44.644, -0.979}},    // Bordeaux, Biganos
      {{43.2951, -0.3708}, {43.2328, 0.0781}},   // Pau, Tarbes
      {{50.6292, 3.0573}, {50.432, 2.833}},      // Lille, Lens
      {{50.9513, 1.8587}, {51.0344, 2.3768}},    // Calais, Dunkerque
      {{49.1193, 6.1757}, {48.6921, 6.1844}},    // Metz, Nancy
      {{48.0794, 7.3585}, {47.7508, 7.3359}},    // Colmar, Mulhouse
      {{47.026, 4.84}, {47.322, 5.0415}},        // Beaune, Dijon
      {{45.7772, 3.087}, {45.544, 3.249}},       // Clermont-Ferrand, Issoire
      {{47.3941, 0.6848}, {47.413, 0.984}},      // Tours, Amboise
      {{46.5802, 0.3404}, {46.817, 0.546}},      // Poitiers, Chatellerault
      {{46.1603, -1.1511}, {45.937, -0.96}},     // La Rochelle, Rochefort
  };

  size_t inTime = 0;
  size_t late = 0;
  size_t missed = 0;
  size_t extra = 0;
  double totalM = 0.0;
  RoadFollower follower;

  for (auto const & ride : rides)
  {
    auto const route = BuildRoute(ride);
    auto const cameras = GetCameras(*route);
    totalM += route->GetTotalDistanceMeters();
    follower.Reset();

    // Announcements on the route and without it.
    SpeedCameraAnnouncer expected;
    SpeedCameraAnnouncer actual;
    std::optional<m2::PointD> actualCamera;
    std::vector<m2::PointD> extraCameras;

    auto next = cameras.begin();
    bool isOverdue = false;
    auto const finishCamera = [&]
    {
      if (isOverdue)
      {
        ++missed;
        LOG(LINFO, ("Missed", mercator::ToLatLon(next->m_position)));
      }
      isOverdue = false;
      expected.Reset();
      ++next;
    };

    for (auto const & [distanceM, info] : GetPositions(*route, kNoiseM))
    {
      while (next != cameras.end() && next->m_distanceM < distanceM)
        finishCamera();

      auto const camera = follower.Update(info);

      if (next != cameras.end())
      {
        bool const isFound = camera && IsSameCamera(camera->m_position, next->m_position);
        double const toCameraM = next->m_distanceM - distanceM;
        bool const wasActive = expected.IsActive();
        expected.Update(toCameraM, info.m_speed, false /* limitExceeded */, measurement_utils::Units::Metric);
        if (!wasActive && expected.IsActive())
        {
          if (isFound)
            ++inTime;
          else
            isOverdue = true;
        }
        else if (isOverdue && isFound)
        {
          isOverdue = false;
          ++late;
          LOG(LINFO, ("Late", mercator::ToLatLon(next->m_position), toCameraM, "m"));
        }
      }

      if (!camera || !actualCamera || !IsSameCamera(camera->m_position, *actualCamera))
        actual.Reset();
      actualCamera.reset();
      if (!camera)
        continue;

      actualCamera = camera->m_position;
      actual.Update(camera->m_distanceM, info.m_speed, false /* limitExceeded */, measurement_utils::Units::Metric);
      auto const isActual = [&camera](auto const & other) { return IsSameCamera(camera->m_position, other); };
      if (actual.IsActive() && std::ranges::none_of(cameras, isActual, &CameraOnRide::m_position) &&
          std::ranges::none_of(extraCameras, isActual))
      {
        extraCameras.push_back(camera->m_position);
        LOG(LINFO, ("Not on the route", mercator::ToLatLon(camera->m_position), "announced at", info.GetLatLon()));
      }
    }
    if (next != cameras.end())
      finishCamera();
    extra += extraCameras.size();
  }

  LOG(LINFO, (std::size(rides), "routes,", totalM / 1000.0, "km. Cameras in time:", inTime, "late:", late,
              "missed:", missed, "not on the route:", extra));
  LOG(LINFO,
      ("SpeedCameraTracker::Update, ms: mean", follower.m_totalMs / follower.m_updates, "max", follower.m_maxMs));
}
}  // namespace speed_camera_tracker_tests
