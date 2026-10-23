@objc(MWMRouteManagerViewModelProtocol)
protocol RouteManagerViewModelProtocol: AnyObject {
  var routePoints: [MWMRoutePoint] { get }

  var refreshControlsCallback: (() -> Void)! { get set }
  var reloadCallback: (() -> Void)! { get set }

  func addLocationPoint()
  func addLocationStop()
  func movePoint(at index: Int, to newIndex: Int)
  func deletePoint(at index: Int)
  func rebuildRoute()
}
