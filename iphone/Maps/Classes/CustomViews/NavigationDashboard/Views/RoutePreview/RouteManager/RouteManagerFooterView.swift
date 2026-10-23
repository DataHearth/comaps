final class RouteManagerFooterView: UIView {
  @IBOutlet private weak var addStopButton: UIButton!
  @IBOutlet private weak var doneButton: UIButton!
  @IBOutlet weak var separator: UIView!
  @IBOutlet weak var background: UIView!
  var isAddStopButtonEnabled = true {
    didSet {
      addStopButton.isEnabled = isAddStopButtonEnabled
    }
  }
}
