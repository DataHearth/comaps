@objc(MWMRouteManagerViewModel)
final class RouteManagerViewModel: NSObject, RouteManagerViewModelProtocol {
  var routePoints: [MWMRoutePoint] { return MWMRouter.points() }
  var refreshControlsCallback: (() -> Void)!
  var reloadCallback: (() -> Void)!

  func addLocationPoint() {
    MWMRouter.addPoint(MWMRoutePoint(lastLocationAndType: .start, intermediateIndex: 0))
    MWMRouter.updatePreviewMode()
    rebuildRoute()
    refreshControlsCallback()
  }
  func addLocationStop() {
    MWMRouter.addPoint(MWMRoutePoint(lastLocationAndType: .intermediate, intermediateIndex: 0))
    MWMRouter.updatePreviewMode()
    rebuildRoute()
    refreshControlsCallback()
    reloadCallback()
  }
  // rebuildRoute() rebuilds the route once the dragged point is dropped.
  func movePoint(at index: Int, to newIndex: Int) {
    MWMRouter.movePoint(at: index, to: newIndex)
    MWMRouter.updatePreviewMode()
    refreshControlsCallback()
  }
  func deletePoint(at index: Int) {
    MWMRouter.removePoint(routePoints[index])
    MWMRouter.updatePreviewMode()
    rebuildRoute()
    refreshControlsCallback()
    reloadCallback()
  }
  func rebuildRoute() {
    MWMRouter.rebuild(withBestRouter: false)
  }
}
