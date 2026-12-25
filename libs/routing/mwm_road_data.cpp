#include "routing/mwm_road_data.hpp"

#include "routing/index_graph_loader.hpp"
#include "routing/speed_camera_matcher.hpp"
#include "routing/speed_camera_prohibition.hpp"

#include "routing_common/car_model.hpp"

#include "indexer/feature.hpp"
#include "indexer/feature_data.hpp"
#include "indexer/ftypes_matcher.hpp"

#include "platform/local_country_file.hpp"

#include "i18n/localisation.hpp"

#include "geometry/mercator.hpp"

#include "base/exception.hpp"

#include <algorithm>

namespace routing
{
namespace
{
// Cameras are read around a road, because reading a whole map is too slow for the UI thread. The distance is greater
// than the length of the road that SpeedCameraTracker looks at, so the next roads need no other reading.
double constexpr kCamerasRadiusM = 1000.0;
}  // namespace

MwmRoadData::MwmRoadData(DataSource & dataSource, CountryParentNameGetterFn const & parentGetter)
  : m_dataSource(dataSource, nullptr /* numMwmIds */)
  , m_graph(m_dataSource, IRoadGraph::Mode::ObeyOnewayTag, std::make_shared<CarModelFactory>(parentGetter))
{}

RoadTraits MwmRoadData::GetTraits(FeatureID const & id)
{
  m_mwmIds.insert(id.m_mwmId);
  auto const ft = m_dataSource.GetFeature(id);
  return {.m_name = std::string(ft->GetName(localisation::kDefaultNameIndex)),
          .m_ref = ft->GetRef(),
          .m_onRoundabout = ftypes::IsRoundAboutChecker::Instance()(feature::TypesHolder(*ft))};
}

std::vector<RouteSegment::SpeedCamera> MwmRoadData::GetCameras(Edge const & edge)
{
  auto const & id = edge.GetFeatureId();
  if (AreSpeedCamerasProhibited(id.m_mwmId.GetInfo()->GetLocalFile().GetCountryFile()))
    return {};

  auto const getRectAround = [&edge](double sizeM)
  {
    auto rect = mercator::RectByCenterXYAndSizeInMeters(edge.GetStartPoint(), sizeM);
    rect.Add(mercator::RectByCenterXYAndSizeInMeters(edge.GetEndPoint(), sizeM));
    return rect;
  };

  auto & [rect, cameras] = m_cameras[id.m_mwmId];
  if (!rect.IsRectInside(getRectAround(kMaxCameraToRoadM)))
  {
    rect = getRectAround(kCamerasRadiusM);
    cameras = LoadSpeedCameras(m_dataSource.GetDataSource(), GetHandle(id.m_mwmId), rect);
  }

  auto const it = cameras.find({id.m_index, edge.GetSegId()});
  if (it == cameras.end())
    return {};
  return GetCamerasAlongSegment(it->second, edge.IsForward());
}

SpeedInUnits MwmRoadData::GetMaxspeed(Edge const & edge)
{
  auto const & id = edge.GetFeatureId();
  auto const [maxspeeds, isNew] = m_maxspeeds.try_emplace(id.m_mwmId);
  if (isNew)
    try
    {
      maxspeeds->second = LoadMaxspeeds(GetHandle(id.m_mwmId));
    }
    catch (RootException const &)
    {}  // GetHandle throws if the mwm can't be loaded
  if (!maxspeeds->second)
    return {};

  auto const ms = maxspeeds->second->GetMaxspeed(id.m_index);
  return {ms.GetSpeedInUnits(edge.IsForward()), ms.GetUnits()};
}

bool MwmRoadData::IsAlive() const
{
  // An open mwm that is removed is only marked to deregister, and MwmId::IsAlive() is still true.
  return std::ranges::all_of(m_mwmIds, [](auto const & id) { return id.GetInfo()->IsRegistered(); });
}

MwmSet::MwmHandle const & MwmRoadData::GetHandle(MwmSet::MwmId const & mwmId)
{
  m_mwmIds.insert(mwmId);
  return m_dataSource.GetHandle(mwmId);
}
}  // namespace routing
