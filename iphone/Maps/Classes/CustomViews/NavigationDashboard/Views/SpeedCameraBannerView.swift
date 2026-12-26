/// Banner about the speed camera the user is approaching, with the live distance to it.
@objc(SpeedCameraBannerView)
final class SpeedCameraBannerView: SolidTouchView {
  @objc static let height: CGFloat = 56
  @objc static let maximumWidth: CGFloat = 480

  private static let limitSize: CGFloat = 40

  let distanceLabel: UILabel = {
    let label = UILabel()
    label.font = UIFont.bold17()
    label.setContentHuggingPriority(.required, for: .horizontal)
    label.setContentCompressionResistancePriority(.required, for: .horizontal)
    return label
  }()

  let limitLabel: UILabel = {
    let label = UILabel()
    label.font = UIFont.bold16()
    label.textColor = UIColor.speedLimitDarkGray()
    label.textAlignment = .center
    label.adjustsFontSizeToFitWidth = true
    label.minimumScaleFactor = 0.5
    label.baselineAdjustment = .alignCenters
    label.translatesAutoresizingMaskIntoConstraints = false
    return label
  }()

  let limitView: UIView = {
    let view = UIView()
    view.backgroundColor = UIColor.white
    view.layer.cornerRadius = SpeedCameraBannerView.limitSize / 2
    view.layer.borderWidth = 4
    view.layer.borderColor = UIColor.speedLimitRed().cgColor
    return view
  }()

  private let iconView: UIImageView = {
    let imageView = UIImageView(image: UIImage(named: "speedcamera")?.withRenderingMode(.alwaysTemplate))
    imageView.contentMode = .scaleAspectFit
    return imageView
  }()

  private let titleLabel: UILabel = {
    let label = UILabel()
    label.font = UIFont.regular16()
    label.text = SpeedCameraBannerView.title
    label.numberOfLines = 2
    label.adjustsFontSizeToFitWidth = true
    label.minimumScaleFactor = 0.7
    label.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
    return label
  }()

  private static var title: String {
    NSLocalizedString("type.highway.speed_camera", tableName: "LocalizableTypes", comment: "")
  }

  private var isLimitExceeded = false

  override init(frame: CGRect) {
    super.init(frame: frame)
    setup()
  }

  required init?(coder: NSCoder) {
    super.init(coder: coder)
    setup()
  }

  override func applyTheme() {
    super.applyTheme()
    updateColors()
  }

  /// Shows the camera. Pass nil to hide the banner.
  @objc func update(_ info: MWMSpeedCameraInfo?) {
    isHidden = info == nil
    guard let info else { return }

    let distance = "\(info.distance) \(info.distanceUnits)"
    distanceLabel.text = distance
    var descriptions = [Self.title, distance]

    let isLimitKnown = info.limitMps >= 0
    limitView.isHidden = !isLimitKnown
    if isLimitKnown {
      let limit = Measure(asSpeed: info.limitMps)
      limitLabel.text = limit.valueAsString
      descriptions.append("\(limit.valueAsString) \(limit.unit)")
    }
    accessibilityLabel = descriptions.joined(separator: ", ")

    isLimitExceeded = info.limitExceeded
    updateColors()
  }

  private func setup() {
    isHidden = true
    isAccessibilityElement = true
    accessibilityTraits = .staticText
    layer.cornerRadius = 8
    layer.cornerCurve = .continuous

    limitView.addSubview(limitLabel)

    let stackView = UIStackView(arrangedSubviews: [iconView, titleLabel, distanceLabel, limitView])
    stackView.axis = .horizontal
    stackView.alignment = .center
    stackView.spacing = 8
    stackView.translatesAutoresizingMaskIntoConstraints = false
    addSubview(stackView)

    let limitWidth = limitView.widthAnchor.constraint(equalToConstant: Self.limitSize)
    // The stack view collapses a hidden view with a required zero width.
    limitWidth.priority = .required - 1

    NSLayoutConstraint.activate([
      heightAnchor.constraint(equalToConstant: Self.height),
      stackView.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 8),
      stackView.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -8),
      stackView.topAnchor.constraint(equalTo: topAnchor),
      stackView.bottomAnchor.constraint(equalTo: bottomAnchor),
      iconView.widthAnchor.constraint(equalToConstant: 32),
      iconView.heightAnchor.constraint(equalToConstant: 32),
      limitWidth,
      limitView.heightAnchor.constraint(equalToConstant: Self.limitSize),
      limitLabel.leadingAnchor.constraint(equalTo: limitView.leadingAnchor, constant: 6),
      limitLabel.trailingAnchor.constraint(equalTo: limitView.trailingAnchor, constant: -6),
      limitLabel.centerYAnchor.constraint(equalTo: limitView.centerYAnchor),
    ])

    updateColors()
  }

  private func updateColors() {
    backgroundColor = isLimitExceeded ? UIColor.buttonRed() : UIColor.linkBlue()
    let contentColor = UIColor.white()
    iconView.tintColor = contentColor
    titleLabel.textColor = contentColor
    distanceLabel.textColor = contentColor
  }
}
