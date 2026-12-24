#pragma once
#include "routing_algorithm.hpp"

#include "routing/road_ahead.hpp"
#include "routing/road_graph.hpp"

#include "routing_common/maxspeed_conversion.hpp"
#include "routing_common/vehicle_model.hpp"

#include <utility>
#include <vector>

namespace routing_test
{

class RoadGraphMockSource : public RoadGraphIFace
{
public:
  void AddRoad(RoadInfo && ri);

  inline size_t GetRoadCount() const { return m_roads.size(); }

  /// @name RoadGraphIFace overrides:
  /// @{
  RoadInfo GetRoadInfo(FeatureID const & f, routing::SpeedParams const & speedParams) const override;
  double GetSpeedKMpH(FeatureID const & featureId, routing::SpeedParams const & speedParams) const override;
  double GetMaxSpeedKMpH() const override;
  /// @}

  void ForEachFeatureClosestToCross(m2::PointD const & cross, ICrossEdgesLoader & edgeLoader) const override;
  void GetFeatureTypes(FeatureID const & featureId, feature::TypesHolder & types) const override;
  void GetJunctionTypes(geometry::PointWithAltitude const & junction, feature::TypesHolder & types) const override;
  routing::IRoadGraph::Mode GetMode() const override;

private:
  std::vector<RoadInfo> m_roads;
};

/// @return Point |xM| meters to the east and |yM| meters to the north of (0, 0).
m2::PointD PointInMeters(double xM, double yM);

/// Obeys one-way roads and finds the closest edges, as the graph of real maps does.
class OnewayRoadGraphMockSource : public RoadGraphMockSource
{
public:
  void AddRoad(std::vector<m2::PointD> const & points, bool bidirectional = true, routing::RoadTraits traits = {});
  routing::RoadTraits GetTraits(FeatureID const & id) const { return m_traits[id.m_index]; }

  void FindClosestEdges(m2::RectD const & rect, uint32_t count,
                        std::vector<EdgeProjectionT> & vicinities) const override;
  routing::IRoadGraph::Mode GetMode() const override;

private:
  std::vector<routing::RoadTraits> m_traits;
};

FeatureID MakeTestFeatureID(uint32_t offset);

void InitRoadGraphMockSourceWithTest1(RoadGraphMockSource & graphMock);
void InitRoadGraphMockSourceWithTest2(RoadGraphMockSource & graphMock);

}  // namespace routing_test
