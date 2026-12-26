import XCTest
@testable import CoMaps__Debug_

final class SpeedCameraBannerViewTests: XCTestCase {

  private let limitMps = 80 / 3.6

  private var savedUnits = SettingsBridge.measurementUnits()
  private var view: SpeedCameraBannerView!

  override func setUp() {
    super.setUp()
    ThemeManager.invalidate()
    savedUnits = SettingsBridge.measurementUnits()
    SettingsBridge.setMeasurementUnits(.metric)
    view = SpeedCameraBannerView(frame: .zero)
  }

  override func tearDown() {
    view = nil
    SettingsBridge.setMeasurementUnits(savedUnits)
    super.tearDown()
  }

  func testHiddenWithoutCamera() {
    XCTAssertTrue(view.isHidden)

    view.update(makeInfo())
    XCTAssertFalse(view.isHidden)

    view.update(nil)
    XCTAssertTrue(view.isHidden)
  }

  func testShowsDistanceAndLimit() {
    view.update(makeInfo())

    XCTAssertEqual(view.distanceLabel.text, "350 m")
    XCTAssertEqual(view.limitLabel.text, "80")
    XCTAssertFalse(view.limitView.isHidden)
  }

  func testHidesUnknownLimit() {
    view.update(makeInfo())
    view.update(makeInfo(limitMps: -1))

    XCTAssertFalse(view.isHidden)
    XCTAssertTrue(view.limitView.isHidden)
  }

  func testTurnsRedWhenSpeeding() {
    view.update(makeInfo())
    XCTAssertEqual(view.backgroundColor, UIColor.linkBlue())

    view.update(makeInfo(limitExceeded: true))
    XCTAssertEqual(view.backgroundColor, UIColor.buttonRed())

    view.applyTheme()
    XCTAssertEqual(view.backgroundColor, UIColor.buttonRed())

    view.update(makeInfo())
    XCTAssertEqual(view.backgroundColor, UIColor.linkBlue())
  }

  func testAccessibilityLabel() throws {
    view.update(makeInfo())

    XCTAssertTrue(view.isAccessibilityElement)
    let type = NSLocalizedString("type.highway.speed_camera", tableName: "LocalizableTypes", comment: "")
    XCTAssertNotEqual(type, "type.highway.speed_camera")
    let label = try XCTUnwrap(view.accessibilityLabel)
    XCTAssertTrue(label.hasPrefix("\(type), 350 m, 80 "), label)

    view.update(makeInfo(limitMps: -1))
    XCTAssertEqual(view.accessibilityLabel, "\(type), 350 m")
  }

  private func makeInfo(limitMps: Double? = nil, limitExceeded: Bool = false) -> MWMSpeedCameraInfo {
    MWMSpeedCameraInfo(distance: "350",
                       distanceUnits: "m",
                       limitMps: limitMps ?? self.limitMps,
                       limitExceeded: limitExceeded)
  }
}
