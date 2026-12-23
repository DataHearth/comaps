#include "testing/testing.hpp"

#include "timetable/realtime.hpp"

namespace realtime_tests
{
using namespace timetable;

UNIT_TEST(Realtime_TechnicalId)
{
  TEST_EQUAL(TechnicalId("FR:ScheduledStopPoint::87313437"), "87313437", ());
  TEST_EQUAL(TechnicalId("bordeaux:StopPoint:BP:9829:LOC"), "9829", ());
  TEST_EQUAL(TechnicalId("87175000"), "87175000", ());
  TEST_EQUAL(TechnicalId("stop_point:SP_5126"), "SP_5126", ());
  TEST_EQUAL(TechnicalId(""), "", ());
  TEST_EQUAL(TechnicalId("SP_5126:"), "SP_5126", ());
  TEST_EQUAL(TechnicalId("LOC"), "LOC", ());
  TEST_EQUAL(TechnicalId("::"), "", ());

  TEST(SameRef("87175000", "FR:ScheduledStopPoint::87175000"), ());
  TEST(SameRef("bordeaux:StopPoint:BP:9829:LOC", "9829"), ());
  TEST(!SameRef("A", "B"), ());
  TEST(!SameRef("x:", "y:"), ());
  TEST(!SameRef("", "::"), ());
}

UNIT_TEST(Realtime_CleanAlertText)
{
  TEST_EQUAL(CleanAlertText("<p>Ligne&nbsp;B : trafic <b>interrompu</b></p>\n<p>Reprise &#224; 18&nbsp;h</p>"),
             "Ligne B : trafic interrompu Reprise à 18 h", ());
}

UNIT_TEST(Realtime_CleanAlertText_Entities)
{
  TEST_EQUAL(CleanAlertText("A &amp; B &lt;C&gt; &quot;D&quot; &apos;E&apos; &#xE9;&#x20AC;"), "A & B <C> \"D\" 'E' é€",
             ());
  TEST_EQUAL(CleanAlertText("R&D &unknown; &#; &#x; &#1114112; &#55296; &"),
             "R&D &unknown; &#; &#x; &#1114112; &#55296; &", ());
  TEST_EQUAL(CleanAlertText("a&#160;b\xC2\xA0\xC2\xA0 c"), "a b c", ());
}

UNIT_TEST(Realtime_CleanAlertText_Tags)
{
  TEST_EQUAL(CleanAlertText("inter<b>rompu</b>, puis<br/>repris<ul><li>T1</li><li>T2</li></ul>"),
             "interrompu, puis repris T1 T2", ());
  TEST_EQUAL(CleanAlertText("retard < 5 min, 3<4 et a <b sans fin"), "retard < 5 min, 3<4 et a <b sans fin", ());
  TEST_EQUAL(CleanAlertText("  \t\r\n "), "", ());
  TEST_EQUAL(CleanAlertText(""), "", ());
  TEST_EQUAL(CleanAlertText("<a href=\"https://example.org/?a=1&amp;b=2\">Infos</a>"), "Infos", ());
}
}  // namespace realtime_tests
