#include "testing/testing.hpp"

#include "timetable/realtime_fetcher.hpp"
#include "timetable/timetable_tests_support/fake_realtime_fetcher.hpp"

#include "platform/platform.hpp"

#include "coding/file_reader.hpp"
#include "coding/internal/file_data.hpp"

#include "base/scope_guard.hpp"

#include <string>
#include <utility>
#include <vector>

namespace realtime_fetcher_tests
{
using namespace timetable;

std::string const kOkina = "https://api.okina.fr/gateway/sem/realtime/siri?a=1&api-key=transportdatagouv&b=2";

RealtimeFeed Feed(std::string const & url, RealtimeFeed::Access access, std::string const & param = {})
{
  RealtimeFeed feed;
  feed.m_url = url;
  feed.m_spec = RealtimeFeed::Spec::Siri;
  feed.m_access = access;
  feed.m_param = param;
  return feed;
}

UNIT_TEST(Fetcher_PrepareOpen)
{
  for (std::string const url : {"https://example.org/feed.pb", "http://example.org/feed.pb"})
  {
    auto const request = PrepareRequest(url, Feed(url, RealtimeFeed::Access::Open), {});
    TEST(request, (url));
    TEST_EQUAL(request->m_url, url, ());
    TEST(request->m_headers.empty(), ());
    TEST(request->m_user.empty(), ());
    TEST(request->m_password.empty(), ());
  }
}

UNIT_TEST(Fetcher_PrepareBasic)
{
  std::string const url = "https://siri.example.org/et.xml";
  auto const request =
      PrepareRequest(url, Feed("https://catalogue.example.org/r/1", RealtimeFeed::Access::Basic), {"me", "secret"});
  TEST(request, ());
  TEST_EQUAL(request->m_url, url, ());
  TEST_EQUAL(request->m_user, "me", ());
  TEST_EQUAL(request->m_password, "secret", ());
  TEST(request->m_headers.empty(), ());
}

UNIT_TEST(Fetcher_PrepareHeader)
{
  std::string const url = "https://siri.example.org/et.xml";
  auto const request = PrepareRequest(url, Feed(url, RealtimeFeed::Access::Header), {{}, "k1"});
  TEST(request, ());
  TEST_EQUAL(request->m_url, url, ());
  using Headers = std::vector<std::pair<std::string, std::string>>;
  TEST_EQUAL(request->m_headers, Headers({{"apikey", "k1"}}), ());
  TEST(request->m_user.empty(), ());
  TEST(request->m_password.empty(), ());
}

UNIT_TEST(Fetcher_PrepareQuery)
{
  auto const request = PrepareRequest(kOkina, Feed(kOkina, RealtimeFeed::Access::Query, "api-key"), {{}, "k1"});
  TEST(request, ());
  TEST_EQUAL(request->m_url, "https://api.okina.fr/gateway/sem/realtime/siri?a=1&api-key=k1&b=2", ());
  TEST(request->m_headers.empty(), ());
}

UNIT_TEST(Fetcher_PrepareQueryEncodesTheKey)
{
  auto const request = PrepareRequest(kOkina, Feed(kOkina, RealtimeFeed::Access::Query, "api-key"), {{}, "a&b=c+d e"});
  TEST(request, ());
  TEST_EQUAL(request->m_url, "https://api.okina.fr/gateway/sem/realtime/siri?a=1&api-key=a%26b%3Dc%2Bd%20e&b=2", ());

  auto const & url = request->m_url;
  TEST_EQUAL(url.find("api-key="), url.rfind("api-key="), ());
}

UNIT_TEST(Fetcher_PrepareQueryParameterWithoutValue)
{
  std::string const url = "https://example.org/siri?api-key&b=2";
  auto const request = PrepareRequest(url, Feed(url, RealtimeFeed::Access::Query, "api-key"), {{}, "k1"});
  TEST(request, ());
  TEST_EQUAL(request->m_url, "https://example.org/siri?api-key=k1&b=2", ());
}

UNIT_TEST(Fetcher_PrepareRefuses)
{
  std::string const https = "https://siri.example.org/et.xml";
  std::string const http = "http://siri.example.org/et.xml";

  for (auto const access : {RealtimeFeed::Access::Basic, RealtimeFeed::Access::Header, RealtimeFeed::Access::Query})
  {
    TEST(!PrepareRequest(kOkina, Feed(kOkina, access, "api-key"), {}), (access));
    TEST(!PrepareRequest(kOkina, Feed(kOkina, access, "api-key"), {"me", ""}), (access));
  }

  TEST(!PrepareRequest(http, Feed(https, RealtimeFeed::Access::Basic), {"me", "secret"}), ());
  TEST(!PrepareRequest(http, Feed(https, RealtimeFeed::Access::Header), {{}, "k1"}), ());
  TEST(!PrepareRequest("http://api.okina.fr/siri?api-key=x", Feed(kOkina, RealtimeFeed::Access::Query, "api-key"),
                       {{}, "k1"}),
       ());

  TEST(!PrepareRequest(https, Feed(kOkina, RealtimeFeed::Access::Query, "api-key"), {{}, "k1"}), ());
  TEST(!PrepareRequest("https://example.org/siri?my-api-key=x", Feed(kOkina, RealtimeFeed::Access::Query, "api-key"),
                       {{}, "k1"}),
       ());
  TEST(!PrepareRequest("https://example.org/siri#api-key=x", Feed(kOkina, RealtimeFeed::Access::Query, "api-key"),
                       {{}, "k1"}),
       ());
  TEST(!PrepareRequest("https://example.org/siri#top?api-key=x", Feed(kOkina, RealtimeFeed::Access::Query, "api-key"),
                       {{}, "k1"}),
       ());
}

UNIT_TEST(Fetcher_ShouldSendKey)
{
  TEST(ShouldSendKey(401), ());
  TEST(ShouldSendKey(403), ());
  for (int const status : {0, 200, 204, 301, 302, 400, 404, 429, 500, 503})
    TEST(!ShouldSendKey(status), (status));
}

UNIT_TEST(Fetcher_ResolveLocation)
{
  std::string const base = "https://www.data.gouv.fr/api/1/datasets/r/b25?x=1#f";
  std::vector<std::pair<std::string, std::string>> const cases = {
      {"https://proxy.example.org/feed.xml", "https://proxy.example.org/feed.xml"},
      {"HTTP://proxy.example.org/feed.xml", "HTTP://proxy.example.org/feed.xml"},
      {"//cdn.example.org/a.pb", "https://cdn.example.org/a.pb"},
      {"/static/a.pb", "https://www.data.gouv.fr/static/a.pb"},
      {"?y=2", "https://www.data.gouv.fr/api/1/datasets/r/b25?y=2"},
      {"c26", "https://www.data.gouv.fr/api/1/datasets/r/c26"},
      {"sub/c26:x", "https://www.data.gouv.fr/api/1/datasets/r/sub/c26:x"},
  };
  for (auto const & [location, expected] : cases)
    TEST_EQUAL(ResolveLocation(base, location), expected, (location));

  TEST_EQUAL(ResolveLocation("https://example.org", "feed.pb"), "https://example.org/feed.pb", ());
  TEST_EQUAL(ResolveLocation("https://example.org?q", "/feed.pb"), "https://example.org/feed.pb", ());
}

UNIT_TEST(Fetcher_Fake)
{
  std::string const path = GetPlatform().TmpPathForFile("realtime_fetcher_fake");
  SCOPE_GUARD(removeFile, [&path] { base::DeleteFileX(path); });

  tests_support::FakeRealtimeFetcher fetcher;
  auto const open = Feed("https://example.org/open.pb", RealtimeFeed::Access::Open);
  auto const closed = Feed("https://example.org/closed.xml", RealtimeFeed::Access::Basic);
  fetcher.m_remotes[open.m_url] = {200, "body"};
  fetcher.m_remotes[closed.m_url] = {401, "refused"};

  auto response = fetcher.Get(open, {}, path);
  TEST_EQUAL(response.m_status, 200, ());
  TEST_EQUAL(response.m_size, 4, ());
  TEST(!response.m_keySent, ());
  std::string body;
  FileReader(path).ReadAsString(body);
  TEST_EQUAL(body, "body", ());

  response = fetcher.Get(closed, {"me", "secret"}, path);
  TEST_EQUAL(response.m_status, 401, ());
  TEST(response.m_keySent, ());
  TEST(!Platform::IsFileExistsByFullPath(path), ());
  TEST_EQUAL(fetcher.m_keys[closed.m_url].m_secret, "secret", ());

  TEST_EQUAL(fetcher.Get(Feed("https://example.org/none", RealtimeFeed::Access::Open), {}, path).m_status, 404, ());
  TEST_EQUAL(fetcher.m_gets[open.m_url], 1, ());
  TEST_EQUAL(fetcher.m_gets[closed.m_url], 1, ());
}
}  // namespace realtime_fetcher_tests
