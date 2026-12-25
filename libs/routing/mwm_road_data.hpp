#pragma once

#include "routing/data_source.hpp"
#include "routing/features_road_graph.hpp"
#include "routing/maxspeeds.hpp"
#include "routing/road_ahead.hpp"
#include "routing/road_graph.hpp"
#include "routing/route.hpp"
#include "routing/router.hpp"
#include "routing/speed_camera_ser_des.hpp"

#include "routing_common/maxspeed_conversion.hpp"

#include "indexer/feature_decl.hpp"
#include "indexer/mwm_set.hpp"

#include "geometry/rect2d.hpp"

#include <map>
#include <memory>
#include <set>
#include <vector>

class DataSource;

namespace routing
{
/// Car roads of the loaded maps, without a route. Keeps the maps that it reads open.
class MwmRoadData
{
public:
  MwmRoadData(DataSource & dataSource, CountryParentNameGetterFn const & parentGetter);

  IRoadGraph const & GetGraph() const { return m_graph; }

  RoadTraits GetTraits(FeatureID const & id);

  /// @return Cameras in the direction of |edge|, with coefficients measured from its start.
  /// Empty in the countries where speed cameras are prohibited.
  std::vector<RouteSegment::SpeedCamera> GetCameras(Edge const & edge);

  SpeedInUnits GetMaxspeed(Edge const & edge);

  /// @return false if one of the maps that were read is removed or replaced.
  bool IsAlive() const;

private:
  struct CamerasInRect
  {
    m2::RectD m_rect;
    SpeedCamerasMapT m_cameras;
  };

  MwmSet::MwmHandle const & GetHandle(MwmSet::MwmId const & mwmId);

  MwmDataSource m_dataSource;  // declared before m_graph: the graph holds a reference
  FeaturesRoadGraphBase m_graph;

  std::set<MwmSet::MwmId> m_mwmIds;
  std::map<MwmSet::MwmId, std::unique_ptr<Maxspeeds>> m_maxspeeds;
  std::map<MwmSet::MwmId, CamerasInRect> m_cameras;
};
}  // namespace routing
