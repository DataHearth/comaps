#include "routing/mwm_road_data.hpp"

#include "routing/index_graph_loader.hpp"
#include "routing/speed_camera_prohibition.hpp"

#include "routing_common/car_model.hpp"

#include "indexer/feature.hpp"
#include "indexer/feature_data.hpp"
#include "indexer/ftypes_matcher.hpp"

#include "platform/local_country_file.hpp"

#include "i18n/localisation.hpp"

#include "base/exception.hpp"

#include <algorithm>

namespace routing
{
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

  auto const [cameras, isNew] = m_cameras.try_emplace(id.m_mwmId);
  if (isNew)
    (void)ReadSpeedCamsFromMwm(*GetHandle(id.m_mwmId).GetValue(), cameras->second);

  auto const it = cameras->second.find({id.m_index, edge.GetSegId()});
  if (it == cameras->second.end())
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
