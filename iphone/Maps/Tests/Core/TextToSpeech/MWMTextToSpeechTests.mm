#import <XCTest/XCTest.h>
#import "MWMTextToSpeech+CPP.h"

@interface MWMTextToSpeech (Testing) <AVSpeechSynthesizerDelegate>

@property(nonatomic) AVSpeechSynthesizer * speechSynthesizer;
@property(nonatomic) AVSpeechSynthesisVoice * speechVoice;
@property(nonatomic) AVAudioPlayer * audioPlayer;
@property(nonatomic) BOOL isWarningSoundPending;

@end

@interface MWMSpeechSynthesizerSpy : AVSpeechSynthesizer

@property(nonatomic) NSMutableArray<NSString *> * spokenTexts;
@property(nonatomic) BOOL isStillSpeaking;

@end

@implementation MWMSpeechSynthesizerSpy

- (instancetype)init {
  self = [super init];
  if (self)
    _spokenTexts = [NSMutableArray array];
  return self;
}

- (void)speakUtterance:(AVSpeechUtterance *)utterance {
  [self.spokenTexts addObject:utterance.speechString];
  self.isStillSpeaking = YES;
}

- (BOOL)isSpeaking {
  return self.isStillSpeaking;
}

@end

@interface MWMAudioPlayerSpy : AVAudioPlayer

@property(nonatomic) NSInteger playCount;

@end

@implementation MWMAudioPlayerSpy

- (BOOL)play {
  self.playCount++;
  return YES;
}

- (BOOL)isPlaying {
  return NO;
}

@end

@interface MWMTextToSpeechTest : XCTestCase

@property(nonatomic) MWMSpeechSynthesizerSpy * synthesizer;
@property(nonatomic) MWMAudioPlayerSpy * player;

@property(nonatomic) BOOL savedTTSEnabled;
@property(nonatomic) MWMNavigationSoundMode savedSoundMode;
@property(nonatomic) AVSpeechSynthesizer * savedSynthesizer;
@property(nonatomic) AVSpeechSynthesisVoice * savedVoice;
@property(nonatomic) AVAudioPlayer * savedPlayer;

@end

@implementation MWMTextToSpeechTest

- (void)setUp {
  [super setUp];
  MWMTextToSpeech * tts = [MWMTextToSpeech tts];
  self.savedTTSEnabled = [MWMTextToSpeech isTTSEnabled];
  self.savedSoundMode = tts.navigationSoundMode;
  self.savedVoice = tts.voice;
  self.savedSynthesizer = tts.speechSynthesizer;
  self.savedPlayer = tts.audioPlayer;

  NSURL * url = [NSBundle.mainBundle URLForResource:@"Alert 5" withExtension:@"m4a"];
  self.player = [[MWMAudioPlayerSpy alloc] initWithContentsOfURL:url error:nil];
  XCTAssertNotNil(self.player);
  self.synthesizer = [[MWMSpeechSynthesizerSpy alloc] init];
  tts.audioPlayer = self.player;
  tts.speechSynthesizer = self.synthesizer;
  tts.isWarningSoundPending = NO;
  [MWMTextToSpeech setTTSEnabled:YES];
  tts.navigationSoundMode = MWMNavigationSoundModeVoiceGuidance;
}

- (void)tearDown {
  MWMTextToSpeech * tts = [MWMTextToSpeech tts];
  tts.isWarningSoundPending = NO;
  tts.audioPlayer = self.savedPlayer;
  tts.speechSynthesizer = self.savedSynthesizer;
  tts.speechVoice = self.savedVoice;
  tts.navigationSoundMode = self.savedSoundMode;
  [MWMTextToSpeech setTTSEnabled:self.savedTTSEnabled];
  [super tearDown];
}

- (void)testAvailableLanguages {
  MWMTextToSpeech * tts = [MWMTextToSpeech tts];
  std::vector<std::pair<std::string, std::string>> langs = tts.availableLanguages;
  decltype(langs)::value_type const defaultLang = std::make_pair("en-US", "English (United States)");
  XCTAssertTrue(std::find(langs.begin(), langs.end(), defaultLang) != langs.end());
}
- (void)testTranslateLocaleWithTwineString {
  XCTAssertEqual(tts::translateLocale("en"), "English");
}

- (void)testTranslateLocaleWithBcp47String {
  XCTAssertEqual(tts::translateLocale("en-US"), "English (United States)");
}

- (void)testTranslateLocaleWithUnknownString {
  XCTAssertEqual(tts::translateLocale("unknown"), "");
}

- (void)testNavigationSoundModeCycle {
  MWMTextToSpeech * tts = [MWMTextToSpeech tts];
  MWMNavigationSoundMode const savedMode = tts.navigationSoundMode;

  tts.navigationSoundMode = MWMNavigationSoundModeVoiceGuidance;
  [tts cycleNavigationSoundMode];
  XCTAssertEqual(tts.navigationSoundMode, MWMNavigationSoundModeSpeedCameraWarningsOnly);
  [tts cycleNavigationSoundMode];
  XCTAssertEqual(tts.navigationSoundMode, MWMNavigationSoundModeMuted);
  [tts cycleNavigationSoundMode];
  XCTAssertEqual(tts.navigationSoundMode, MWMNavigationSoundModeVoiceGuidance);

  tts.navigationSoundMode = savedMode;
}

- (void)testSpeedCameraIsSilentWhenVoiceIsOff {
  [MWMTextToSpeech setTTSEnabled:NO];

  [[MWMTextToSpeech tts] playSpeedCameraVoice:@[@"Speed camera ahead"] beep:YES];

  XCTAssertEqual(self.synthesizer.spokenTexts.count, 0);
  XCTAssertEqual(self.player.playCount, 0);
  XCTAssertFalse([MWMTextToSpeech tts].isWarningSoundPending);
}

- (void)testSpeedCameraIsSilentWhenMuted {
  [MWMTextToSpeech tts].navigationSoundMode = MWMNavigationSoundModeMuted;

  [[MWMTextToSpeech tts] playSpeedCameraVoice:@[@"Speed camera ahead"] beep:YES];

  XCTAssertEqual(self.synthesizer.spokenTexts.count, 0);
  XCTAssertEqual(self.player.playCount, 0);
  XCTAssertFalse([MWMTextToSpeech tts].isWarningSoundPending);
}

- (void)testSpeedCameraBeepsWithoutVoice {
  MWMTextToSpeech * tts = [MWMTextToSpeech tts];
  tts.navigationSoundMode = MWMNavigationSoundModeSpeedCameraWarningsOnly;

  [tts playSpeedCameraVoice:@[] beep:NO];
  XCTAssertEqual(self.player.playCount, 0);

  [tts playSpeedCameraVoice:@[] beep:YES];
  XCTAssertEqual(self.player.playCount, 1);
  XCTAssertEqual(self.synthesizer.spokenTexts.count, 0);
}

- (void)testSpeedCameraBeepsAfterVoice {
  XCTSkipUnless([[AVAudioSession sharedInstance] setActive:YES error:nil], @"No audio session on this device");
  MWMTextToSpeech * tts = [MWMTextToSpeech tts];

  [tts playSpeedCameraVoice:@[@"Speed camera ahead"] beep:YES];
  XCTAssertEqualObjects(self.synthesizer.spokenTexts, @[@"Speed camera ahead"]);
  XCTAssertEqual(self.player.playCount, 0);

  self.synthesizer.isStillSpeaking = NO;
  [tts speechSynthesizer:self.synthesizer
      didFinishSpeechUtterance:[AVSpeechUtterance speechUtteranceWithString:@"Speed camera ahead"]];

  XCTestExpectation * beep = [self expectationWithDescription:@"The beep sounds after the voice"];
  dispatch_async(dispatch_get_main_queue(), ^{
    [beep fulfill];
  });
  [self waitForExpectations:@[beep] timeout:1];
  XCTAssertEqual(self.player.playCount, 1);
}

@end
